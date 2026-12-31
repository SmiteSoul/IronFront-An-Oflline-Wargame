#ifndef ENGINE_SIMULATION_SIMULATION_SCHEDULER_HPP
#define ENGINE_SIMULATION_SIMULATION_SCHEDULER_HPP

#include <cstddef>
#include <cstdint>
#include <vector>

#include "engine/simulation/simulation_event.hpp"
#include "engine/simulation/simulation_tick.hpp"

namespace engine::simulation {

/// Extension interface for future simulation modules (e.g., calendar listeners
/// or future gameplay systems). Intentionally contains NO gameplay logic or
/// dummy implementations.
class ISimulationSubsystem {
public:
    virtual ~ISimulationSubsystem() = default;

    /// Unique non-zero subsystem identifier used for targeted event routing.
    virtual std::uint16_t subsystem_id() const noexcept = 0;

    /// Human-readable name for logging and technical diagnostics.
    virtual const char* subsystem_name() const noexcept = 0;

    /// Called deterministically when an event targeting this subsystem (or
    /// broadcast with kSystemSubsystemId) triggers.
    virtual void on_simulation_event(const SimulationEvent& event, const SimulationTick& tick) = 0;

    /// Called once after a discrete time advance finishes (including large
    /// manual steps or offline catch-ups), allowing modules to react cleanly.
    virtual void on_time_advanced(const SimulationTick& /*tick*/) {}
};

using SimulationEventCallback = void (*)(
    const SimulationEvent& event,
    const SimulationTick& tick,
    void* user_data);

/// Deterministic dispatcher routing SimulationEvents to registered subsystems
/// strictly in registration order (no unordered containers).
class SimulationScheduler {
public:
    SimulationScheduler() = default;

    void clear() noexcept;

    /// Registers a non-owning subsystem pointer. Rejects null or duplicate IDs.
    bool register_subsystem(ISimulationSubsystem* subsystem);

    /// Unregisters a previously registered subsystem by ID.
    bool unregister_subsystem(std::uint16_t subsystem_id) noexcept;

    std::size_t subsystem_count() const noexcept { return subsystems_.size(); }
    ISimulationSubsystem* find_subsystem(std::uint16_t subsystem_id) const noexcept;

    /// Optional lightweight observer callback (useful for headless tests and dev panels).
    void set_observer_callback(SimulationEventCallback callback, void* user_data) noexcept;

    /// Dispatches a single event to its target subsystem (or broadcasts when
    /// subsystem_id == kSystemSubsystemId), followed by the optional observer.
    void dispatch_event(const SimulationEvent& event, const SimulationTick& tick) const;

    /// Notifies registered subsystems once after a completed time jump.
    void notify_time_advanced(const SimulationTick& tick) const;

private:
    std::vector<ISimulationSubsystem*> subsystems_;
    SimulationEventCallback observer_cb_ = nullptr;
    void* observer_user_data_ = nullptr;
};

} // namespace engine::simulation

#endif // ENGINE_SIMULATION_SIMULATION_SCHEDULER_HPP
