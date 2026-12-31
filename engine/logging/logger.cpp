#include "engine/logging/logger.hpp"

#include <cinttypes>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string_view>

#include "engine/platform/platform.hpp"

namespace engine::logging {
namespace {

constexpr std::size_t kLogBufferSize = 1024;

bool g_initialized = false;
LogLevel g_min_level = LogLevel::Info;
bool g_console_enabled = true;
std::FILE* g_log_file = nullptr;
std::uint64_t g_start_time_ns = 0;

} // namespace

core::Error initialize(const LoggerConfig& config) noexcept {
    if (g_log_file != nullptr) {
        std::fclose(g_log_file);
        g_log_file = nullptr;
    }

    g_min_level = config.min_level;
    g_console_enabled = config.console_enabled;
    g_start_time_ns = platform::get_monotonic_time_ns();
    g_initialized = true;

    if (config.file_path != nullptr && config.file_path[0] != '\0') {
        const char* mode = config.truncate_file ? "w" : "a";
        g_log_file = std::fopen(config.file_path, mode);
        if (g_log_file == nullptr) {
            return core::Error::make(core::ErrorCode::IoFailure, "Failed to open log file");
        }
    }

    return core::Error::ok();
}

void shutdown() noexcept {
    if (g_log_file != nullptr) {
        std::fflush(g_log_file);
        std::fclose(g_log_file);
        g_log_file = nullptr;
    }
    g_initialized = false;
}

bool is_initialized() noexcept {
    return g_initialized;
}

bool is_file_open() noexcept {
    return g_log_file != nullptr;
}

void set_level(LogLevel level) noexcept {
    g_min_level = level;
}

LogLevel get_level() noexcept {
    return g_min_level;
}

void set_console_enabled(bool enabled) noexcept {
    g_console_enabled = enabled;
}

void flush() noexcept {
    if (g_log_file != nullptr) {
        std::fflush(g_log_file);
    }
}

void log(LogLevel level, const char* category, const char* format, ...) noexcept {
    if (!g_initialized || format == nullptr) {
        return;
    }
    if (g_min_level == LogLevel::Off || static_cast<int>(level) < static_cast<int>(g_min_level)) {
        return;
    }
    if (!g_console_enabled && g_log_file == nullptr) {
        return;
    }

    const std::uint64_t now_ns = platform::get_monotonic_time_ns();
    const std::uint64_t elapsed_ms = (now_ns >= g_start_time_ns)
        ? (now_ns - g_start_time_ns) / 1000000ULL
        : 0ULL;

    char buffer[kLogBufferSize];
    const char* safe_category = (category != nullptr && category[0] != '\0') ? category : "engine";

    const int prefix_len = std::snprintf(
        buffer,
        sizeof(buffer),
        "[%8" PRIu64 " ms] [%-5s] [%s] ",
        elapsed_ms,
        to_string(level),
        safe_category);

    std::size_t total_len = 0;
    if (prefix_len > 0) {
        total_len = (static_cast<std::size_t>(prefix_len) < sizeof(buffer) - 2)
            ? static_cast<std::size_t>(prefix_len)
            : (sizeof(buffer) - 2);
    }

    va_list args;
    va_start(args, format);
    const int msg_len = std::vsnprintf(
        buffer + total_len,
        sizeof(buffer) - total_len - 1, // Reserve space for trailing '\n'.
        format,
        args);
    va_end(args);

    if (msg_len > 0) {
        const std::size_t remaining = sizeof(buffer) - total_len - 2;
        const std::size_t copy_len = (static_cast<std::size_t>(msg_len) < remaining)
            ? static_cast<std::size_t>(msg_len)
            : remaining;
        total_len += copy_len;
    }

    buffer[total_len++] = '\n';
    buffer[total_len] = '\0';

    if (g_console_enabled) {
        const bool is_error = (static_cast<int>(level) >= static_cast<int>(LogLevel::Error));
        platform::write_console(std::string_view(buffer, total_len), is_error);
    }

    if (g_log_file != nullptr) {
        std::fwrite(buffer, 1, total_len, g_log_file);
        // Flush immediately on warnings/errors so crashes do not lose diagnostics,
        // while keeping normal Info writes buffered for slow HDDs.
        if (static_cast<int>(level) >= static_cast<int>(LogLevel::Warning)) {
            std::fflush(g_log_file);
        }
    }
}

} // namespace engine::logging
