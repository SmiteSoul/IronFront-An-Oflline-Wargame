#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "engine/configuration/config.hpp"
#include "engine/core/engine_context.hpp"
#include "engine/core/error.hpp"
#include "engine/logging/logger.hpp"
#include "engine/memory/memory_tracker.hpp"
#include "engine/runtime/app_loop.hpp"

namespace {

volatile std::sig_atomic_t g_signal_stop = 0;

void handle_interrupt_signal(int /*signal_value*/) noexcept {
    g_signal_stop = 1;
}

struct CliOptions {
    const char* config_path = "engine.cfg";
    bool has_max_frames_override = false;
    std::uint32_t max_frames_override = 0;
    bool show_help = false;
};

bool parse_uint32_arg(const char* text, std::uint32_t& out_value) noexcept {
    if (text == nullptr || text[0] == '\0' || text[0] == '-' || text[0] == '+') {
        return false;
    }
    errno = 0;
    char* end_ptr = nullptr;
    const unsigned long parsed = std::strtoul(text, &end_ptr, 10);
    if (errno != 0 || end_ptr == text || *end_ptr != '\0' || parsed > 0xFFFFFFFFUL) {
        return false;
    }
    out_value = static_cast<std::uint32_t>(parsed);
    return true;
}

bool parse_cli_args(int argc, char** argv, CliOptions& out_options) noexcept {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0) {
            out_options.show_help = true;
            return true;
        }
        if (std::strcmp(argv[i], "--config") == 0 && (i + 1) < argc) {
            out_options.config_path = argv[++i];
        } else if (std::strcmp(argv[i], "--max-frames") == 0 && (i + 1) < argc) {
            std::uint32_t value = 0;
            if (!parse_uint32_arg(argv[++i], value)) {
                return false;
            }
            out_options.has_max_frames_override = true;
            out_options.max_frames_override = value;
        } else {
            return false;
        }
    }
    return true;
}

bool on_foundation_update(double /*delta_seconds*/, void* user_data) noexcept {
    if (g_signal_stop != 0) {
        auto* loop = static_cast<engine::runtime::ApplicationLoop*>(user_data);
        if (loop != nullptr) {
            loop->request_stop();
        }
        return false;
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    CliOptions cli = {};
    if (!parse_cli_args(argc, argv, cli)) {
        std::fprintf(stderr, "Invalid arguments. Use --help for usage.\n");
        return 1;
    }

    if (cli.show_help) {
        std::printf(
            "Engine Foundation Executable\n"
            "Usage:\n"
            "  engine_app [--config <path>] [--max-frames <n>] [--help]\n");
        return 0;
    }

    std::signal(SIGINT, handle_interrupt_signal);
#if defined(SIGTERM)
    std::signal(SIGTERM, handle_interrupt_signal);
#endif

    engine::configuration::AppConfig config = {};
    const engine::configuration::ConfigLoadReport report =
        engine::configuration::load_config(cli.config_path, config);

    if (cli.has_max_frames_override) {
        config.max_frames = cli.max_frames_override;
    }

    engine::core::EngineContext context;
    const engine::core::Error init_error = context.initialize(config);
    if (init_error) {
        std::fprintf(stderr, "Engine initialization failed: %s (%s)\n",
                     engine::core::to_string(init_error.code),
                     init_error.message);
        return 1;
    }

    if (report.status.code == engine::core::ErrorCode::FileNotFound) {
        ENGINE_LOG_INFO("config", "No config file at '%s'; using built-in defaults", cli.config_path);
    } else if (report.status) {
        ENGINE_LOG_WARN("config",
                        "Config '%s' loaded with warnings (loaded=%zu, invalid_lines=%zu, invalid_values=%zu, unknown=%zu)",
                        cli.config_path,
                        report.entries_loaded,
                        report.invalid_lines,
                        report.invalid_values,
                        report.unknown_keys);
    } else {
        ENGINE_LOG_INFO("config", "Loaded config '%s' (%zu entries)",
                        cli.config_path,
                        report.entries_loaded);
    }

    engine::runtime::ApplicationLoop loop;
    engine::runtime::LoopConfig loop_config = {};
    loop_config.target_fps = config.target_fps;
    loop_config.max_frame_dt_ms = config.max_frame_dt_ms;
    loop_config.max_frames = config.max_frames;
    loop_config.sleep_when_idle = true;

    engine::core::ApplicationHooks hooks = {};
    hooks.on_update = on_foundation_update;
    hooks.user_data = &loop;

    const engine::core::Error start_error = loop.start(context, loop_config, hooks);
    if (start_error) {
        ENGINE_LOG_FATAL("runtime", "Failed to start application loop: %s (%s)",
                         engine::core::to_string(start_error.code),
                         start_error.message);
        context.shutdown();
        return 1;
    }

    ENGINE_LOG_INFO("runtime", "Entering main loop (max_frames=%u)",
                    static_cast<unsigned int>(loop_config.max_frames));
    loop.run();

    const engine::memory::MemoryStats mem_stats = engine::memory::get_stats();
    const std::size_t process_bytes = engine::memory::get_process_memory_bytes();
    ENGINE_LOG_INFO("memory",
                    "Tracked bytes: %zu (peak: %zu, active allocs: %llu, budget ok: %s) | Process RSS: %zu bytes",
                    mem_stats.current_bytes,
                    mem_stats.peak_bytes,
                    static_cast<unsigned long long>(mem_stats.active_allocations),
                    engine::memory::is_within_budget() ? "yes" : "no",
                    process_bytes);

    context.shutdown();
    return 0;
}
