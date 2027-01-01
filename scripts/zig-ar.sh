#!/usr/bin/env bash
# Wrapper para zig ar (el archiver LLVM de zig es target-independent: el
# formato ar es el mismo para cualquier target; los objetos ya fueron
# generados con el target correcto por zig cc). CMake no soporta listas
# en CMAKE_AR, por eso este script existe como executable plano.
set -e
# Preferir el zig 0.17.0 patcheado del repo (build/zig-0.17.0); override con ZIG_BIN.
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ZIG="$SCRIPT_DIR/../build/zig-0.17.0/ziglang/zig"
if [ -z "${ZIG_BIN:-}" ]; then
    if [ -f "$REPO_ZIG" ]; then
        ZIG="$REPO_ZIG"
    else
        ZIG="$HOME/.local/lib/python3.11/site-packages/ziglang/zig"
    fi
else
    ZIG="$ZIG_BIN"
fi
exec "$ZIG" ar "$@"
