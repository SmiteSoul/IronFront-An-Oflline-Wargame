#ifndef ENGINE_LOGGING_LOG_LEVEL_HPP
#define ENGINE_LOGGING_LOG_LEVEL_HPP

#include <cstdint>
#include <string_view>

namespace engine::logging {

/// Severity levels for engine log messages.
enum class LogLevel : std::uint8_t {
    Trace = 0,
    Debug = 1,
    Info = 2,
    Warning = 3,
    Error = 4,
    Fatal = 5,
    Off = 6
};

/// Returns a fixed-width uppercase label suitable for log output.
constexpr const char* to_string(LogLevel level) noexcept {
    switch (level) {
        case LogLevel::Trace: return "TRACE";
        case LogLevel::Debug: return "DEBUG";
        case LogLevel::Info: return "INFO";
        case LogLevel::Warning: return "WARN";
        case LogLevel::Error: return "ERROR";
        case LogLevel::Fatal: return "FATAL";
        case LogLevel::Off: return "OFF";
        default: return "UNKNOWN";
    }
}

/// Case-insensitive ASCII parser for log level names.
/// Returns true and writes `out_level` on success.
inline bool parse_log_level(std::string_view text, LogLevel& out_level) noexcept {
    auto ascii_lower = [](char ch) noexcept -> char {
        return (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch - 'A' + 'a') : ch;
    };

    auto equals_icase = [&](std::string_view a, std::string_view b) noexcept -> bool {
        if (a.size() != b.size()) {
            return false;
        }
        for (std::size_t i = 0; i < a.size(); ++i) {
            if (ascii_lower(a[i]) != ascii_lower(b[i])) {
                return false;
            }
        }
        return true;
    };

    if (equals_icase(text, "trace")) {
        out_level = LogLevel::Trace;
        return true;
    }
    if (equals_icase(text, "debug")) {
        out_level = LogLevel::Debug;
        return true;
    }
    if (equals_icase(text, "info")) {
        out_level = LogLevel::Info;
        return true;
    }
    if (equals_icase(text, "warning") || equals_icase(text, "warn")) {
        out_level = LogLevel::Warning;
        return true;
    }
    if (equals_icase(text, "error")) {
        out_level = LogLevel::Error;
        return true;
    }
    if (equals_icase(text, "fatal")) {
        out_level = LogLevel::Fatal;
        return true;
    }
    if (equals_icase(text, "off")) {
        out_level = LogLevel::Off;
        return true;
    }
    return false;
}

} // namespace engine::logging

#endif // ENGINE_LOGGING_LOG_LEVEL_HPP
