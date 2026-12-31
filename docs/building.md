# Instrucciones de Compilación

## 1. Windows x86 de 32 bits con MSVC (Visual Studio)

Use una versión de Visual Studio y Windows SDK compatible con Windows 7 SP1. En el flujo de compilación de 32 bits:

```powershell
cmake -S . -B build-win32-msvc -A Win32 -DENGINE_STATIC_RUNTIME=ON
cmake --build build-win32-msvc --config Release
ctest --test-dir build-win32-msvc -C Release --output-on-failure
```

Flags aplicados automáticamente en `cmake/compiler-options.cmake`:
- `/arch:IA32` para evitar emitir instrucciones SSE/SSE2/AVX.
- `_WIN32_WINNT=0x0601` y `WINVER=0x0601` (Windows 7 SP1).
- `PSAPI_VERSION=1` y enlace con `psapi.lib`.
- Runtime estático (`/MT` en Release, `/MTd` en Debug) cuando `ENGINE_STATIC_RUNTIME=ON`.

Salida esperada:
- `build-win32-msvc/Release/engine_app.exe`
- `build-win32-msvc/Release/engine_tests.exe`

## 2. Compilación cruzada a Windows x86 de 32 bits con MinGW-w64

Requiere `cmake` y el toolchain `i686-w64-mingw32` (preferiblemente con modelo de hilos `win32` y runtime MSVCRT para máxima compatibilidad con Windows 7 SP1 sin actualizaciones UCRT):

```bash
cmake -S . -B build-win32-mingw \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-mingw-w64-i686.cmake \
  -DCMAKE_BUILD_TYPE=Release \
  -DENGINE_STATIC_RUNTIME=ON
cmake --build build-win32-mingw
```

Flags aplicados automáticamente:
- `-march=i686 -mtune=generic -mno-sse -mno-sse2 -mno-avx -mfpmath=387`
- `-static-libgcc -static-libstdc++ -static`

## 3. Objetivo WebAssembly con Emscripten + SDL2 (`iron_front.wasm`)

Requiere Emscripten SDK (`emsdk`) activado:

```bash
emcmake cmake -S . -B build-wasm \
  -DCMAKE_BUILD_TYPE=Release \
  -DENGINE_BUILD_TESTS=OFF \
  -DENGINE_BUILD_SDL_APP=ON
cmake --build build-wasm
```

Salida esperada:
- `build-wasm/iron_front.js`
- `build-wasm/iron_front.wasm`

En entornos sin `cmake` pero con `emsdk` disponible, puede usarse directamente:

```bash
bash scripts/build-wasm.sh
```

Este script genera `public/iron_front.js` y `public/iron_front.wasm` para la vista previa HTML5 (`index.html`). En navegador, el punto de entrada `engine/runtime/iron_front_main.cpp` invoca `ApplicationLoop::run_frame()` mediante `emscripten_set_main_loop_arg()`, ya que el bloqueo con `sleep` está prohibido en el hilo principal del navegador.

## 4. Linux / POSIX (solo desarrollo y verificación)

```bash
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux
ctest --test-dir build-linux --output-on-failure
```

Ejecución directa de prueba del ejecutable mínimo:

```bash
./build-linux/engine_app --max-frames 5
```

Si `cmake` no está disponible en el entorno Linux, puede compilarse directamente con `g++ -std=c++17` (ver nota en el reporte de verificación).
