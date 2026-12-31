#ifndef ENGINE_TIME_CLOCK_HPP
#define ENGINE_TIME_CLOCK_HPP

#include <cstdint>

namespace engine::time {

/// Monotonic high-resolution clock tracker backed by integer nanoseconds
/// to avoid floating-point drift during long sessions.
class Clock {
public:
    Clock() noexcept = default;

    /// Captures the current monotonic timestamp as the new origin.
    void reset() noexcept;

    /// Returns the raw current monotonic timestamp in nanoseconds.
    std::uint64_t now_ns() const noexcept;

    /// Returns total elapsed nanoseconds since reset().
    std::uint64_t elapsed_ns() const noexcept;

    /// Returns total elapsed seconds since reset().
    double elapsed_seconds() const noexcept;

    /// Advances the frame timer, clamps the delta to [0.0, max_delta_seconds],
    /// increments frame_count, and returns the clamped delta time in seconds.
    double tick(double max_delta_seconds) noexcept;

    /// Returns the clamped delta time in seconds produced by the last tick().
    double last_delta_seconds() const noexcept;

    /// Returns the unclamped elapsed nanoseconds of the last tick().
    std::uint64_t last_frame_duration_ns() const noexcept;

    /// Returns the number of completed tick() calls since reset().
    std::uint64_t frame_count() const noexcept;

private:
    std::uint64_t start_ns_ = 0;
    std::uint64_t last_frame_ns_ = 0;
    std::uint64_t last_frame_duration_ns_ = 0;
    double last_delta_seconds_ = 0.0;
    std::uint64_t frame_count_ = 0;
};

} // namespace engine::time

#endif // ENGINE_TIME_CLOCK_HPP
