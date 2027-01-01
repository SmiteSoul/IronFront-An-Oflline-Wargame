#!/usr/bin/env bash
# ranlib = zig ar s (crear el índice de símbolos del archive).
set -e
ZIG="${ZIG_BIN:-$HOME/.local/lib/python3.11/site-packages/ziglang/zig}"
exec "$ZIG" ar s "$@"
