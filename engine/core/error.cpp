#include "engine/core/error.hpp"

namespace engine::core {

const char* to_string(ErrorCode code) noexcept {
    switch (code) {
        case ErrorCode::None: return "None";
        case ErrorCode::AlreadyInitialized: return "AlreadyInitialized";
        case ErrorCode::NotInitialized: return "NotInitialized";
        case ErrorCode::InvalidArgument: return "InvalidArgument";
        case ErrorCode::InvalidState: return "InvalidState";
        case ErrorCode::PlatformFailure: return "PlatformFailure";
        case ErrorCode::OutOfMemory: return "OutOfMemory";
        case ErrorCode::IoFailure: return "IoFailure";
        case ErrorCode::FileNotFound: return "FileNotFound";
        case ErrorCode::ParseError: return "ParseError";
        case ErrorCode::ConfigValidationError: return "ConfigValidationError";
        case ErrorCode::BudgetExceeded: return "BudgetExceeded";
        case ErrorCode::ApplicationInitFailed: return "ApplicationInitFailed";
        case ErrorCode::UnknownError:
        default: return "UnknownError";
    }
}

} // namespace engine::core
