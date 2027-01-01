#!/usr/bin/env bash
# ranlib = zig ar s (crear el índice de símbolos del archive).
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
exec "$ZIG" ar s "$@"
