#!/usr/bin/env bash
# Wrapper para zig ar (el archiver LLVM de zig es target-independent: el
# formato ar es el mismo para cualquier target; los objetos ya fueron
# generados con el target correcto por zig cc). CMake no soporta listas
# en CMAKE_AR, por eso este script existe como executable plano.
set -e
ZIG="${ZIG_BIN:-$HOME/.local/lib/python3.11/site-packages/ziglang/zig}"
exec "$ZIG" ar "$@"
