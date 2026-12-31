#include "tests/test_harness.hpp"

#include <cstdint>

#include "engine/configuration/config.hpp"
#include "engine/core/engine_context.hpp"
#include "engine/memory/memory_tracker.hpp"
#include "engine/platform/platform.hpp"
#include "engine/runtime/app_loop.hpp"
#include "engine/time/clock.hpp"

namespace engine::tests {

namespace {

struct LoopTestState {
    int init_calls = 0;
    int update_calls = 0;
    int shutdown_calls = 0;
    int stop_after = 0;
    double last_dt = 0.0;
};

core::Error on_test_init(void* user_data) noexcept {
    auto* state = static_cast<LoopTestState*>(user_data);
    ++state->init_calls;
    return core::Error::ok();
}

bool on_test_update(double dt, void* user_data) noexcept {
    auto* state = static_cast<LoopTestState*>(user_data);
    ++state->update_calls;
    state->last_dt = dt;
    if (state->stop_after > 0 && state->update_calls >= state->stop_after) {
        return false;
    }
    return true;
}

void on_test_shutdown(void* user_data) noexcept {
    auto* state = static_cast<LoopTestState*>(user_data);
    ++state->shutdown_calls;
}

} // namespace

void test_clock_and_application_loop(TestContext& ctx) {
    CHECK(ctx, platform::initialize());

    time::Clock clock;
    clock.reset();
    platform::sleep_milliseconds(15);
    // Clamp below sleep duration to verify delta clamping works.
    const double clamped_dt = clock.tick(0.005);
    CHECK(ctx, clamped_dt >= 0.0);
    CHECK(ctx, clamped_dt <= 0.005);
    CHECK_EQ(ctx, clock.frame_count(), static_cast<std::uint64_t>(1));
    CHECK(ctx, clock.elapsed_ns() >= 10000000ULL);
    platform::shutdown();

    configuration::AppConfig config = {};
    config.console_logging = false;
    config.log_level = logging::LogLevel::Off;
    config.target_fps = 60;
    config.max_frame_dt_ms = 50;

    core::EngineContext context;
    CHECK(ctx, context.initialize(config).is_ok());

    LoopTestState state = {};
    state.stop_after = 5;

    core::ApplicationHooks hooks = {};
    hooks.on_init = on_test_init;
    hooks.on_update = on_test_update;
    hooks.on_shutdown = on_test_shutdown;
    hooks.user_data = &state;

    runtime::LoopConfig loop_cfg = {};
    loop_cfg.target_fps = 60;
    loop_cfg.max_frame_dt_ms = 50;
    loop_cfg.max_frames = 20;
    loop_cfg.sleep_when_idle = true;

    runtime::ApplicationLoop loop;
    CHECK(ctx, loop.start(context, loop_cfg, hooks).is_ok());
    CHECK_EQ(ctx, context.state(), core::AppState::Running);
    CHECK_EQ(ctx, state.init_calls, 1);

    const std::uint64_t allocs_before_loop = memory::get_stats().total_allocations;
    const std::uint64_t loop_start_ns = context.clock().now_ns();
    loop.run();
    const std::uint64_t loop_elapsed_ns = context.clock().now_ns() - loop_start_ns;
    const std::uint64_t allocs_after_loop = memory::get_stats().total_allocations;

    CHECK(ctx, !loop.is_running());
    CHECK_EQ(ctx, state.update_calls, 5);
    CHECK_EQ(ctx, state.shutdown_calls, 1);
    CHECK_EQ(ctx, loop.frames_executed(), static_cast<std::uint64_t>(5));
    CHECK_EQ(ctx, context.state(), core::AppState::Initialized);
    // Steady loop frames must perform zero tracked dynamic allocations.
    CHECK_EQ(ctx, allocs_after_loop, allocs_before_loop);
    // 5 frames at ~60 FPS with sleep_when_idle should take at least ~40 ms (4 sleeps).
    CHECK(ctx, loop_elapsed_ns >= 40000000ULL);

    // Also verify max_frames hard cap.
    state = LoopTestState{};
    loop_cfg.max_frames = 3;
    loop_cfg.target_fps = 0;
    loop_cfg.sleep_when_idle = false;
    CHECK(ctx, loop.start(context, loop_cfg, hooks).is_ok());
    loop.run();
    CHECK_EQ(ctx, state.update_calls, 3);
    CHECK_EQ(ctx, state.shutdown_calls, 1);

    context.shutdown();
    CHECK_EQ(ctx, context.state(), core::AppState::Stopped);
}

} // namespace engine::tests
