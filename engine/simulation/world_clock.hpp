#ifndef ENGINE_SIMULATION_WORLD_CLOCK_HPP
#define ENGINE_SIMULATION_WORLD_CLOCK_HPP

#include <cstddef>
#include <cstdint>

namespace engine::simulation {

/// Integer world timestamp measured in whole world seconds from the configured
/// calendar epoch (default: 1900-01-01 00:00:00). Independent of FPS, OS time
/// zones, and floating-point drift over multi-decade simulations.
using WorldTime = std::int64_t;

constexpr std::int64_t kSecondsPerMinute = 60;
constexpr std::int64_t kSecondsPerHour = 3600;
constexpr std::int64_t kSecondsPerDay = 86400;

/// Calendar date representation for the simulation's own world calendar.
struct WorldDate {
    int year = 1900;
    int month = 1;  // 1..12
    int day = 1;    // 1..31
    int hour = 0;   // 0..23
    int minute = 0; // 0..59
    int second = 0; // 0..59
};

/// Interface for querying an external wall-clock timestamp (e.g., Unix UTC seconds)
/// when calculating offline elapsed time without coupling the simulation core to
/// OS APIs or std::time.
class IExternalClock {
public:
    virtual ~IExternalClock() = default;
    virtual std::int64_t current_unix_seconds() const noexcept = 0;
};

/// Deterministic helper converting a Gregorian WorldDate into days since 0000-03-01
/// (Howard Hinnant civil-from-days algorithm, exact and branch-light for x86 32-bit).
std::int64_t days_from_civil(int year, int month, int day) noexcept;
void civil_from_days(std::int64_t days, int& out_year, int& out_month, int& out_day) noexcept;

bool is_leap_year(int year) noexcept;
int days_in_month(int year, int month) noexcept;

/// Converts between WorldTime (seconds since epoch) and WorldDate.
WorldDate time_to_date(WorldTime world_seconds, const WorldDate& epoch) noexcept;
WorldTime date_to_time(const WorldDate& date, const WorldDate& epoch) noexcept;

/// Computes clamped non-negative offline elapsed seconds between two external timestamps.
std::int64_t compute_offline_delta(
    std::int64_t saved_external_seconds,
    std::int64_t current_external_seconds,
    std::int64_t max_allowed_seconds) noexcept;

/// Formats a WorldDate deterministically as "YYYY-MM-DD HH:MM" or with seconds.
void format_world_date(const WorldDate& date, char* out_buf, std::size_t buf_size, bool include_seconds = false) noexcept;

/// Frame-rate-independent world clock with configurable speed, pause/resume,
/// and exact discrete integer seconds output.
class WorldClock {
public:
    static constexpr WorldDate default_epoch() noexcept {
        return WorldDate{1900, 1, 1, 0, 0, 0};
    }

    WorldClock() noexcept;
    explicit WorldClock(const WorldDate& start_date) noexcept;

    void reset(const WorldDate& start_date) noexcept;
    void set_time(WorldTime world_seconds) noexcept;
    void set_time_preserve_fraction(WorldTime world_seconds) noexcept {
        current_seconds_ = (world_seconds >= 0) ? world_seconds : 0;
    }

    WorldTime current_time() const noexcept { return current_seconds_; }
    WorldDate current_date() const noexcept { return time_to_date(current_seconds_, epoch_); }
    const WorldDate& epoch() const noexcept { return epoch_; }

    /// Pause/resume controls. While paused, advance_real_seconds() does zero work.
    void pause() noexcept { paused_ = true; }
    void resume() noexcept { paused_ = false; }
    void set_paused(bool paused) noexcept { paused_ = paused; }
    void toggle_pause() noexcept { paused_ = !paused_; }
    bool is_paused() const noexcept { return paused_; }

    /// Speed multiplier measured in world seconds per 1.0 real second.
    /// Clamped to >= 0.0. Independent of rendering FPS.
    void set_time_scale(double world_seconds_per_real_second) noexcept;
    double time_scale() const noexcept { return time_scale_; }

    /// Advances the clock based on elapsed real-time seconds from the app loop.
    /// Returns whole world seconds elapsed this call (always 0 when paused).
    std::int64_t advance_real_seconds(double real_delta_seconds) noexcept;

    /// Advances the clock directly by a discrete number of world seconds.
    /// Works even when paused (intended for dev steps & offline catch-up).
    std::int64_t advance_world_seconds(std::int64_t delta_seconds) noexcept;

    /// Clears fractional accumulator (used during deterministic resets/restores).
    void clear_subsecond_accumulator() noexcept { fractional_seconds_ = 0.0; }

private:
    WorldDate epoch_;
    WorldTime current_seconds_ = 0;
    double fractional_seconds_ = 0.0;
    double time_scale_ = 3600.0; // Default: 1 world hour per real second
    bool paused_ = true;
};

} // namespace engine::simulation

#endif // ENGINE_SIMULATION_WORLD_CLOCK_HPP
