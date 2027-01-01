# IronFront — Binarios Windows 7 (32 y 64 bits)

Contenedor de los binarios compilados de **IronFront** para **Windows 7 SP1**,
generados cruzados con **zig 0.17** + **SDL2 2.30.7 estática**, siguiendo la
recita de `docs/building.md` §4.3.

## Contenido

| Archivo | Descripción |
|---|---|
| `iron_front_win64.exe` | Binario **64 bits** (PE32+, x86_64) |
| `iron_front_win32.exe` | Binario **32 bits** (PE32, i386) |
| `IronFront_Windows7_win32_win64.zip` | Zip con ambos exes + datos (el paquete completo) |
| `data/europa_1908.ifgeo` | Paquete geográfico Europa 1908 |
| `data/germany.ifgeo` | Paquete geográfico Alemania |
| `doctrina_iron_front.json` | Configuración de doctrina del juego |

## Cómo ejecutar

1. Descomprimir `IronFront_Windows7_win32_win64.zip` (o usar los exes sueltos).
2. Ejecutar **`iron_front_win32.exe`** en Windows de **32 bits** o
   **`iron_front_win64.exe`** en Windows de **64 bits**.
3. Los datos (`data/*.ifgeo`, `doctrina_iron_front.json`) deben quedar en el
   mismo directorio del exe o en su subcarpeta `data/`.

## Notas de compatibilidad (Windows 7)

- Ambos binarios están enlazados contra la **API de Windows 7 SP1**
  (`_WIN32_WINNT=0x0601`, `WINVER=0x0601`), sin instrucciones SSE2/AVX, con
  **subsystem GUI** y **runtime estático** (`-static -Wl,--subsystem,windows`).
- **Fixed `GetSystemTimePreciseAsFileTime`**: la libc++ que zig compila
  internamente referenciaba `GetSystemTimePreciseAsFileTime` (solo Windows 8+)
  porque zig predefine `_WIN32_WINNT=0x0A00` al compilarla, generando una
  importación estática que fallaba al iniciar en Windows 7. Se eliminó con el
  patch `scripts/patch_zig_libcxx_win7.sh`, que fuerza `GetSystemTimeAsFileTime`
  (disponible desde Windows 7). `strings` sobre los exes ya no muestra
  `GetSystemTimePreciseAsFileTime` y `scripts/check_pe.py` pasa.
- **Importante**: zig enlaza el **UCRT dinámico** (`api-ms-win-crt-*.dll`)
  incluso con `-static`. En un Windows 7 **sin** la actualización del
  Universal CRT (**KB2999226**) el exe puede no arrancar. Para máxima
  fiabilidad en equipos muy antiguos, aplicar KB2999226 o usar una ruta
  MinGW-w64 con runtime MSVCRT (ver `docs/building.md` §2).
- El motor no usa `timeBeginPeriod(1)`, por lo que el temporizador puede
  despertar cada ~15.6 ms en Windows 7 (equipos mononúcleo).

## Procedencia

- Compiladores: **zig 0.17.0 patcheado** (pip `ziglang==0.17.0` +
  `scripts/patch_zig_libcxx_win7.sh`) y SDL2 release-2.30.7 (git clone).
- Toolchains: `cmake/toolchain-zig-x86_64-windows.cmake` y
  `cmake/toolchain-zig-x86-windows.cmake`, con el wrapper
  `scripts/zig-cc-wrapper.py` y los wrappers `scripts/zig-ar.sh` /
  `scripts/zig-ranlib.sh`.
- Verificación: `scripts/check_pe.py <exe> --expect x86|x64`.
- Comandos de build (para reproducir):
  ```bash
  # zig 0.17.0 + patch (una vez)
  pip install --target build/zig-0.17.0 ziglang==0.17.0
  scripts/patch_zig_libcxx_win7.sh build/zig-0.17.0/ziglang

  # SDL2 (una vez, para cada target)
  cmake -S /tmp/SDL-src -B /tmp/sdl-build-x64 \
    -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-zig-x86_64-windows.cmake \
    -DCMAKE_BUILD_TYPE=Release -DSDL_SHARED=OFF -DSDL_STATIC=ON \
    -DSDL_INSTALL=ON
  cmake --build /tmp/sdl-build-x64 -j2
  cmake --install /tmp/sdl-build-x64 --prefix /tmp/sdl-install-x64

  # IronFront (64 bits) — usar un ZIG_GLOBAL_CACHE_DIR fresco
  export ZIG_GLOBAL_CACHE_DIR=/tmp/zigcache_build
  export ZIG_LOCAL_CACHE_DIR=/tmp/zigcache_build_local
  cmake -S . -B /tmp/if-build-x64 \
    -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-zig-x86_64-windows.cmake \
    -DCMAKE_BUILD_TYPE=Release -DENGINE_BUILD_TESTS=OFF \
    -DENGINE_BUILD_SDL_APP=ON \
    -DSDL2_DIR=/tmp/sdl-install-x64/lib/cmake/SDL2 \
    -DENGINE_STATIC_RUNTIME=ON
  cmake --build /tmp/if-build-x64 --target iron_front -j2

  # IronFront (32 bits): igual con toolchain-zig-x86-windows.cmake y SDL2_DIR x86

  # Verificacion
  python3 scripts/check_pe.py /tmp/if-build-x64/iron_front.exe --expect x64
  python3 scripts/check_pe.py /tmp/if-build-x86/iron_front.exe --expect x86
  ```
