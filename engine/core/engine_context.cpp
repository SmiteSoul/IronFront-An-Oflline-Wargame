#include "engine/core/engine_context.hpp"

#include <cstddef>

#include "engine/logging/logger.hpp"
#include "engine/memory/memory_tracker.hpp"
#include "engine/platform/platform.hpp"
#include "engine/platform/platform_info.hpp"

namespace engine::core {

EngineContext::~EngineContext() noexcept {
    shutdown();
}

Error EngineContext::initialize(const configuration::AppConfig& config) noexcept {
    if (is_initialized()) {
        last_error_ = Error::make(ErrorCode::AlreadyInitialized, "EngineContext is already initialized");
        return last_error_;
    }

    config_ = config;
    last_error_ = Error::ok();

    if (!platform::initialize()) {
        state_ = AppState::Failed;
        last_error_ = Error::make(ErrorCode::PlatformFailure, "Platform initialization failed");
        return last_error_;
    }
    platform_initialized_ = true;

    const std::size_t budget_bytes =
        static_cast<std::size_t>(config_.memory_budget_mb) * 1024ULL * 1024ULL;
    memory::initialize(budget_bytes);
    memory_initialized_ = true;

    logging::LoggerConfig logger_config = {};
    logger_config.min_level = config_.log_level;
    logger_config.console_enabled = config_.console_logging;
    logger_config.file_path = config_.log_file.empty() ? nullptr : config_.log_file.c_str();
    logger_config.truncate_file = true;

    const Error log_error = logging::initialize(logger_config);
    logging_initialized_ = true;
    if (log_error) {
        ENGINE_LOG_WARN("core", "Log file could not be opened (%s); continuing with console only",
                        config_.log_file.c_str());
    }

    clock_.reset();
    state_ = AppState::Initialized;

    const platform::PlatformInfo info = platform::get_platform_info();
    ENGINE_LOG_INFO(
        "core",
        "Motor inicializado | SO: %s | Arq: %s | Compilación: %s | Backend: %s",
        platform::to_string(info.os),
        platform::to_string(info.arch),
        platform::to_string(info.build_type),
        platform::get_backend_name());
    ENGINE_LOG_INFO(
        "core",
        "FPS objetivo: %u | dt máx: %u ms | Presupuesto RAM: %u MiB",
        static_cast<unsigned int>(config_.target_fps),
        static_cast<unsigned int>(config_.max_frame_dt_ms),
        static_cast<unsigned int>(config_.memory_budget_mb));

    return Error::ok();
}

void EngineContext::shutdown() noexcept {
    if (!platform_initialized_ && !memory_initialized_ && !logging_initialized_) {
        if (state_ != AppState::Failed) {
            state_ = AppState::Stopped;
        }
        return;
    }

    if (logging_initialized_) {
        ENGINE_LOG_INFO("core", "Shutting down engine (frames: %llu, elapsed: %.3f s)",
                        static_cast<unsigned long long>(clock_.frame_count()),
                        clock_.elapsed_seconds());
        logging::flush();
        logging::shutdown();
        logging_initialized_ = false;
    }

    if (memory_initialized_) {
        memory::shutdown();
        memory_initialized_ = false;
    }

    if (platform_initialized_) {
        platform::shutdown();
        platform_initialized_ = false;
    }

    state_ = AppState::Stopped;
}

} // namespace engine::core
