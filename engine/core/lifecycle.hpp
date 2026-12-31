#ifndef ENGINE_CORE_LIFECYCLE_HPP
#define ENGINE_CORE_LIFECYCLE_HPP

#include <cstdint>

#include "engine/core/error.hpp"

namespace engine::core {

/// Explicit states of the engine/application lifecycle.
enum class AppState : std::uint8_t {
    Uninitialized = 0,
    Initialized,
    Running,
    Stopping,
    Stopped,
    Failed
};

/// Returns a readable name for an AppState value.
const char* to_string(AppState state) noexcept;

/// Minimal lifecycle hook interface that future applications can implement
/// without coupling application logic to engine internals.
struct ApplicationHooks {
    using InitFn = Error (*)(void* user_data);
    using UpdateFn = bool (*)(double delta_seconds, void* user_data);
    using ShutdownFn = void (*)(void* user_data);

    /// Called once during startup after engine subsystems are initialized.
    InitFn on_init = nullptr;
    /// Called once per frame with clamped delta time in seconds.
    /// Returning false requests a graceful shutdown.
    UpdateFn on_update = nullptr;
    /// Called once during shutdown before engine subsystems are torn down.
    ShutdownFn on_shutdown = nullptr;
    /// Opaque pointer forwarded to every callback (may be nullptr).
    void* user_data = nullptr;
};

} // namespace engine::core

#endif // ENGINE_CORE_LIFECYCLE_HPP
