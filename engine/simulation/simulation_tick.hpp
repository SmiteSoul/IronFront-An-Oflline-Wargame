#ifndef ENGINE_SIMULATION_SIMULATION_TICK_HPP
#define ENGINE_SIMULATION_SIMULATION_TICK_HPP

#include <cstdint>

#include "engine/simulation/world_clock.hpp"

namespace engine::simulation {

class SimulationRng;

/// Explains why a simulation step or event dispatch occurred.
enum class TickReason : std::uint8_t {
    RealTime = 0,
    ManualStep = 1,
    OfflineCatchUp = 2
};

inline const char* tick_reason_name(TickReason reason) noexcept {
    switch (reason) {
        case TickReason::RealTime:       return "REALTIME";
        case TickReason::ManualStep:     return "MANUAL";
        case TickReason::OfflineCatchUp: return "OFFLINE";
        default:                         return "UNKNOWN";
    }
}

/// Immutable time context supplied to registered subsystems and callbacks when
/// processing a discrete event or completing a time advance.
struct SimulationTick {
    std::uint64_t tick_index = 0;
    WorldTime world_time = 0;
    std::int64_t delta_seconds = 0;
    WorldDate date = {};
    TickReason reason = TickReason::RealTime;
    SimulationRng* rng = nullptr; // Deterministic simulation PRNG (never null during dispatch)
};

} // namespace engine::simulation

#endif // ENGINE_SIMULATION_SIMULATION_TICK_HPP
