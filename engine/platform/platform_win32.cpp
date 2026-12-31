#if defined(_WIN32)

// Target Windows 7 SP1 (0x0601) strictly. Do not rely on Windows 8/10/11 APIs.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#ifndef WINVER
#define WINVER 0x0601
#endif
#ifndef PSAPI_VERSION
#define PSAPI_VERSION 1
#endif

#include <windows.h>
#include <psapi.h>

#include <cstdio>

#include "engine/platform/platform.hpp"

namespace engine::platform {
namespace {

bool g_initialized = false;
LARGE_INTEGER g_qpc_frequency = {};
bool g_qpc_available = false;
bool g_storage_ready = false;

std::string read_win32_env(const char* name) {
    char buf[MAX_PATH * 2];
    const DWORD n = GetEnvironmentVariableA(name, buf, static_cast<DWORD>(sizeof(buf)));
    if (n == 0 || n >= sizeof(buf)) {
        return {};
    }
    return std::string(buf, static_cast<std::size_t>(n));
}

} // namespace

bool initialize() noexcept {
    if (g_initialized) {
        return true;
    }

    if (QueryPerformanceFrequency(&g_qpc_frequency) != 0 && g_qpc_frequency.QuadPart > 0) {
        g_qpc_available = true;
    } else {
        g_qpc_frequency.QuadPart = 0;
        g_qpc_available = false;
    }

    g_initialized = true;
    return true;
}

void shutdown() noexcept {
    if (!g_initialized) {
        return;
    }

    g_qpc_frequency.QuadPart = 0;
    g_qpc_available = false;
    g_initialized = false;
}

bool is_initialized() noexcept {
    return g_initialized;
}

std::uint64_t get_monotonic_time_ns() noexcept {
    if (g_qpc_available) {
        LARGE_INTEGER counter = {};
        if (QueryPerformanceCounter(&counter) != 0 && counter.QuadPart >= 0) {
            const std::uint64_t ticks = static_cast<std::uint64_t>(counter.QuadPart);
            const std::uint64_t freq = static_cast<std::uint64_t>(g_qpc_frequency.QuadPart);
            const std::uint64_t seconds = ticks / freq;
            const std::uint64_t remainder = ticks % freq;
            return seconds * 1000000000ULL + (remainder * 1000000000ULL) / freq;
        }
    }

    // Fallback available on Windows Vista / Windows 7 SP1+.
    // Note: resolution is typically ~10-16 ms and avoids 49.7-day wraparound of GetTickCount().
    return static_cast<std::uint64_t>(GetTickCount64()) * 1000000ULL;
}

void sleep_milliseconds(std::uint32_t milliseconds) noexcept {
    // We intentionally avoid timeBeginPeriod(1) globally to prevent raising system-wide
    // timer interrupt overhead on low-spec single-core Windows 7 hardware.
    Sleep(static_cast<DWORD>(milliseconds));
}

void write_console(std::string_view text, bool is_error) noexcept {
    if (text.empty()) {
        return;
    }
    std::FILE* stream = is_error ? stderr : stdout;
    std::fwrite(text.data(), 1, text.size(), stream);
    std::fflush(stream);
}

std::size_t get_process_memory_bytes() noexcept {
    PROCESS_MEMORY_COUNTERS counters = {};
    counters.cb = sizeof(counters);
    if (GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)) != 0) {
        return static_cast<std::size_t>(counters.WorkingSetSize);
    }
    return 0;
}

const char* get_backend_name() noexcept {
    return "Win32 (Windows 7 SP1 compatible)";
}

bool ensure_directory_exists(const std::string& path) noexcept {
    if (path.empty()) {
        return false;
    }
    try {
        std::string current;
        current.reserve(path.size());
        for (std::size_t i = 0; i < path.size(); ++i) {
            const char ch = path[i];
            current.push_back(ch);
            if ((ch == '\\' || ch == '/') && current.size() > 3U) {
                if (CreateDirectoryA(current.c_str(), nullptr) == 0) {
                    const DWORD err = GetLastError();
                    if (err != ERROR_ALREADY_EXISTS) {
                        const DWORD attrs = GetFileAttributesA(current.c_str());
                        if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
                            return false;
                        }
                    }
                }
            }
        }
        if (CreateDirectoryA(current.c_str(), nullptr) == 0) {
            const DWORD err = GetLastError();
            if (err != ERROR_ALREADY_EXISTS) {
                const DWORD attrs = GetFileAttributesA(current.c_str());
                return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
            }
        }
        return true;
    } catch (...) {
        return false;
    }
}

std::string get_persistent_save_directory() noexcept {
    try {
        std::string base = read_win32_env("LOCALAPPDATA");
        if (base.empty()) {
            base = read_win32_env("APPDATA");
        }
        if (base.empty()) {
            return "saves";
        }
        if (base.back() != '\\' && base.back() != '/') {
            base.push_back('\\');
        }
        base += "IronFront\\saves";
        return base;
    } catch (...) {
        return "saves";
    }
}

std::string get_persistent_save_path(std::string_view filename) noexcept {
    try {
        std::string dir = get_persistent_save_directory();
        if (dir.empty()) {
            return std::string(filename);
        }
        if (dir.back() != '\\' && dir.back() != '/') {
            dir.push_back('\\');
        }
        dir.append(filename.data(), filename.size());
        return dir;
    } catch (...) {
        return std::string(filename);
    }
}

void init_persistent_storage_async() noexcept {
    g_storage_ready = ensure_directory_exists(get_persistent_save_directory());
}

void sync_persistent_storage_async() noexcept {
    // Win32 saves are flushed directly via _commit and MoveFileExA(..., MOVEFILE_WRITE_THROUGH).
}

bool is_persistent_storage_ready() noexcept {
    return g_storage_ready || ensure_directory_exists(get_persistent_save_directory());
}

bool is_persistent_sync_in_flight() noexcept {
    return false;
}

bool last_persistent_sync_ok() noexcept {
    return true;
}

const char* get_persistent_storage_backend_name() noexcept {
    return "Win32 local FS (%LOCALAPPDATA%)";
}

} // namespace engine::platform

#endif // defined(_WIN32)
