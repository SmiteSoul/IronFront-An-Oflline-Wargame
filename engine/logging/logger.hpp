#ifndef ENGINE_LOGGING_LOGGER_HPP
#define ENGINE_LOGGING_LOGGER_HPP

#include <cstdint>

#include "engine/core/error.hpp"
#include "engine/logging/log_level.hpp"

// Verbose log levels (Trace/Debug) compile out completely in Release builds
// unless ENGINE_ENABLE_VERBOSE_LOGS is explicitly overridden to 1.
#ifndef ENGINE_ENABLE_VERBOSE_LOGS
#if defined(NDEBUG)
#define ENGINE_ENABLE_VERBOSE_LOGS 0
#else
#define ENGINE_ENABLE_VERBOSE_LOGS 1
#endif
#endif

namespace engine::logging {

/// Configuration passed when initializing the logger.
struct LoggerConfig {
    LogLevel min_level = LogLevel::Info;
    bool console_enabled = true;
    /// Optional path to a log file. Empty or nullptr disables file logging.
    const char* file_path = nullptr;
    /// When true, overwrites existing file contents; otherwise appends.
    bool truncate_file = true;
};

/// Initializes console and optional file logging.
/// If opening the requested log file fails, console logging remains active
/// and an IoFailure error is returned.
core::Error initialize(const LoggerConfig& config) noexcept;

/// Flushes and closes any open log file and marks the logger uninitialized.
void shutdown() noexcept;

/// Returns whether the logger is currently initialized.
bool is_initialized() noexcept;

/// Returns whether a log file is currently open.
bool is_file_open() noexcept;

/// Changes the runtime minimum log severity threshold.
void set_level(LogLevel level) noexcept;

/// Returns the active runtime minimum log severity threshold.
LogLevel get_level() noexcept;

/// Enables or disables console output at runtime.
void set_console_enabled(bool enabled) noexcept;

/// Flushes pending buffered writes to the active log file (if open).
void flush() noexcept;

/// Formats and emits a single log message using a fixed stack buffer (no heap allocation).
void log(LogLevel level, const char* category, const char* format, ...) noexcept;

} // namespace engine::logging

#if ENGINE_ENABLE_VERBOSE_LOGS
#define ENGINE_LOG_TRACE(category, ...) \
    ::engine::logging::log(::engine::logging::LogLevel::Trace, (category), __VA_ARGS__)
#define ENGINE_LOG_DEBUG(category, ...) \
    ::engine::logging::log(::engine::logging::LogLevel::Debug, (category), __VA_ARGS__)
#else
#define ENGINE_LOG_TRACE(category, ...) ((void)0)
#define ENGINE_LOG_DEBUG(category, ...) ((void)0)
#endif

#define ENGINE_LOG_INFO(category, ...) \
    ::engine::logging::log(::engine::logging::LogLevel::Info, (category), __VA_ARGS__)
#define ENGINE_LOG_WARN(category, ...) \
    ::engine::logging::log(::engine::logging::LogLevel::Warning, (category), __VA_ARGS__)
#define ENGINE_LOG_ERROR(category, ...) \
    ::engine::logging::log(::engine::logging::LogLevel::Error, (category), __VA_ARGS__)
#define ENGINE_LOG_FATAL(category, ...) \
    ::engine::logging::log(::engine::logging::LogLevel::Fatal, (category), __VA_ARGS__)

#endif // ENGINE_LOGGING_LOGGER_HPP
