#include "tests/test_harness.hpp"

#include "engine/configuration/config.hpp"
#include "engine/core/engine_context.hpp"
#include "engine/core/error.hpp"
#include "engine/core/lifecycle.hpp"

namespace engine::tests {

void test_error_helpers(TestContext& ctx) {
    const core::Error ok = core::Error::ok();
    CHECK(ctx, ok.is_ok());
    CHECK(ctx, !static_cast<bool>(ok));
    CHECK_STREQ(ctx, core::to_string(ok.code), "None");

    const core::Error err = core::Error::make(core::ErrorCode::InvalidArgument, "bad arg");
    CHECK(ctx, !err.is_ok());
    CHECK(ctx, static_cast<bool>(err));
    CHECK_EQ(ctx, err.code, core::ErrorCode::InvalidArgument);
    CHECK_STREQ(ctx, err.message, "bad arg");
    CHECK_STREQ(ctx, core::to_string(err.code), "InvalidArgument");
}

void test_engine_lifecycle_init_and_shutdown(TestContext& ctx) {
    configuration::AppConfig config = {};
    config.console_logging = false;
    config.log_level = logging::LogLevel::Off;
    config.memory_budget_mb = 256;

    core::EngineContext context;
    CHECK_EQ(ctx, context.state(), core::AppState::Uninitialized);
    CHECK(ctx, !context.is_initialized());

    const core::Error first_init = context.initialize(config);
    CHECK(ctx, first_init.is_ok());
    CHECK_EQ(ctx, context.state(), core::AppState::Initialized);
    CHECK(ctx, context.is_initialized());

    // Double initialization must be rejected cleanly.
    const core::Error second_init = context.initialize(config);
    CHECK_EQ(ctx, second_init.code, core::ErrorCode::AlreadyInitialized);
    CHECK_EQ(ctx, context.state(), core::AppState::Initialized);

    context.shutdown();
    CHECK_EQ(ctx, context.state(), core::AppState::Stopped);
    CHECK(ctx, !context.is_initialized());

    // Repeated shutdown must remain safe and idempotent.
    context.shutdown();
    CHECK_EQ(ctx, context.state(), core::AppState::Stopped);
}

} // namespace engine::tests
