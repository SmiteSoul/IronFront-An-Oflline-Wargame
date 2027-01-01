#!/usr/bin/env bash
# Patchea la libc++ que zig 0.17 compila internamente para que NO referencia ni
# importa GetSystemTimePreciseAsFileTime (disponible solo en Windows 8+).
#
# Root cause: zig predefine _WIN32_WINNT=0x0A00 (Windows 10) cuando compila su
# libc++ bundled, por lo que lib/libcxx/src/chrono.cpp toma el branch que llama
# GetSystemTimePreciseAsFileTime(&ft) directamente -> importacion estatica ->
# el exe falla al iniciar en Windows 7 ("entry point GetSystemTimePreciseAsFileTime
# no se encontro en KERNEL32.dll"). Los -D_WIN32_WINNT del proyecto NO afectan
# a la compilacion interna de la libc++ de zig.
#
# Fix: forzar que __libcpp_system_clock_now use GetSystemTimeAsFileTime (disponible
# desde Windows 7) y omitir el runtime-dispatch por GetProcAddress, eliminando
# tanto la importacion como la cadena literal del simbolo.
#
# Uso: patch_zig_libcxx_win7.sh <zig_install_dir>
#   <zig_install_dir> es el directorio que contiene lib/libcxx/src/chrono.cpp
#   (por ejemplo build/zig-0.17.0/ziglang).
set -euo pipefail

ZIG_DIR="${1:-}"
if [ -z "$ZIG_DIR" ]; then
    echo "uso: $0 <zig_install_dir>" >&2
    exit 2
fi

CHRONO="$ZIG_DIR/lib/libcxx/src/chrono.cpp"
if [ ! -f "$CHRONO" ]; then
    echo "error: no encuentro $CHRONO" >&2
    echo "¿Estas apuntando al directorio correcto de la installacion de zig?" >&2
    exit 1
fi

# Backward-compatible: permitir que el patch se re-aplica sin fallar.
if grep -q "PATCHED(IronFront Win7)" "$CHRONO"; then
    echo "patch ya aplicado en $CHRONO (saltando)"
    exit 0
fi

cp "$CHRONO" "$CHRONO.orig.bak"

python3 - "$CHRONO" <<'PY'
import sys
p = sys.argv[1]
s = open(p, encoding="utf-8").read()

# 1) Desactivar la clase GetSystemTimeInit (runtime-dispatch con GetProcAddress).
old1 = "#  if _WIN32_WINNT < _WIN32_WINNT_WIN8"
new1 = "#  if 0 /* PATCHED(IronFront Win7): omitir runtime-dispatch de GetSystemTimePreciseAsFileTime */"
assert s.count(old1) == 1, f"estructura 1 no encontrada (count={s.count(old1)})"
s = s.replace(old1, new1)

# 2) Reemplazar el if/elif/else de la llamada por GetSystemTimeAsFileTime directo.
old2 = (
    "#  if (_WIN32_WINNT >= _WIN32_WINNT_WIN8 && WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)) ||                      \\\n"
    "      (_WIN32_WINNT >= _WIN32_WINNT_WIN10)\n"
    "  GetSystemTimePreciseAsFileTime(&ft);\n"
    "#  elif !WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)\n"
    "  GetSystemTimeAsFileTime(&ft);\n"
    "#  else\n"
    "  GetSystemTimeAsFileTimeFunc.fp(&ft);\n"
    "#  endif"
)
new2 = (
    "  /* PATCHED(IronFront Win7): siempre GetSystemTimeAsFileTime (disponible en Win7+),\n"
    "     evitando importar/referenciar GetSystemTimePreciseAsFileTime (Win8+). */\n"
    "  GetSystemTimeAsFileTime(&ft);"
)
assert s.count(old2) == 1, f"estructura 2 no encontrada (count={s.count(old2)})"
s = s.replace(old2, new2)

open(p, "w", encoding="utf-8").write(s)
print("patch aplicado a", p)
PY

echo "OK: zig patcheado para Windows 7 (GetSystemTimePreciseAsFileTime eliminado)"
