#ifndef ENGINE_RUNTIME_APP_LOOP_HPP
#define ENGINE_RUNTIME_APP_LOOP_HPP

#include <cstdint>

#include "engine/core/engine_context.hpp"
#include "engine/core/error.hpp"
#include "engine/core/lifecycle.hpp"

namespace engine::runtime {

/// Runtime parameters controlling the single-threaded main loop.
struct LoopConfig {
    /// Target updates per second. 0 runs without sleep throttling.
    std::uint32_t target_fps = 60;
    /// Upper clamp for per-frame delta time in milliseconds.
    std::uint32_t max_frame_dt_ms = 100;
    /// Optional frame limit (0 = run until request_stop() or on_update() returns false).
    std::uint32_t max_frames = 0;
    /// When true and target_fps > 0, sleeps remaining frame budget to avoid high CPU usage.
    bool sleep_when_idle = true;
};

/// Single-threaded cooperative application loop.
/// Structured so run_frame() can either be driven by run() on native targets
/// or invoked by an external scheduler (such as Emscripten) in the future.
class ApplicationLoop {
public:
    ApplicationLoop() noexcept = default;
    ~ApplicationLoop() noexcept;

    ApplicationLoop(const ApplicationLoop&) = delete;
    ApplicationLoop& operator=(const ApplicationLoop&) = delete;

    /// Begins a loop session using an initialized EngineContext and optional hooks.
    core::Error start(
        core::EngineContext& context,
        const LoopConfig& loop_config,
        const core::ApplicationHooks& hooks = {}) noexcept;

    /// Executes a single iteration of the main loop without dynamic allocation.
    /// Returns true if the loop should continue, false if it has stopped.
    bool run_frame() noexcept;

    /// Drives run_frame() until stopped, then calls stop().
    void run() noexcept;

    /// Requests a graceful stop at the next safe point.
    void request_stop() noexcept;

    /// Invokes on_shutdown (if active) and clears the running state.
    /// Safe to call multiple times.
    void stop() noexcept;

    /// Returns true while the loop session is active and not yet stopped.
    bool is_running() const noexcept { return running_; }

    /// Returns the number of update frames executed in this session.
    std::uint64_t frames_executed() const noexcept { return frames_executed_; }

private:
    core::EngineContext* context_ = nullptr;
    LoopConfig config_ = {};
    core::ApplicationHooks hooks_ = {};
    double max_delta_seconds_ = 0.1;
    std::uint64_t target_frame_ns_ = 0;
    std::uint64_t frames_executed_ = 0;
    bool running_ = false;
    bool stop_requested_ = false;
    bool hooks_initialized_ = false;
};

} // namespace engine::runtime

#endif // ENGINE_RUNTIME_APP_LOOP_HPP
