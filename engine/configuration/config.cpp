#include "engine/configuration/config.hpp"

#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

namespace engine::configuration {
namespace {

constexpr std::size_t kLineBufferSize = 512;

bool is_ascii_space(char ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

std::string_view trim(std::string_view view) noexcept {
    std::size_t start = 0;
    while (start < view.size() && is_ascii_space(view[start])) {
        ++start;
    }
    std::size_t end = view.size();
    while (end > start && is_ascii_space(view[end - 1])) {
        --end;
    }
    return view.substr(start, end - start);
}

bool equals_icase(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        const char ca = (a[i] >= 'A' && a[i] <= 'Z') ? static_cast<char>(a[i] - 'A' + 'a') : a[i];
        const char cb = (b[i] >= 'A' && b[i] <= 'Z') ? static_cast<char>(b[i] - 'A' + 'a') : b[i];
        if (ca != cb) {
            return false;
        }
    }
    return true;
}

bool parse_uint32_in_range(
    std::string_view text,
    std::uint32_t min_value,
    std::uint32_t max_value,
    std::uint32_t& out_value) noexcept {
    if (text.empty() || text.size() >= 32) {
        return false;
    }

    char temp[32];
    std::memcpy(temp, text.data(), text.size());
    temp[text.size()] = '\0';

    if (temp[0] == '-' || temp[0] == '+') {
        return false;
    }

    errno = 0;
    char* end_ptr = nullptr;
    const unsigned long parsed = std::strtoul(temp, &end_ptr, 10);
    if (errno != 0 || end_ptr == temp || *end_ptr != '\0') {
        return false;
    }
    if (parsed < static_cast<unsigned long>(min_value) ||
        parsed > static_cast<unsigned long>(max_value)) {
        return false;
    }

    out_value = static_cast<std::uint32_t>(parsed);
    return true;
}

bool parse_bool(std::string_view text, bool& out_value) noexcept {
    if (equals_icase(text, "true") || text == "1" || equals_icase(text, "yes") ||
        equals_icase(text, "on")) {
        out_value = true;
        return true;
    }
    if (equals_icase(text, "false") || text == "0" || equals_icase(text, "no") ||
        equals_icase(text, "off")) {
        out_value = false;
        return true;
    }
    return false;
}

std::string_view strip_optional_quotes(std::string_view value) noexcept {
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
        return value.substr(1, value.size() - 2);
    }
    return value;
}

} // namespace

ConfigLoadReport load_config(const char* file_path, AppConfig& out_config) noexcept {
    ConfigLoadReport report = {};
    out_config = AppConfig{};

    if (file_path == nullptr || file_path[0] == '\0') {
        report.status = core::Error::make(core::ErrorCode::InvalidArgument, "Config path is empty");
        report.used_defaults = true;
        return report;
    }

    std::FILE* file = std::fopen(file_path, "r");
    if (file == nullptr) {
        report.status = core::Error::make(core::ErrorCode::FileNotFound, "Config file not found; using defaults");
        report.used_defaults = true;
        return report;
    }

    char line_buffer[kLineBufferSize];
    while (std::fgets(line_buffer, static_cast<int>(sizeof(line_buffer)), file) != nullptr) {
        const std::size_t raw_len = std::strlen(line_buffer);
        // Reject lines truncated by the fixed buffer by consuming the remainder.
        if (raw_len == sizeof(line_buffer) - 1 && line_buffer[raw_len - 1] != '\n') {
            int ch = 0;
            while ((ch = std::fgetc(file)) != EOF && ch != '\n') {
            }
            ++report.invalid_lines;
            continue;
        }

        const std::string_view line = trim(std::string_view(line_buffer, raw_len));
        if (line.empty() || line.front() == '#' || line.front() == ';') {
            continue;
        }

        const std::size_t equals_pos = line.find('=');
        if (equals_pos == std::string_view::npos || equals_pos == 0) {
            ++report.invalid_lines;
            continue;
        }

        const std::string_view key = trim(line.substr(0, equals_pos));
        const std::string_view value = trim(line.substr(equals_pos + 1));
        if (key.empty()) {
            ++report.invalid_lines;
            continue;
        }

        if (equals_icase(key, "target_fps")) {
            std::uint32_t parsed = 0;
            if (parse_uint32_in_range(value, 0, 240, parsed)) {
                out_config.target_fps = parsed;
                ++report.entries_loaded;
            } else {
                ++report.invalid_values;
            }
        } else if (equals_icase(key, "max_frame_dt_ms")) {
            std::uint32_t parsed = 0;
            if (parse_uint32_in_range(value, 1, 1000, parsed)) {
                out_config.max_frame_dt_ms = parsed;
                ++report.entries_loaded;
            } else {
                ++report.invalid_values;
            }
        } else if (equals_icase(key, "memory_budget_mb")) {
            std::uint32_t parsed = 0;
            if (parse_uint32_in_range(value, 1, 2048, parsed)) {
                out_config.memory_budget_mb = parsed;
                ++report.entries_loaded;
            } else {
                ++report.invalid_values;
            }
        } else if (equals_icase(key, "max_frames")) {
            std::uint32_t parsed = 0;
            if (parse_uint32_in_range(value, 0, 0xFFFFFFFFU, parsed)) {
                out_config.max_frames = parsed;
                ++report.entries_loaded;
            } else {
                ++report.invalid_values;
            }
        } else if (equals_icase(key, "log_level")) {
            logging::LogLevel level = logging::LogLevel::Info;
            if (logging::parse_log_level(value, level)) {
                out_config.log_level = level;
                ++report.entries_loaded;
            } else {
                ++report.invalid_values;
            }
        } else if (equals_icase(key, "console_logging")) {
            bool flag = true;
            if (parse_bool(value, flag)) {
                out_config.console_logging = flag;
                ++report.entries_loaded;
            } else {
                ++report.invalid_values;
            }
        } else if (equals_icase(key, "log_file")) {
            const std::string_view unquoted = strip_optional_quotes(value);
            out_config.log_file.assign(unquoted.data(), unquoted.size());
            ++report.entries_loaded;
        } else {
            ++report.unknown_keys;
        }
    }

    const bool read_error = (std::ferror(file) != 0);
    std::fclose(file);

    if (read_error) {
        report.status = core::Error::make(core::ErrorCode::IoFailure, "Error while reading config file");
    } else if (report.invalid_lines > 0 || report.invalid_values > 0 || report.unknown_keys > 0) {
        report.status = core::Error::make(
            core::ErrorCode::ConfigValidationError,
            "Config loaded with invalid or unknown entries; defaults kept where needed");
    } else {
        report.status = core::Error::ok();
    }

    return report;
}

core::Error save_config(const char* file_path, const AppConfig& config) noexcept {
    if (file_path == nullptr || file_path[0] == '\0') {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Config path is empty");
    }

    std::FILE* file = std::fopen(file_path, "w");
    if (file == nullptr) {
        return core::Error::make(core::ErrorCode::IoFailure, "Failed to open config file for writing");
    }

    const int written = std::fprintf(
        file,
        "# Engine Foundation Configuration\n"
        "target_fps = %u\n"
        "max_frame_dt_ms = %u\n"
        "memory_budget_mb = %u\n"
        "max_frames = %u\n"
        "log_level = %s\n"
        "console_logging = %s\n"
        "log_file = %s\n",
        config.target_fps,
        config.max_frame_dt_ms,
        config.memory_budget_mb,
        config.max_frames,
        logging::to_string(config.log_level),
        config.console_logging ? "true" : "false",
        config.log_file.c_str());

    const bool write_error = (written < 0) || (std::ferror(file) != 0);
    const bool close_error = (std::fclose(file) != 0);

    if (write_error || close_error) {
        return core::Error::make(core::ErrorCode::IoFailure, "Failed while writing config file");
    }

    return core::Error::ok();
}

} // namespace engine::configuration
