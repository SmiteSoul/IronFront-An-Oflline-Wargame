#include "engine/time/clock.hpp"

#include "engine/platform/platform.hpp"

namespace engine::time {
namespace {

constexpr double kNanosecondsPerSecond = 1000000000.0;

} // namespace

void Clock::reset() noexcept {
    const std::uint64_t current = platform::get_monotonic_time_ns();
    start_ns_ = current;
    last_frame_ns_ = current;
    last_frame_duration_ns_ = 0;
    last_delta_seconds_ = 0.0;
    frame_count_ = 0;
}

std::uint64_t Clock::now_ns() const noexcept {
    return platform::get_monotonic_time_ns();
}

std::uint64_t Clock::elapsed_ns() const noexcept {
    const std::uint64_t current = platform::get_monotonic_time_ns();
    return (current >= start_ns_) ? (current - start_ns_) : 0ULL;
}

double Clock::elapsed_seconds() const noexcept {
    return static_cast<double>(elapsed_ns()) / kNanosecondsPerSecond;
}

double Clock::tick(double max_delta_seconds) noexcept {
    const std::uint64_t current = platform::get_monotonic_time_ns();
    const std::uint64_t delta_ns = (current >= last_frame_ns_) ? (current - last_frame_ns_) : 0ULL;

    last_frame_ns_ = current;
    last_frame_duration_ns_ = delta_ns;

    double delta_seconds = static_cast<double>(delta_ns) / kNanosecondsPerSecond;
    if (max_delta_seconds > 0.0 && delta_seconds > max_delta_seconds) {
        delta_seconds = max_delta_seconds;
    }

    last_delta_seconds_ = delta_seconds;
    ++frame_count_;
    return delta_seconds;
}

double Clock::last_delta_seconds() const noexcept {
    return last_delta_seconds_;
}

std::uint64_t Clock::last_frame_duration_ns() const noexcept {
    return last_frame_duration_ns_;
}

std::uint64_t Clock::frame_count() const noexcept {
    return frame_count_;
}

} // namespace engine::time
