#ifndef ENGINE_SIMULATION_SIMULATION_MANAGER_HPP
#define ENGINE_SIMULATION_SIMULATION_MANAGER_HPP

#include <cstddef>
#include <cstdint>
#include <vector>

#include "engine/simulation/event_queue.hpp"
#include "engine/simulation/simulation_event.hpp"
#include "engine/simulation/simulation_rng.hpp"
#include "engine/simulation/simulation_scheduler.hpp"
#include "engine/simulation/simulation_state.hpp"
#include "engine/simulation/simulation_tick.hpp"
#include "engine/simulation/world_clock.hpp"

namespace engine::simulation {

/// Configuration used to initialize or reset the SimulationManager.
struct SimulationConfig {
    WorldDate start_date = WorldClock::default_epoch();
    std::uint64_t rng_seed = 1900ULL;
    double time_scale = 3600.0; // Default: 1 world hour per real second
    bool start_paused = true;
    bool enable_calendar_markers = false;
    std::size_t initial_event_capacity = EventQueue::kDefaultInitialCapacity;
    std::uint32_t max_events_per_update = 0; // 0 = unlimited (process all due events)
    std::uint32_t max_update_budget_ms = 0;  // 0 = unlimited; caps RealTime slice on low-end CPUs
};

/// Central, single-threaded, renderer-independent discrete-event simulation core.
/// Owns WorldClock, EventQueue, SimulationScheduler, SimulationRng, and state
/// counters. Can run headless without SDL2 or any graphical window.
class SimulationManager {
public:
    SimulationManager();

    void initialize(const SimulationConfig& config);
    void reset();

    // --- Clock & playback controls ---
    void pause() noexcept { clock_.pause(); state_.paused = true; }
    void resume() noexcept { clock_.resume(); state_.paused = false; }
    void toggle_pause() noexcept { clock_.toggle_pause(); state_.paused = clock_.is_paused(); }
    bool is_paused() const noexcept { return clock_.is_paused(); }

    void set_time_scale(double world_seconds_per_real_second) noexcept;
    double time_scale() const noexcept { return clock_.time_scale(); }

    WorldTime current_time() const noexcept { return clock_.current_time(); }
    WorldDate current_date() const noexcept { return clock_.current_date(); }
    const WorldClock& clock() const noexcept { return clock_; }

    // --- Discrete event API ---
    /// Schedules an event at an absolute WorldTime >= current_time().
    /// Returns kInvalidEventId if the event fails validation (e.g., past time or invalid type).
    EventId schedule_event(
        WorldTime trigger_time,
        EventType type,
        std::uint16_t subsystem_id = kSystemSubsystemId,
        std::int32_t priority = 0,
        std::uint64_t payload_a = 0,
        std::int64_t payload_b = 0,
        const char* label = nullptr);

    /// Schedules an event relative to current_time() (delay_seconds >= 0).
    EventId schedule_in(
        std::int64_t delay_seconds,
        EventType type,
        std::uint16_t subsystem_id = kSystemSubsystemId,
        std::int32_t priority = 0,
        std::uint64_t payload_a = 0,
        std::int64_t payload_b = 0,
        const char* label = nullptr);

    bool cancel_event(EventId id) noexcept;
    bool has_pending_event(EventId id) const noexcept { return queue_.contains(id); }

    std::size_t pending_event_count() const noexcept { return queue_.size(); }
    void upcoming_events(std::vector<SimulationEvent>& out, std::size_t max_count) const;

    // --- Time progression ---
    /// Advances simulation using real elapsed seconds from the host loop.
    /// Returns number of discrete events processed. Immediately returns 0 when paused
    /// without touching the event queue or calling any subsystem.
    std::uint64_t update(double real_delta_seconds);

    /// Directly advances simulation by a discrete number of world seconds, processing
    /// only pending events in chronological order (no intermediate frame loops).
    std::uint64_t advance_by_seconds(
        std::int64_t world_seconds,
        TickReason reason = TickReason::ManualStep);

    /// Advances simulation directly to target_time (ignored if target_time <= current_time).
    std::uint64_t advance_to(
        WorldTime target_time,
        TickReason reason = TickReason::ManualStep);

    std::uint64_t step_one_hour() { return advance_by_seconds(kSecondsPerHour, TickReason::ManualStep); }
    std::uint64_t step_one_day() { return advance_by_seconds(kSecondsPerDay, TickReason::ManualStep); }

    // --- Offline time preparation (interfaces only, no save UI) ---
    void mark_external_timestamp(std::int64_t unix_seconds) noexcept {
        state_.last_external_timestamp = unix_seconds;
    }
    std::int64_t last_external_timestamp() const noexcept { return state_.last_external_timestamp; }

    /// Computes elapsed offline seconds via IExternalClock and advances simulation
    /// directly without running intermediate frames.
    std::uint64_t advance_offline(
        const IExternalClock& external_clock,
        std::int64_t max_catchup_seconds);

    // --- Subsystems & observers ---
    SimulationScheduler& scheduler() noexcept { return scheduler_; }
    const SimulationScheduler& scheduler() const noexcept { return scheduler_; }

    // --- Determinism & state snapshots ---
    SimulationRng& rng() noexcept { return rng_; }
    const SimulationRng& rng() const noexcept { return rng_; }

    std::uint64_t events_processed() const noexcept { return state_.events_processed; }
    std::uint64_t events_cancelled() const noexcept { return state_.events_cancelled; }
    std::uint64_t events_rejected() const noexcept { return state_.events_rejected; }
    std::uint64_t tick_count() const noexcept { return state_.tick_count; }
    std::uint64_t state_checksum() const noexcept { return state_.state_checksum; }

    const ExecutedEventRecord* recent_event(std::size_t reverse_index) const noexcept {
        return state_.recent_at(reverse_index);
    }

    SimulationState capture_state() const;
    bool restore_state(const SimulationState& snapshot);

    /// Serializa el estado completo del núcleo de simulación (reloj, escala, pausa, RNG,
    /// cola de eventos pendientes, registro reciente y contadores) a binario little-endian.
    bool export_binary(std::vector<std::uint8_t>& out) const noexcept;
    /// Restaura y valida el estado completo del núcleo de simulación desde binario little-endian.
    bool import_binary(const std::uint8_t* data, std::size_t size) noexcept;

    /// Exposes internal config used on last initialize().
    const SimulationConfig& config() const noexcept { return config_; }

private:
    std::uint64_t process_due_events(WorldTime target_time, TickReason reason, std::int64_t total_delta);
    void schedule_next_calendar_marker(EventType type, WorldTime from_time);
    void ensure_calendar_markers();

    SimulationConfig config_;
    WorldClock clock_;
    EventQueue queue_;
    SimulationScheduler scheduler_;
    SimulationRng rng_;
    SimulationState state_;
};

} // namespace engine::simulation

#endif // ENGINE_SIMULATION_SIMULATION_MANAGER_HPP
