#ifndef ENGINE_CORE_ERROR_HPP
#define ENGINE_CORE_ERROR_HPP

#include <cstdint>

namespace engine::core {

/// Standardized error codes returned across engine subsystems.
/// Keeps error handling explicit, deterministic, and free of heap allocations.
enum class ErrorCode : std::uint16_t {
    None = 0,
    AlreadyInitialized,
    NotInitialized,
    InvalidArgument,
    InvalidState,
    PlatformFailure,
    OutOfMemory,
    IoFailure,
    FileNotFound,
    ParseError,
    ConfigValidationError,
    BudgetExceeded,
    ApplicationInitFailed,
    UnknownError
};

/// Lightweight error value carrying a code and a static diagnostic message.
/// `message` must point to string literal or static storage when non-null.
struct Error {
    ErrorCode code = ErrorCode::None;
    const char* message = "";

    constexpr bool is_ok() const noexcept {
        return code == ErrorCode::None;
    }

    constexpr explicit operator bool() const noexcept {
        return !is_ok();
    }

    static constexpr Error ok() noexcept {
        return Error{ErrorCode::None, ""};
    }

    static constexpr Error make(ErrorCode error_code, const char* static_message = nullptr) noexcept;
};

/// Returns a default human-readable static string for the given error code.
const char* to_string(ErrorCode code) noexcept;

constexpr Error Error::make(ErrorCode error_code, const char* static_message) noexcept {
    if (static_message != nullptr) {
        return Error{error_code, static_message};
    }
    return Error{error_code, ""};
}

} // namespace engine::core

#endif // ENGINE_CORE_ERROR_HPP
