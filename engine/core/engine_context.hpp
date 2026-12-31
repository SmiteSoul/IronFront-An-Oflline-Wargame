#ifndef ENGINE_CORE_ENGINE_CONTEXT_HPP
#define ENGINE_CORE_ENGINE_CONTEXT_HPP

#include "engine/configuration/config.hpp"
#include "engine/core/error.hpp"
#include "engine/core/lifecycle.hpp"
#include "engine/time/clock.hpp"

namespace engine::core {

/// Coordinates initialization, state transitions, and orderly reverse-order
/// shutdown of the engine's foundational subsystems.
class EngineContext {
public:
    EngineContext() noexcept = default;
    ~EngineContext() noexcept;

    EngineContext(const EngineContext&) = delete;
    EngineContext& operator=(const EngineContext&) = delete;
    EngineContext(EngineContext&&) = delete;
    EngineContext& operator=(EngineContext&&) = delete;

    /// Initializes platform, memory tracker, logger, and monotonic clock.
    /// If opening the configured log file fails, console logging remains active
    /// and a non-fatal warning is logged while initialization succeeds.
    Error initialize(const configuration::AppConfig& config) noexcept;

    /// Shuts down all initialized subsystems in reverse order.
    /// Safe to call multiple times.
    void shutdown() noexcept;

    /// Returns the current lifecycle state.
    AppState state() const noexcept { return state_; }

    /// Updates lifecycle state (used by runtime loop coordination).
    void set_state(AppState state) noexcept { state_ = state; }

    /// Returns the last recorded fatal or initialization error.
    Error last_error() const noexcept { return last_error_; }

    /// Returns true when the engine has been initialized and not yet shut down.
    bool is_initialized() const noexcept {
        return state_ == AppState::Initialized ||
               state_ == AppState::Running ||
               state_ == AppState::Stopping;
    }

    /// Returns the active engine configuration.
    const configuration::AppConfig& config() const noexcept { return config_; }

    /// Returns mutable access to the engine monotonic clock.
    time::Clock& clock() noexcept { return clock_; }

    /// Returns read-only access to the engine monotonic clock.
    const time::Clock& clock() const noexcept { return clock_; }

private:
    configuration::AppConfig config_ = {};
    time::Clock clock_ = {};
    AppState state_ = AppState::Uninitialized;
    Error last_error_ = Error::ok();
    bool platform_initialized_ = false;
    bool memory_initialized_ = false;
    bool logging_initialized_ = false;
};

} // namespace engine::core

#endif // ENGINE_CORE_ENGINE_CONTEXT_HPP
