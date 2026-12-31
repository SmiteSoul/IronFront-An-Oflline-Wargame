#include "engine/simulation/world_clock.hpp"

#include <cstdio>

namespace engine::simulation {

namespace {

int clamp_int(int val, int lo, int hi) noexcept {
    if (val < lo) return lo;
    if (val > hi) return hi;
    return val;
}

} // namespace

std::int64_t days_from_civil(int year, int month, int day) noexcept {
    std::int64_t y = static_cast<std::int64_t>(year);
    const std::int64_t m = static_cast<std::int64_t>(month);
    const std::int64_t d = static_cast<std::int64_t>(day);
    y -= (m <= 2) ? 1 : 0;
    const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
    const std::int64_t yoe = y - era * 400;                                      // [0, 399]
    const std::int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;    // [0, 365]
    const std::int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;             // [0, 146096]
    return era * 146097 + doe;
}

void civil_from_days(std::int64_t days, int& out_year, int& out_month, int& out_day) noexcept {
    const std::int64_t era = (days >= 0 ? days : days - 146096) / 146097;
    const std::int64_t doe = days - era * 146097;                                        // [0, 146096]
    const std::int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;     // [0, 399]
    std::int64_t y = yoe + era * 400;
    const std::int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);                   // [0, 365]
    const std::int64_t mp = (5 * doy + 2) / 153;                                         // [0, 11]
    const std::int64_t d = doy - (153 * mp + 2) / 5 + 1;                                 // [1, 31]
    const std::int64_t m = mp + (mp < 10 ? 3 : -9);                                      // [1, 12]
    y += (m <= 2) ? 1 : 0;

    out_year = static_cast<int>(y);
    out_month = static_cast<int>(m);
    out_day = static_cast<int>(d);
}

bool is_leap_year(int year) noexcept {
    return (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
}

int days_in_month(int year, int month) noexcept {
    static constexpr int kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const int m = clamp_int(month, 1, 12);
    if (m == 2 && is_leap_year(year)) {
        return 29;
    }
    return kDays[m - 1];
}

WorldDate time_to_date(WorldTime world_seconds, const WorldDate& epoch) noexcept {
    const std::int64_t epoch_days = days_from_civil(epoch.year, epoch.month, epoch.day);
    const std::int64_t epoch_sec_of_day =
        static_cast<std::int64_t>(epoch.hour) * kSecondsPerHour +
        static_cast<std::int64_t>(epoch.minute) * kSecondsPerMinute +
        static_cast<std::int64_t>(epoch.second);

    std::int64_t total_sec = epoch_sec_of_day + world_seconds;
    std::int64_t delta_days = total_sec / kSecondsPerDay;
    std::int64_t rem_sec = total_sec % kSecondsPerDay;
    if (rem_sec < 0) {
        rem_sec += kSecondsPerDay;
        --delta_days;
    }

    WorldDate out = {};
    civil_from_days(epoch_days + delta_days, out.year, out.month, out.day);
    out.hour = static_cast<int>(rem_sec / kSecondsPerHour);
    rem_sec %= kSecondsPerHour;
    out.minute = static_cast<int>(rem_sec / kSecondsPerMinute);
    out.second = static_cast<int>(rem_sec % kSecondsPerMinute);
    return out;
}

WorldTime date_to_time(const WorldDate& date, const WorldDate& epoch) noexcept {
    const std::int64_t epoch_days = days_from_civil(epoch.year, epoch.month, epoch.day);
    const std::int64_t target_days = days_from_civil(date.year, date.month, date.day);
    const std::int64_t epoch_sod =
        static_cast<std::int64_t>(epoch.hour) * kSecondsPerHour +
        static_cast<std::int64_t>(epoch.minute) * kSecondsPerMinute +
        static_cast<std::int64_t>(epoch.second);
    const std::int64_t target_sod =
        static_cast<std::int64_t>(date.hour) * kSecondsPerHour +
        static_cast<std::int64_t>(date.minute) * kSecondsPerMinute +
        static_cast<std::int64_t>(date.second);

    return (target_days - epoch_days) * kSecondsPerDay + (target_sod - epoch_sod);
}

std::int64_t compute_offline_delta(
    std::int64_t saved_external_seconds,
    std::int64_t current_external_seconds,
    std::int64_t max_allowed_seconds) noexcept {
    if (current_external_seconds <= saved_external_seconds) {
        return 0;
    }
    const std::int64_t diff = current_external_seconds - saved_external_seconds;
    if (max_allowed_seconds > 0 && diff > max_allowed_seconds) {
        return max_allowed_seconds;
    }
    return diff;
}

void format_world_date(
    const WorldDate& date,
    char* out_buf,
    std::size_t buf_size,
    bool include_seconds) noexcept {
    if (out_buf == nullptr || buf_size == 0) {
        return;
    }
    if (include_seconds) {
        std::snprintf(
            out_buf, buf_size, "%04d-%02d-%02d %02d:%02d:%02d",
            date.year, date.month, date.day, date.hour, date.minute, date.second);
    } else {
        std::snprintf(
            out_buf, buf_size, "%04d-%02d-%02d %02d:%02d",
            date.year, date.month, date.day, date.hour, date.minute);
    }
}

WorldClock::WorldClock() noexcept : epoch_(default_epoch()) {}

WorldClock::WorldClock(const WorldDate& start_date) noexcept : epoch_(start_date) {}

void WorldClock::reset(const WorldDate& start_date) noexcept {
    epoch_ = start_date;
    current_seconds_ = 0;
    fractional_seconds_ = 0.0;
}

void WorldClock::set_time(WorldTime world_seconds) noexcept {
    current_seconds_ = (world_seconds >= 0) ? world_seconds : 0;
    fractional_seconds_ = 0.0;
}

void WorldClock::set_time_scale(double world_seconds_per_real_second) noexcept {
    time_scale_ = (world_seconds_per_real_second >= 0.0) ? world_seconds_per_real_second : 0.0;
}

std::int64_t WorldClock::advance_real_seconds(double real_delta_seconds) noexcept {
    if (paused_ || real_delta_seconds <= 0.0 || time_scale_ <= 0.0) {
        return 0;
    }
    fractional_seconds_ += real_delta_seconds * time_scale_;
    if (fractional_seconds_ < 1.0) {
        return 0;
    }
    const std::int64_t whole = static_cast<std::int64_t>(fractional_seconds_);
    fractional_seconds_ -= static_cast<double>(whole);
    current_seconds_ += whole;
    return whole;
}

std::int64_t WorldClock::advance_world_seconds(std::int64_t delta_seconds) noexcept {
    if (delta_seconds <= 0) {
        return 0;
    }
    current_seconds_ += delta_seconds;
    return delta_seconds;
}

} // namespace engine::simulation
