# CMake toolchain file for cross-compiling Windows x86 (32-bit, Windows 7 SP1)
# from Linux using MinGW-w64 (i686-w64-mingw32).
#
# Usage:
#   cmake -S . -B build-win32 \
#     -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-mingw-w64-i686.cmake \
#     -DCMAKE_BUILD_TYPE=Release
#   cmake --build build-win32
#
# Note on Windows 7 SP1 compatibility:
#   Prefer a MinGW-w64 toolchain built with the Win32 threading model and
#   MSVCRT runtime (not UCRT-only) if targeting unpatched Windows 7 SP1 machines.

set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR i686)

set(CMAKE_C_COMPILER i686-w64-mingw32-gcc)
set(CMAKE_CXX_COMPILER i686-w64-mingw32-g++)
set(CMAKE_RC_COMPILER i686-w64-mingw32-windres)

set(CMAKE_FIND_ROOT_PATH /usr/i686-w64-mingw32)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
