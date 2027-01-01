# Fix: exe Windows 7 falla con `GetSystemTimePreciseAsFileTime` (zig + libc++)

Documento de referencia para **no repetir** el proceso de diagnóstico y solución
del fallo de arranque de los binarios Windows 7 (x86/x64) generados con zig.
Si un día los exes de `dist/windows7/` vuelven a fallar con este símbolo, empezar
por aquí.

## 1. Síntoma

Al ejecutar `iron_front_win32.exe` (o `iron_front_win64.exe`) en Windows 7 SP1:

```
The procedure entry point GetSystemTimePreciseAsFileTime could not be located
in the dynamic link library KERNEL32.dll.
```

Es un error de **importación estática**: el exe pide al cargador de Windows una
función que **no existe** en el `KERNEL32.dll` de Windows 7.

## 2. Root cause (la clave)

`GetSystemTimePreciseAsFileTime` es una función de **Windows 8+**. El símbolo no
lo introduce el **código del proyecto**: lo introduce la **libc++ que zig compila
internamente** (la libc++ *bundled* de zig, en `lib/libcxx/src/chrono.cpp`).

Zig predefine `_WIN32_WINNT=0x0A00` (Windows 10) **al compilarla**. En
`lib/libcxx/src/chrono.cpp`, `__libcpp_system_clock_now()` tiene tres branches:

```cpp
#  if (_WIN32_WINNT >= _WIN32_WINNT_WIN8 && WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)) || \
      (_WIN32_WINNT >= _WIN32_WINNT_WIN10)
  GetSystemTimePreciseAsFileTime(&ft);          // <- branch que toma zig (0x0A00)
#  elif !WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)
  GetSystemTimeAsFileTime(&ft);
#  else
  GetSystemTimeAsFileTimeFunc.fp(&ft);          // <- runtime-dispatch (Win7-safe)
#  endif
```

Con `_WIN32_WINNT=0x0A00` se toma el **primero**, que llama `GetSystemTimePreciseAsFileTime(&ft)` **directamente** → importación estática → fallo en Win7.

### Por qué no basta con definir `_WIN32_WINNT` en el proyecto

- El proyecto define `_WIN32_WINNT=0x0601` / `WINVER=0x0601` (ver
  `CMakeLists.txt`, bloque `if(WIN32 AND NOT EMSCRIPTEN)`), pero **eso solo
  afecta al código del proyecto**, no a la **compilación interna de la libc++ de
  zig**. Zig compila su libc++ con su propio predefine `0x0A00`.
- `zig c++ -D_WIN32_WINNT=0x0601` produce solo un warning `_WIN32_WINNT macro
  redefined` y **no cambia** la compilación de la libc++ bundled.
- `-stdlib=libc++` es **ignorado** por el driver `zig c++` (dice "argument
  unused"); zig ya usa su libc++ bundled. No hay opción para cambiar eso.

### Confirmación mínima (reproductiva)

Un programa con solo `#include <string>` y `std::string` ya importaba el símbolo;
un `int main(){return 0;}` sin C++ standard no. Eso demuestra que el importador
es la libc++, no el proyecto. `strings <exe> | grep GetSystemTimePreciseAsFileTime`
mostraba el símbolo en el exe.

## 3. Dead ends (lo que **NO** funciona — no volver a intentar)

Todos estos fueron verificados como ineficaces o que fracasan al link:

| Técnica | Resultado |
|---|---|
| `-D_WIN32_WINNT=0x0601` / `WINVER` en el proyecto | No afecta la libc++ interna de zig; sigue importando |
| `-stdlib=libc++` | Ignorado por `zig c++`; no cambia la stdlib |
| Stub local `VOID WINAPI GetSystemTimePreciseAsFileTime(FILETIME*)` | **Duplicate symbol** `_GetSystemTimePreciseAsFileTime@4` vs `kernel32.lib(KERNEL32.dll)`: las cabeceras de zig declaran la función `dllimport` (`WINBASEAPI`=`DECLSPEC_IMPORT`=`__declspec(dllimport)`), así que lld-link resuelve desde el import lib y rechaza la definición local |
| `__declspec(dllexport)` en el stub | Igual, duplicate symbol |
| `-Wl,--allow-multiple-definition` | Rechazado por el wrapper de zig: "unsupported linker arg" |
| `-Wl,--exclude-symbols=_GetSystemTimePreciseAsFileTime@4` | Igual, "unsupported linker arg" |
| `-Wl,-z,muldefs` | Igual, "unsupported linker arg" |
| `-Wl,--defsym,GetSystemTimePreciseAsFileTime=...` | Igual, "unsupported linker arg" |
| `#define WINBASEAPI` vacío antes de `<windows.h>` | Sigue en duplicate symbol (el `dllimport` de la cabecera sigue) |
| Stub compilado sin `<windows.h>` / sin declaración `dllimport` | Sigue en duplicate symbol (la entrada de import de `kernel32.lib` sigue ganando) |

**Conclusión:** no hay override a nivel de proyecto/macro/stub que funcione. La
única vía limpia es **patchear la fuente de la libc++ bundled de zig** (o invocar
`lld-link` directamente, más frágil). Ver sección 4.

## 4. Fix: patchear la libc++ bundled de zig

### Idea
Forzar que `__libcpp_system_clock_now()` use **`GetSystemTimeAsFileTime`** (disponible
desde Windows 7), eliminando **tanto la importación como la cadena literal** del
símbolo. Se patchea `lib/libcxx/src/chrono.cpp` de la instalación de zig.

### Qué patchea (`scripts/patch_zig_libcxx_win7.sh`)
1. **Desactivar la clase `GetSystemTimeInit`** (runtime-dispatch con
   `GetProcAddress`): cambia `#  if _WIN32_WINNT < _WIN32_WINNT_WIN8` → `#  if 0`.
   Esto elimina la cadena literal `GetSystemTimePreciseAsFileTime` que usaba
   `GetProcAddress`.
2. **Reemplazar el if/elif/else de la llamada** por un `GetSystemTimeAsFileTime(&ft);`
   directo (con comentario `PATCHED(IronFront Win7)`).

Resultado: `strings <exe> | grep GetSystemTimePreciseAsFileTime` → **0**, y la
tabla de importaciones ya no lo contiene (solo queda `GetSystemTimeAsFileTime`,
Win7-safe).

### Por qué zig 0.17.0 (y no 0.17.1)
La **0.17.1 también importa el símbolo** en el test mínimo. La diferencia no es la
versión, sino **que el otro build de referencia (2Frame-War) usa zig 0.17.0** y lo
patchea. Se adopta **zig 0.17.0** para coincidir con esa referencia; el patch es lo
que realmente arregla el problema, en cualquiera de las dos. Se instala en un dir
del repo para poder patchearlo:

```bash
pip install --target build/zig-0.17.0 ziglang==0.17.0
scripts/patch_zig_libcxx_win7.sh build/zig-0.17.0/ziglang
```

`build/` está en `.gitignore`, así que el zig instalado **no se commitea**; el
script de patch es el artefacto reproable que sí se commitea.

### El wrapper detecta el zig patcheado
`scripts/zig-cc-wrapper.py` usa por defecto `build/zig-0.17.0/ziglang/zig` si
existe (con override por env `ZIG_BIN`). Los toolchains
`cmake/toolchain-zig-x86-windows.cmake` / `x86_64` llaman a ese wrapper.

## 5. Build completo (reproducción)

Ver `docs/building.md` §4.3 para el detalle. Resumen:

```bash
# 1) zig 0.17.0 + patch (una vez)
pip install --target build/zig-0.17.0 ziglang==0.17.0
scripts/patch_zig_libcxx_win7.sh build/zig-0.17.0/ziglang

# 2) SDL2 2.30.7 estática (una vez, por target)
git clone --depth 1 --branch release-2.30.7 https://github.com/libsdl-org/SDL SDL-src
cmake -S /tmp/SDL-src -B /tmp/sdl-build-x86 \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-zig-x86-windows.cmake \
  -DCMAKE_BUILD_TYPE=Release -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_INSTALL=ON
cmake --build /tmp/sdl-build-x86 -j2
cmake --install /tmp/sdl-build-x86 --prefix /tmp/sdl-install-x86

# 3) IronFront (x86). IMPORTANTE: usar un ZIG_GLOBAL_CACHE_DIR FRESCO
export ZIG_GLOBAL_CACHE_DIR=/tmp/zigcache_build
export ZIG_LOCAL_CACHE_DIR=/tmp/zigcache_build_local
cmake -S . -B /tmp/if-build-x86 \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-zig-x86-windows.cmake \
  -DCMAKE_BUILD_TYPE=Release -DENGINE_BUILD_TESTS=OFF -DENGINE_BUILD_SDL_APP=ON \
  -DSDL2_DIR=/tmp/sdl-install-x86/lib/cmake/SDL2 -DENGINE_STATIC_RUNTIME=ON
cmake --build /tmp/if-build-x86 --target iron_front -j2

# 4) x64: igual con toolchain-zig-x86_64-windows.cmake y SDL2_DIR x64
```

### ⚠️ Caché de zig (punto crítico)
Si se modificó `lib/libcxx/src/chrono.cpp`, **hay que usar un
`ZIG_GLOBAL_CACHE_DIR` fresco** (o borrar `~/.cache/zig`). El caché de zig es
contenido-alineado: si reutilizas el caché viejo, zig reutiliza el `chrono.obj`
**sin patchear** y el exe vuelve a importar el símbolo. El patch cambia el hash
del source, pero un caché limpio elimina cualquier duda.

### Link flags
Los targets `iron_front` / `engine_app` en Windows enlazan con:
```
-static -Wl,--subsystem,windows
```
(`-static` = runtime estático; `--subsystem,windows` = subsystem GUI, no consola).
Esto se añadió en `CMakeLists.txt` (bloque `if(WIN32 AND NOT EMSCRIPTEN)`).

## 6. Verificación (gate obligatorio)

### `scripts/check_pe.py`
Verificación estática del PE. Falla (RC=1) si:
- machine ≠ `0x14C` (x86) / `0x8664` (x64);
- subsystem ≠ `2` (GUI);
- versión de OS del PE > 6.1 (Windows 8+);
- importa alguna función Win8+ prohibida: `GetSystemTimePreciseAsFileTime`,
  `WaitOnAddress`, `WakeByAddressAll/Single`, `SetProcessDpiAwarenessContext`,
  `GetCurrentPackageId`.

**Advierte (no falla)** si importa `api-ms-win-crt-*` (UCRT, ver §7).

```bash
python3 scripts/check_pe.py dist/windows7/iron_front_win32.exe --expect x86
python3 scripts/check_pe.py dist/windows7/iron_front_win64.exe --expect x64
```

Resultado esperado:
```
machine=0x014c subsystem=2 os_ver=6.0 is64=False   (x86)
machine=0x8664 subsystem=2 os_ver=6.0 is64=True    (x64)
RESULT: OK
```

### `strings` (verificación adicional)
```bash
strings dist/windows7/iron_front_win32.exe | grep GetSystemTimePreciseAsFileTime   # debe dar 0
```

## 7. UCRT: caveat conocido (no es este bug)

zig (0.13 y 0.17; targets gnu y msvc) enlaza **siempre el UCRT dinámico**
(`api-ms-win-crt-*.dll`) aunque se pida `-static`. En un Windows 7 **sin** la
actualización del Universal CRT (**KB2999226**) el exe puede no arrancar con un
error **diferente** (queja del `api-ms-win-crt-*.dll`).

- **No es el mismo error** que el de `GetSystemTimePreciseAsFileTime`. Este doc
  trata solo el error de `GetSystemTimePreciseAsFileTime`.
- `check_pe.py` lo trata como **warning** (no falla), igual que el build de
  referencia (2Frame-War).
- La ruta limpia para equipos muy antiguos es mingw-w64 con runtime MSVCRT
  (`docs/building.md` §2), instalada fuera del sandbox.

## 8. Changelog del código relacionado

- `engine/ai/ai_manager.cpp`, `engine/economy/world_market.cpp`,
  `engine/geo/geo_binary.cpp`, `engine/simulation/simulation_manager.cpp`:
  `std::chrono::steady_clock::now()` → `engine::platform::get_monotonic_time_ns()`
  (QueryPerformanceCounter + GetTickCount64, Win7-safe). Reducción de la
  dependencia del clock de libc++, aunque **la fix real del importador es el
  patch de la libc++ de zig** (§4).
- `engine/runtime/win7_compat.cpp`: **eliminado**. Era un stub local que solo
  causaba `duplicate symbol`; superado por el patch real.
- `scripts/zig-cc-wrapper.py`: usa por defecto el zig patcheado en
  `build/zig-0.17.0`.
- `CMakeLists.txt`: link flags `-static -Wl,--subsystem,windows` para los targets
  Windows.

## 9. Si vuelve a pasar (checklist rápido)

1. ¿Se reconstruyó con **zig patcheado**? `scripts/patch_zig_libcxx_win7.sh` debe
   haberse aplicado a `build/zig-0.17.0/ziglang`. Verificar que
   `lib/libcxx/src/chrono.cpp` contenga `PATCHED(IronFront Win7)`.
2. ¿Se usó un **`ZIG_GLOBAL_CACHE_DIR` fresco**? Si no, el `chrono.obj` sin
   patchear puede estar en caché.
3. `strings <exe> | grep GetSystemTimePreciseAsFileTime` → ¿0?
4. `python3 scripts/check_pe.py <exe> --expect x86|x64` → ¿OK?
5. ¿El wrapper apunta al zig patcheado? `scripts/zig-cc-wrapper.py` (o env
   `ZIG_BIN`).
