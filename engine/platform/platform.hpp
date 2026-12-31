#ifndef ENGINE_PLATFORM_PLATFORM_HPP
#define ENGINE_PLATFORM_PLATFORM_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "engine/platform/platform_info.hpp"

namespace engine::platform {

/// Initializes OS-specific resources required by the engine (e.g., timer frequency).
/// Must be called once before using monotonic time or memory queries.
/// Returns true on success.
bool initialize() noexcept;

/// Releases any OS-specific resources acquired by initialize().
/// Safe to call multiple times or when not initialized.
void shutdown() noexcept;

/// Returns whether the platform layer is currently initialized.
bool is_initialized() noexcept;

/// Returns a monotonic timestamp in nanoseconds suitable for measuring elapsed intervals.
/// Returns 0 if the platform does not provide a usable clock.
std::uint64_t get_monotonic_time_ns() noexcept;

/// Suspends execution of the current (single) thread for at least `milliseconds`.
/// On WebAssembly (where blocking the main thread is forbidden), this is a no-op.
void sleep_milliseconds(std::uint32_t milliseconds) noexcept;

/// Writes UTF-8 text to standard output or standard error without heap allocation.
void write_console(std::string_view text, bool is_error = false) noexcept;

/// Queries the current resident/working-set memory usage of this process in bytes.
/// Returns 0 if the platform does not expose process memory statistics.
std::size_t get_process_memory_bytes() noexcept;

/// Returns a human-readable identifier for the active OS backend.
const char* get_backend_name() noexcept;

/// Ensures `path` and any missing parent directories exist on the local filesystem.
bool ensure_directory_exists(const std::string& path) noexcept;

/// Returns the platform-appropriate persistent directory for save files.
std::string get_persistent_save_directory() noexcept;

/// Returns the full persistent file path for `filename` inside the save directory.
std::string get_persistent_save_path(std::string_view filename) noexcept;

/// Initializes persistent storage (e.g. mounts IDBFS at `/saves` on Emscripten and loads from IndexedDB).
void init_persistent_storage_async() noexcept;

/// Flushes local saves to durable backing storage (async `FS.syncfs(false)` on Emscripten; no-op on native).
void sync_persistent_storage_async() noexcept;

/// Returns true once persistent storage is ready for reads/writes.
bool is_persistent_storage_ready() noexcept;

/// Returns true while an asynchronous storage sync (IDBFS) is in progress.
bool is_persistent_sync_in_flight() noexcept;

/// Returns whether the most recent persistent storage init/sync succeeded.
bool last_persistent_sync_ok() noexcept;

/// Returns a concise backend label for the active save storage engine.
const char* get_persistent_storage_backend_name() noexcept;

} // namespace engine::platform

#endif // ENGINE_PLATFORM_PLATFORM_HPP
