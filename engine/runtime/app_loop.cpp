#include "engine/runtime/app_loop.hpp"

#include "engine/logging/logger.hpp"
#include "engine/platform/platform.hpp"

namespace engine::runtime {

ApplicationLoop::~ApplicationLoop() noexcept {
    stop();
}

core::Error ApplicationLoop::start(
    core::EngineContext& context,
    const LoopConfig& loop_config,
    const core::ApplicationHooks& hooks) noexcept {
    if (running_) {
        return core::Error::make(core::ErrorCode::InvalidState, "ApplicationLoop is already running");
    }
    if (!context.is_initialized()) {
        return core::Error::make(core::ErrorCode::NotInitialized, "EngineContext must be initialized first");
    }

    context_ = &context;
    config_ = loop_config;
    hooks_ = hooks;
    frames_executed_ = 0;
    stop_requested_ = false;
    hooks_initialized_ = false;

    const std::uint32_t clamped_dt_ms = (config_.max_frame_dt_ms == 0) ? 1U : config_.max_frame_dt_ms;
    max_delta_seconds_ = static_cast<double>(clamped_dt_ms) / 1000.0;
    target_frame_ns_ = (config_.target_fps > 0) ? (1000000000ULL / config_.target_fps) : 0ULL;

    if (hooks_.on_init != nullptr) {
        const core::Error init_error = hooks_.on_init(hooks_.user_data);
        if (init_error) {
            context_->set_state(core::AppState::Failed);
            ENGINE_LOG_ERROR("runtime", "Application on_init failed: %s (%s)",
                             core::to_string(init_error.code),
                             init_error.message);
            context_ = nullptr;
            return core::Error::make(
                core::ErrorCode::ApplicationInitFailed,
                "Application on_init callback failed");
        }
        hooks_initialized_ = true;
    }

    context_->clock().reset();
    context_->set_state(core::AppState::Running);
    running_ = true;
    return core::Error::ok();
}

bool ApplicationLoop::run_frame() noexcept {
    if (!running_ || context_ == nullptr) {
        return false;
    }
    if (stop_requested_) {
        context_->set_state(core::AppState::Stopping);
        return false;
    }
    if (config_.max_frames > 0 && frames_executed_ >= config_.max_frames) {
        context_->set_state(core::AppState::Stopping);
        return false;
    }

    time::Clock& clock = context_->clock();
    const std::uint64_t frame_start_ns = clock.now_ns();
    const double delta_seconds = clock.tick(max_delta_seconds_);

    bool keep_running = true;
    if (hooks_.on_update != nullptr) {
        keep_running = hooks_.on_update(delta_seconds, hooks_.user_data);
    }

    ++frames_executed_;

    if (!keep_running || stop_requested_) {
        context_->set_state(core::AppState::Stopping);
        return false;
    }
    if (config_.max_frames > 0 && frames_executed_ >= config_.max_frames) {
        context_->set_state(core::AppState::Stopping);
        return false;
    }

    if (config_.sleep_when_idle && target_frame_ns_ > 0) {
        const std::uint64_t frame_end_ns = clock.now_ns();
        const std::uint64_t work_ns =
            (frame_end_ns >= frame_start_ns) ? (frame_end_ns - frame_start_ns) : 0ULL;

        if (work_ns < target_frame_ns_) {
            const std::uint64_t remaining_ns = target_frame_ns_ - work_ns;
            const std::uint32_t sleep_ms = static_cast<std::uint32_t>(remaining_ns / 1000000ULL);
            if (sleep_ms > 0) {
                platform::sleep_milliseconds(sleep_ms);
            }
        }
    }

    return true;
}

void ApplicationLoop::run() noexcept {
    while (run_frame()) {
        // Cooperative single-threaded loop; sleeping happens inside run_frame().
    }
    stop();
}

void ApplicationLoop::request_stop() noexcept {
    stop_requested_ = true;
}

void ApplicationLoop::stop() noexcept {
    if (!running_ && !hooks_initialized_) {
        return;
    }

    if (context_ != nullptr) {
        context_->set_state(core::AppState::Stopping);
    }

    if (hooks_initialized_ && hooks_.on_shutdown != nullptr) {
        hooks_.on_shutdown(hooks_.user_data);
    }

    hooks_initialized_ = false;
    running_ = false;

    if (context_ != nullptr && context_->state() != core::AppState::Failed) {
        context_->set_state(core::AppState::Initialized);
    }
    context_ = nullptr;
}

} // namespace engine::runtime
