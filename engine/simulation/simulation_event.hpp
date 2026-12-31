#ifndef ENGINE_SIMULATION_SIMULATION_EVENT_HPP
#define ENGINE_SIMULATION_SIMULATION_EVENT_HPP

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "engine/simulation/world_clock.hpp"

namespace engine::simulation {

using EventId = std::uint64_t;
constexpr EventId kInvalidEventId = 0ULL;

constexpr std::size_t kEventLabelCapacity = 24U;
constexpr std::uint16_t kSystemSubsystemId = 0U;

/// Neutral infrastructure event categories. Future gameplay systems may define
/// their own event types starting at EventType::CustomStart without modifying
/// the simulation core.
enum class EventType : std::uint16_t {
    Invalid = 0,
    SystemHeartbeat = 1,
    HourlyMarker = 2,
    DailyMarker = 3,
    MonthlyMarker = 4,
    YearlyMarker = 5,
    DiagnosticProbe = 6,
    CustomStart = 1000
};

inline const char* event_type_name(EventType type) noexcept {
    switch (type) {
        case EventType::Invalid:         return "INVALID";
        case EventType::SystemHeartbeat: return "HEARTBEAT";
        case EventType::HourlyMarker:    return "HOUR";
        case EventType::DailyMarker:     return "DAY";
        case EventType::MonthlyMarker:   return "MONTH";
        case EventType::YearlyMarker:    return "YEAR";
        case EventType::DiagnosticProbe: return "PROBE";
        default:                         return "CUSTOM";
    }
}

/// Fixed-size discrete simulation event (zero heap allocations per event).
/// Simultaneous events are ordered deterministically by:
///   (trigger_time ASC, priority ASC, sequence ASC, id ASC)
struct SimulationEvent {
    EventId id = kInvalidEventId;
    WorldTime trigger_time = 0;
    std::int32_t priority = 0;        // Lower runs first when trigger_time matches
    std::uint64_t sequence = 0;       // Monotonic insertion tie-breaker (FIFO)
    EventType type = EventType::Invalid;
    std::uint16_t subsystem_id = kSystemSubsystemId;
    std::uint64_t payload_a = 0;
    std::int64_t payload_b = 0;
    char label[kEventLabelCapacity] = {};

    void set_label(const char* text) noexcept {
        if (text == nullptr) {
            label[0] = '\0';
            return;
        }
        std::size_t i = 0;
        while (i + 1U < kEventLabelCapacity && text[i] != '\0') {
            label[i] = text[i];
            ++i;
        }
        label[i] = '\0';
    }

    bool is_valid() const noexcept {
        if (id == kInvalidEventId) {
            return false;
        }
        if (trigger_time < 0) {
            return false;
        }
        if (type == EventType::Invalid) {
            return false;
        }
        return true;
    }
};

/// Strict weak ordering comparator ensuring deterministic event dispatch across
/// all platforms and compilers.
inline bool event_precedes(const SimulationEvent& a, const SimulationEvent& b) noexcept {
    if (a.trigger_time != b.trigger_time) return a.trigger_time < b.trigger_time;
    if (a.priority != b.priority)         return a.priority < b.priority;
    if (a.sequence != b.sequence)         return a.sequence < b.sequence;
    return a.id < b.id;
}

} // namespace engine::simulation

#endif // ENGINE_SIMULATION_SIMULATION_EVENT_HPP
