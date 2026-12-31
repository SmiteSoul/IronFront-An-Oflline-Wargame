# Placeholder CMake toolchain reference for future WebAssembly builds via Emscripten.
#
# Emscripten provides its own official Emscripten.cmake toolchain file. Use:
#   emcmake cmake -S . -B build-wasm \
#     -DCMAKE_BUILD_TYPE=Release \
#     -DENGINE_BUILD_TESTS=OFF
#   cmake --build build-wasm
#
# Alternatively, if EMSDK is set in the environment, this file delegates directly
# to Emscripten's official toolchain file.

if(DEFINED ENV{EMSDK})
    set(_engine_emsdk_toolchain "$ENV{EMSDK}/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake")
    if(EXISTS "${_engine_emsdk_toolchain}")
        include("${_engine_emsdk_toolchain}")
    else()
        message(FATAL_ERROR "EMSDK is set, but Emscripten.cmake was not found at: ${_engine_emsdk_toolchain}")
    endif()
else()
    message(FATAL_ERROR "EMSDK environment variable is not set. Invoke CMake via 'emcmake cmake' or set EMSDK.")
endif()
