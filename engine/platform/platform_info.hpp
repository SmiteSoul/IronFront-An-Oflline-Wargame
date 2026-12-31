#ifndef ENGINE_PLATFORM_PLATFORM_INFO_HPP
#define ENGINE_PLATFORM_PLATFORM_INFO_HPP

#include <cstddef>
#include <cstdint>

namespace engine::platform {

/// Operating system / runtime target detected at compile time.
enum class OperatingSystem : std::uint8_t {
    Unknown = 0,
    Windows,
    WebAssembly,
    Linux
};

/// CPU or virtual instruction set architecture detected at compile time.
enum class Architecture : std::uint8_t {
    Unknown = 0,
    X86,     // 32-bit x86 (IA-32)
    X64,     // 64-bit x86_64 / AMD64
    Wasm32   // 32-bit WebAssembly
};

/// Build optimization configuration detected at compile time.
enum class BuildType : std::uint8_t {
    Debug = 0,
    Release
};

/// Static compile-time description of the active target platform.
struct PlatformInfo {
    OperatingSystem os;
    Architecture arch;
    BuildType build_type;
    std::size_t pointer_size_bytes;
    bool supports_blocking_sleep;
    bool has_monotonic_clock;
};

constexpr OperatingSystem detect_os() noexcept {
#if defined(__EMSCRIPTEN__)
    return OperatingSystem::WebAssembly;
#elif defined(_WIN32)
    return OperatingSystem::Windows;
#elif defined(__linux__)
    return OperatingSystem::Linux;
#else
    return OperatingSystem::Unknown;
#endif
}

constexpr Architecture detect_architecture() noexcept {
#if defined(__EMSCRIPTEN__) || defined(__wasm32__)
    return Architecture::Wasm32;
#elif defined(_M_X64) || defined(__x86_64__)
    return Architecture::X64;
#elif defined(_M_IX86) || defined(__i386__)
    return Architecture::X86;
#else
    return Architecture::Unknown;
#endif
}

constexpr BuildType detect_build_type() noexcept {
#if defined(NDEBUG)
    return BuildType::Release;
#else
    return BuildType::Debug;
#endif
}

constexpr PlatformInfo get_platform_info() noexcept {
    constexpr OperatingSystem os = detect_os();
    constexpr bool blocking_sleep = (os != OperatingSystem::WebAssembly);
    constexpr bool monotonic_clock =
        (os == OperatingSystem::Windows) ||
        (os == OperatingSystem::Linux) ||
        (os == OperatingSystem::WebAssembly);

    return PlatformInfo{
        os,
        detect_architecture(),
        detect_build_type(),
        sizeof(void*),
        blocking_sleep,
        monotonic_clock
    };
}

constexpr const char* to_string(OperatingSystem os) noexcept {
    switch (os) {
        case OperatingSystem::Windows: return "Windows";
        case OperatingSystem::WebAssembly: return "WebAssembly";
        case OperatingSystem::Linux: return "Linux";
        case OperatingSystem::Unknown:
        default: return "Unknown";
    }
}

constexpr const char* to_string(Architecture arch) noexcept {
    switch (arch) {
        case Architecture::X86: return "x86 (32-bit)";
        case Architecture::X64: return "x86_64 (64-bit)";
        case Architecture::Wasm32: return "wasm32";
        case Architecture::Unknown:
        default: return "Unknown";
    }
}

constexpr const char* to_string(BuildType build_type) noexcept {
    switch (build_type) {
        case BuildType::Debug: return "Debug";
        case BuildType::Release: return "Release";
        default: return "Unknown";
    }
}

} // namespace engine::platform

#endif // ENGINE_PLATFORM_PLATFORM_INFO_HPP
