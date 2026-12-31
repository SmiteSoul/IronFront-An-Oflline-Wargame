#include "tests/test_harness.hpp"

#include <cstdio>

#include "engine/configuration/config.hpp"

namespace engine::tests {

void test_configuration_defaults_validation_and_roundtrip(TestContext& ctx) {
    // Missing file must return FileNotFound and keep safe defaults.
    configuration::AppConfig missing_cfg = {};
    missing_cfg.target_fps = 123;
    const configuration::ConfigLoadReport missing_report =
        configuration::load_config("nonexistent_engine_config_xyz.cfg", missing_cfg);
    CHECK_EQ(ctx, missing_report.status.code, core::ErrorCode::FileNotFound);
    CHECK(ctx, missing_report.used_defaults);
    CHECK_EQ(ctx, missing_cfg.target_fps, static_cast<std::uint32_t>(60));
    CHECK_EQ(ctx, missing_cfg.memory_budget_mb, static_cast<std::uint32_t>(256));

    // Round-trip save and load.
    const char* cfg_path = "engine_test_roundtrip.cfg";
    std::remove(cfg_path);

    configuration::AppConfig saved = {};
    saved.target_fps = 30;
    saved.max_frame_dt_ms = 50;
    saved.memory_budget_mb = 128;
    saved.max_frames = 10;
    saved.log_level = logging::LogLevel::Warning;
    saved.console_logging = false;
    saved.log_file = "runtime.log";

    const core::Error save_err = configuration::save_config(cfg_path, saved);
    CHECK(ctx, save_err.is_ok());

    configuration::AppConfig loaded = {};
    const configuration::ConfigLoadReport load_report =
        configuration::load_config(cfg_path, loaded);
    CHECK(ctx, load_report.status.is_ok());
    CHECK_EQ(ctx, load_report.entries_loaded, static_cast<std::size_t>(7));
    CHECK_EQ(ctx, loaded.target_fps, static_cast<std::uint32_t>(30));
    CHECK_EQ(ctx, loaded.max_frame_dt_ms, static_cast<std::uint32_t>(50));
    CHECK_EQ(ctx, loaded.memory_budget_mb, static_cast<std::uint32_t>(128));
    CHECK_EQ(ctx, loaded.max_frames, static_cast<std::uint32_t>(10));
    CHECK_EQ(ctx, loaded.log_level, logging::LogLevel::Warning);
    CHECK(ctx, !loaded.console_logging);
    CHECK_STREQ(ctx, loaded.log_file.c_str(), "runtime.log");

    // Partially invalid config must retain defaults for bad keys and still parse valid keys.
    const char* invalid_path = "engine_test_invalid.cfg";
    std::FILE* file = std::fopen(invalid_path, "w");
    CHECK(ctx, file != nullptr);
    if (file != nullptr) {
        std::fputs(
            "# comment line\n"
            "; semicolon comment\n"
            "not_a_pair\n"
            "target_fps = 9999\n"
            "max_frame_dt_ms = 80\n"
            "log_level = bogus\n"
            "console_logging = maybe\n"
            "future_unknown_key = 42\n",
            file);
        std::fclose(file);
    }

    configuration::AppConfig partial = {};
    const configuration::ConfigLoadReport invalid_report =
        configuration::load_config(invalid_path, partial);
    CHECK_EQ(ctx, invalid_report.status.code, core::ErrorCode::ConfigValidationError);
    CHECK_EQ(ctx, invalid_report.entries_loaded, static_cast<std::size_t>(1));
    CHECK_EQ(ctx, invalid_report.invalid_lines, static_cast<std::size_t>(1));
    CHECK_EQ(ctx, invalid_report.invalid_values, static_cast<std::size_t>(3));
    CHECK_EQ(ctx, invalid_report.unknown_keys, static_cast<std::size_t>(1));
    CHECK_EQ(ctx, partial.target_fps, static_cast<std::uint32_t>(60));
    CHECK_EQ(ctx, partial.max_frame_dt_ms, static_cast<std::uint32_t>(80));
    CHECK_EQ(ctx, partial.log_level, logging::LogLevel::Info);
    CHECK(ctx, partial.console_logging);

    std::remove(cfg_path);
    std::remove(invalid_path);
}

} // namespace engine::tests
