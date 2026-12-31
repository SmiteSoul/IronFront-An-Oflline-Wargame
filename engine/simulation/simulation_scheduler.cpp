#include "engine/simulation/simulation_scheduler.hpp"

namespace engine::simulation {

void SimulationScheduler::clear() noexcept {
    subsystems_.clear();
    observer_cb_ = nullptr;
    observer_user_data_ = nullptr;
}

bool SimulationScheduler::register_subsystem(ISimulationSubsystem* subsystem) {
    if (subsystem == nullptr) {
        return false;
    }
    const std::uint16_t id = subsystem->subsystem_id();
    if (id == kSystemSubsystemId) {
        return false; // ID 0 is reserved for system broadcast
    }
    if (find_subsystem(id) != nullptr) {
        return false; // Reject duplicate ID
    }
    subsystems_.push_back(subsystem);
    return true;
}

bool SimulationScheduler::unregister_subsystem(std::uint16_t subsystem_id) noexcept {
    for (std::size_t i = 0; i < subsystems_.size(); ++i) {
        if (subsystems_[i]->subsystem_id() == subsystem_id) {
            subsystems_.erase(subsystems_.begin() + static_cast<std::ptrdiff_t>(i));
            return true;
        }
    }
    return false;
}

ISimulationSubsystem* SimulationScheduler::find_subsystem(std::uint16_t subsystem_id) const noexcept {
    for (ISimulationSubsystem* sub : subsystems_) {
        if (sub->subsystem_id() == subsystem_id) {
            return sub;
        }
    }
    return nullptr;
}

void SimulationScheduler::set_observer_callback(
    SimulationEventCallback callback,
    void* user_data) noexcept {
    observer_cb_ = callback;
    observer_user_data_ = user_data;
}

void SimulationScheduler::dispatch_event(
    const SimulationEvent& event,
    const SimulationTick& tick) const {
    if (event.subsystem_id == kSystemSubsystemId) {
        // Broadcast in deterministic registration order.
        for (ISimulationSubsystem* sub : subsystems_) {
            sub->on_simulation_event(event, tick);
        }
    } else {
        ISimulationSubsystem* target = find_subsystem(event.subsystem_id);
        if (target != nullptr) {
            target->on_simulation_event(event, tick);
        }
    }

    if (observer_cb_ != nullptr) {
        observer_cb_(event, tick, observer_user_data_);
    }
}

void SimulationScheduler::notify_time_advanced(const SimulationTick& tick) const {
    for (ISimulationSubsystem* sub : subsystems_) {
        sub->on_time_advanced(tick);
    }
}

} // namespace engine::simulation
