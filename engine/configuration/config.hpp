#ifndef ENGINE_CONFIGURATION_CONFIG_HPP
#define ENGINE_CONFIGURATION_CONFIG_HPP

#include <cstddef>
#include <cstdint>
#include <string>

#include "engine/core/error.hpp"
#include "engine/logging/log_level.hpp"

namespace engine::configuration {

/// Minimal infrastructure configuration values.
/// Strictly limited to foundation settings; contains no application/game fields.
struct AppConfig {
    /// Desired loop update frequency in frames per second (0 = uncapped, valid: 0..240).
    std::uint32_t target_fps = 60;
    /// Maximum clamped frame delta time in milliseconds (valid: 1..1000).
    std::uint32_t max_frame_dt_ms = 100;
    /// Soft memory budget target in MiB (valid: 1..2048).
    std::uint32_t memory_budget_mb = 256;
    /// Optional hard limit on loop iterations (0 = run until stop is requested).
    std::uint32_t max_frames = 0;
    /// Runtime minimum log severity.
    logging::LogLevel log_level = logging::LogLevel::Info;
    /// Whether log messages are printed to stdout/stderr.
    bool console_logging = true;
    /// Optional log file path. Empty disables file logging.
    std::string log_file;
};

/// Detailed outcome produced when loading a configuration file.
struct ConfigLoadReport {
    core::Error status = core::Error::ok();
    std::size_t entries_loaded = 0;
    std::size_t invalid_lines = 0;
    std::size_t invalid_values = 0;
    std::size_t unknown_keys = 0;
    bool used_defaults = false;
};

/// Loads a simple key=value configuration file into `out_config`.
/// Always populates `out_config` with valid defaults first, so missing or
/// partially invalid files never leave the configuration in a broken state.
ConfigLoadReport load_config(const char* file_path, AppConfig& out_config) noexcept;

/// Writes `config` to a human-readable key=value configuration file.
core::Error save_config(const char* file_path, const AppConfig& config) noexcept;

} // namespace engine::configuration

#endif // ENGINE_CONFIGURATION_CONFIG_HPP
