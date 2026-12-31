#include "engine/core/lifecycle.hpp"

namespace engine::core {

const char* to_string(AppState state) noexcept {
    switch (state) {
        case AppState::Uninitialized: return "Uninitialized";
        case AppState::Initialized: return "Initialized";
        case AppState::Running: return "Running";
        case AppState::Stopping: return "Stopping";
        case AppState::Stopped: return "Stopped";
        case AppState::Failed: return "Failed";
        default: return "Unknown";
    }
}

} // namespace engine::core
