#ifndef ENGINE_SIMULATION_SIMULATION_STATE_HPP
#define ENGINE_SIMULATION_SIMULATION_STATE_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "engine/simulation/simulation_event.hpp"
#include "engine/simulation/simulation_rng.hpp"
#include "engine/simulation/world_clock.hpp"

namespace engine::simulation {

constexpr std::uint64_t kFnvOffsetBasis64 = 14695981039346656037ULL;
constexpr std::uint64_t kFnvPrime64 = 1099511628211ULL;

inline std::uint64_t fnv1a_mix_u64(std::uint64_t hash, std::uint64_t value) noexcept {
    for (int i = 0; i < 8; ++i) {
        const std::uint64_t byte = (value >> (static_cast<unsigned int>(i) * 8U)) & 0xFFULL;
        hash ^= byte;
        hash *= kFnvPrime64;
    }
    return hash;
}

/// Fixed-capacity record of a recently executed event (for technical dev panels).
struct ExecutedEventRecord {
    EventId id = kInvalidEventId;
    WorldTime trigger_time = 0;
    EventType type = EventType::Invalid;
    char label[kEventLabelCapacity] = {};
};

constexpr std::size_t kRecentEventLogCapacity = 12U;

/// Complete serializable snapshot of the simulation core state (excluding
/// renderer/SDL state and future gameplay modules). Allows exact reproduction
/// and prepares the ground for future save/load & offline catch-up systems.
struct SimulationState {
    WorldDate epoch = WorldClock::default_epoch();
    WorldTime current_time = 0;
    double time_scale = 3600.0;
    bool paused = true;

    std::uint64_t tick_count = 0;
    std::uint64_t events_processed = 0;
    std::uint64_t events_cancelled = 0;
    std::uint64_t events_rejected = 0;
    std::uint64_t next_event_id = 1;
    std::uint64_t next_sequence = 1;

    std::uint64_t rng_seed = 1900ULL;
    SimulationRngState rng_state = {};

    std::int64_t last_external_timestamp = 0;
    std::uint64_t state_checksum = kFnvOffsetBasis64;

    bool calendar_markers_enabled = false;
    std::vector<SimulationEvent> pending_events;

    std::array<ExecutedEventRecord, kRecentEventLogCapacity> recent_events = {};
    std::size_t recent_event_count = 0;
    std::size_t recent_event_head = 0;

    void record_executed(const SimulationEvent& ev) noexcept {
        ExecutedEventRecord& slot = recent_events[recent_event_head];
        slot.id = ev.id;
        slot.trigger_time = ev.trigger_time;
        slot.type = ev.type;
        for (std::size_t i = 0; i < kEventLabelCapacity; ++i) {
            slot.label[i] = ev.label[i];
        }
        recent_event_head = (recent_event_head + 1U) % kRecentEventLogCapacity;
        if (recent_event_count < kRecentEventLogCapacity) {
            ++recent_event_count;
        }
    }

    /// Reads the i-th most recent executed event (0 = most recent).
    const ExecutedEventRecord* recent_at(std::size_t reverse_index) const noexcept {
        if (reverse_index >= recent_event_count) {
            return nullptr;
        }
        const std::size_t idx =
            (recent_event_head + kRecentEventLogCapacity - 1U - reverse_index) %
            kRecentEventLogCapacity;
        return &recent_events[idx];
    }

    void update_checksum(const SimulationEvent& ev, std::uint64_t rng_state_val) noexcept {
        std::uint64_t h = state_checksum;
        h = fnv1a_mix_u64(h, ev.id);
        h = fnv1a_mix_u64(h, static_cast<std::uint64_t>(ev.trigger_time));
        h = fnv1a_mix_u64(h, static_cast<std::uint64_t>(ev.priority));
        h = fnv1a_mix_u64(h, ev.sequence);
        h = fnv1a_mix_u64(h, static_cast<std::uint64_t>(ev.type));
        h = fnv1a_mix_u64(h, ev.payload_a);
        h = fnv1a_mix_u64(h, static_cast<std::uint64_t>(ev.payload_b));
        h = fnv1a_mix_u64(h, rng_state_val);
        state_checksum = h;
    }
};

} // namespace engine::simulation

#endif // ENGINE_SIMULATION_SIMULATION_STATE_HPP
