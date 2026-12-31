#include "tests/test_harness.hpp"

#include <cstdio>
#include <cstring>
#include <string>

#include "engine/logging/log_level.hpp"
#include "engine/logging/logger.hpp"
#include "engine/platform/platform.hpp"

namespace engine::tests {

namespace {

std::string read_entire_file(const char* path) {
    std::FILE* file = std::fopen(path, "r");
    if (file == nullptr) {
        return {};
    }
    std::string content;
    char chunk[256];
    std::size_t read_count = 0;
    while ((read_count = std::fread(chunk, 1, sizeof(chunk), file)) > 0) {
        content.append(chunk, read_count);
    }
    std::fclose(file);
    return content;
}

} // namespace

void test_logging_levels_and_file_output(TestContext& ctx) {
    logging::LogLevel parsed = logging::LogLevel::Off;
    CHECK(ctx, logging::parse_log_level("debug", parsed));
    CHECK_EQ(ctx, parsed, logging::LogLevel::Debug);
    CHECK(ctx, logging::parse_log_level("WARN", parsed));
    CHECK_EQ(ctx, parsed, logging::LogLevel::Warning);
    CHECK(ctx, logging::parse_log_level("Warning", parsed));
    CHECK_EQ(ctx, parsed, logging::LogLevel::Warning);
    CHECK(ctx, !logging::parse_log_level("invalid_level", parsed));

    const char* log_path = "engine_test_output.log";
    std::remove(log_path);

    CHECK(ctx, platform::initialize());

    logging::LoggerConfig cfg = {};
    cfg.min_level = logging::LogLevel::Warning;
    cfg.console_enabled = false;
    cfg.file_path = log_path;
    cfg.truncate_file = true;

    const core::Error init_err = logging::initialize(cfg);
    CHECK(ctx, init_err.is_ok());
    CHECK(ctx, logging::is_initialized());
    CHECK(ctx, logging::is_file_open());

    ENGINE_LOG_INFO("test", "this_info_must_be_filtered");
    ENGINE_LOG_WARN("test", "warning_marker_%d", 42);
    ENGINE_LOG_ERROR("test", "error_marker_%s", "ok");

    logging::set_level(logging::LogLevel::Info);
    ENGINE_LOG_INFO("test", "info_after_threshold_change");

    logging::shutdown();
    CHECK(ctx, !logging::is_initialized());
    CHECK(ctx, !logging::is_file_open());

    const std::string contents = read_entire_file(log_path);
    CHECK(ctx, contents.find("this_info_must_be_filtered") == std::string::npos);
    CHECK(ctx, contents.find("warning_marker_42") != std::string::npos);
    CHECK(ctx, contents.find("error_marker_ok") != std::string::npos);
    CHECK(ctx, contents.find("info_after_threshold_change") != std::string::npos);

    std::remove(log_path);
    platform::shutdown();
}

} // namespace engine::tests
