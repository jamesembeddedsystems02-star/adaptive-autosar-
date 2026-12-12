// Small helpers shared by the demo executables: signal handling, CLI parsing
// and interruptible sleeps. Not part of the ara API.
#pragma once

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <thread>

namespace demo {

inline std::atomic<bool>& StopFlag() {
    static std::atomic<bool> flag{false};
    return flag;
}

inline void InstallSignalHandlers() {
    auto handler = [](int) { StopFlag() = true; };
    std::signal(SIGINT, handler);
    std::signal(SIGTERM, handler);
}

struct Options {
    int duration_s = 0;      // 0 = run until Ctrl+C
    int cycle_ms = 100;      // provider: ObjectList period
    int call_period_ms = 0;  // consumer: call Calibrate periodically after the walkthrough (0 = off)
    int stress_calls = 0;    // consumer: back-to-back Calibrate calls after the walkthrough (0 = off)
    int stats_period_s = 5;  // consumer: statistics line period
};

inline Options ParseOptions(int argc, char** argv) {
    Options opt;
    auto int_arg = [&](int& i) { return i + 1 < argc ? std::atoi(argv[++i]) : 0; };
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--duration") == 0) {
            opt.duration_s = int_arg(i);
        } else if (std::strcmp(argv[i], "--cycle-ms") == 0) {
            opt.cycle_ms = int_arg(i);
        } else if (std::strcmp(argv[i], "--call-period-ms") == 0) {
            opt.call_period_ms = int_arg(i);
        } else if (std::strcmp(argv[i], "--stress-calls") == 0) {
            opt.stress_calls = int_arg(i);
        } else if (std::strcmp(argv[i], "--stats-period") == 0) {
            opt.stats_period_s = int_arg(i);
        } else if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0) {
            std::cout << "usage: " << argv[0]
                      << " [--duration S] [--cycle-ms MS]                        (provider)\n"
                      << "       " << argv[0]
                      << " [--duration S] [--call-period-ms MS] [--stress-calls N] [--stats-period S]  (consumer)\n";
            std::exit(0);
        } else {
            std::cerr << "unknown option: " << argv[i] << " (try --help)\n";
            std::exit(1);
        }
    }
    if (opt.cycle_ms <= 0) opt.cycle_ms = 100;
    if (opt.stats_period_s <= 0) opt.stats_period_s = 5;
    return opt;
}

class Deadline {
public:
    explicit Deadline(int duration_s)
        : enabled_(duration_s > 0),
          end_(std::chrono::steady_clock::now() + std::chrono::seconds(duration_s)) {}
    bool Expired() const { return enabled_ && std::chrono::steady_clock::now() >= end_; }

private:
    bool enabled_;
    std::chrono::steady_clock::time_point end_;
};

// Sleeps in small steps; returns false if the process should stop.
inline bool SleepFor(std::chrono::milliseconds total, const Deadline& deadline) {
    const auto end = std::chrono::steady_clock::now() + total;
    while (std::chrono::steady_clock::now() < end) {
        if (StopFlag() || deadline.Expired()) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return !(StopFlag() || deadline.Expired());
}

inline bool ShouldRun(const Deadline& deadline) { return !StopFlag() && !deadline.Expired(); }

}  // namespace demo
