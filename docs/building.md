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

## 4. Entornos restringidos (sandbox Arena): recuperación de toolchain

> Contexto: en estos sandboxes de agente el filesystem **no persiste fuera del repo**
> entre sesiones, y la red está allowlisteada. Todo lo aprendido a golpes compilando
> aquí dentro está documentado abajo, para que el siguiente agente no repita la cacería.

### 4.1 Reglas del entorno

- **Persistencia**: solo se conserva el workspace (el repo). `/tmp`, `/opt` y `~/.local`
  se borran en cada refresh entre sesiones. Aunque estén dentro del repo, quedan
  **excluidos** de los snapshots: `build/`, `dist/`, `node_modules/`, `.cache/`, `.venv/`, etc.
  Conclusión: los toolchains no se "guardan", se **reinstalan** desde recetas commiteadas
  (`scripts/setup-toolchain.sh`, `scripts/build-wasm-realm.mjs`). No commitear toolchains:
  el snapshot tiene topes (~128 MB / 10 000 ficheros por turno).
- **Red permitida**: `github.com`, `codeload.github.com`, `api.github.com`,
  `registry.npmjs.org`, `pypi.org`, `files.pythonhosted.org`.
- **Red bloqueada**: los assets de releases de GitHub redirigen a un CDN bloqueado
  (`curl` exit 35) y `storage.googleapis.com` no responde (000). Por eso **no se puede**
  instalar emsdk ni mingw-w64 de la manera normal (ambos descargan de ahí).
- **Lo que sí funciona**: `git clone` desde github.com, archivos `codeload`
  (`curl -L https://github.com/<repo>/archive/refs/tags/<tag>.zip`), `npm install`,
  `pip install` (PyPI).

### 4.2 Tests nativos (Linux)

```bash
pip install --user --break-system-packages cmake   # 4.5.2; queda en ~/.local/bin (añadir a PATH)
cmake -S . -B build/native -DENGINE_BUILD_SDL_APP=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build/native --target engine_tests -j3   # ~100 s; -j3 por la RAM (4 GB)
./build/native/engine_tests                            # ~80 s; no acepta filtro por test
```

**Baseline conocida (no perseguir)**: 43/52 tests, 120915 checks, **50 fallos** en 9 tests —
`graphics.camera_spritesheet_and_packing` (1), `military.movement_supremacy_anti_p2w` (4),
`military.orders_and_capabilities_prompt15` (1), `ai.twelve_strategic_scenarios` (1),
`province.chronology_morale_capitals_iso_save` (6), `province.operational_building_management` (21),
`politics.historical_events_1908_1914_prompt14` (3), `newspaper.daily_alerts_and_archive_prompt18` (1),
`runtime.lod_levels_clustering_and_culling` (12). Si un cambio de mecánica voltea un test,
documentar el porqué en el commit (como se hizo con `victory.coalitions_and_victory_prompt17`).

### 4.3 Windows con zig (cuando no hay mingw)

> **Documento de referencia completo** (root cause, dead ends, fix, verificación,
> UCRT): [`docs/win7-zig-libcxx-fix.md`](win7-zig-libcxx-fix.md). Si un exe Win7
> falla con `GetSystemTimePreciseAsFileTime`, leer ese doc primero.

```bash
# zig 0.17.0 (la 0.17.1 tambien importa GetSystemTimePreciseAsFileTime; la fix
# esta en patchear la libc++ bundled, ver abajo). Se instala en un dir del repo
# para poder patchearlo en orden.
pip install --target build/zig-0.17.0 ziglang==0.17.0
# Patch ESTRICTAMENTE OBLIGADO: la libc++ que zig compila internamente referencia
# GetSystemTimePreciseAsFileTime (solo Windows 8+) porque zig predefine
# _WIN32_WINNT=0x0A00 al compilarla. Eso crea una importacion estatica y el exe
# falla al iniciar en Windows 7 ("entry point GetSystemTimePreciseAsFileTime no
# se encontro en KERNEL32.dll"). Los -D_WIN32_WINNT del proyecto NO afectan la
# compilacion interna de la libc++ de zig. El patch forza GetSystemTimeAsFileTime
# (Win7+) en lib/libcxx/src/chrono.cpp.
scripts/patch_zig_libcxx_win7.sh build/zig-0.17.0/ziglang
# binario: build/zig-0.17.0/ziglang/zig (el wrapper lo detecta por defecto)
git clone --depth 1 --branch release-2.30.7 https://github.com/libsdl-org/SDL SDL-src
```

- SDL2 2.30.7 **estática** desde el clon git, para `x86_64-windows-gnu` y `x86-windows-gnu`.
  ⚠️ zig 0.17 ya **no acepta `i686`** como arquitectura: usar `x86`.
- Hace falta un **wrapper** de compilador (script Python) porque zig rechaza cosas que
  CMake/SDL2 inyectan:
  - tokens `$<1:...>` (genex) dentro de ficheros `@rsp` → eliminarlos;
  - `-Wl,--undefined=*` / `--undefined=*` (lo pone la interfaz de SDL2main) →
    eliminarlos en argv **y** dentro de los `@rsp`;
  - `-mtune=generic` (lo pone el CMake del proyecto en 32-bit) → mapear a `-mtune=i686`.
  - El wrapper usa por defecto `build/zig-0.17.0/ziglang/zig` (el zig patcheado); se
    puede override con el env `ZIG_BIN`.
- Toolchain files de CMake apuntando a los wrappers (`cc/c++/ar/ranlib`), con
  `CMAKE_SYSTEM_PROCESSOR` `x86_64` / `i686`. Proyecto:
  `-DSDL2_DIR=<sdl>/lib/cmake/SDL2 -DENGINE_BUILD_TESTS=OFF`.
- **Subsystem GUI + runtime estatico**: los targets `iron_front` / `engine_app` en
  Windows enlazan con `-static -Wl,--subsystem,windows` (GUI, no consola).
- **Caché de zig**: si se cambio `lib/libcxx/src/chrono.cpp`, usar un
  `ZIG_GLOBAL_CACHE_DIR` fresco (o borrar `~/.cache/zig`) para que zig recompile la
  libc++ patchada; con el caché viejo reutiliza el objeto sin patchear.
- Salida en `dist/windows7/` (gitignored): `iron_front_win64.exe` (PE32+) e
  `iron_front_win32.exe` (PE32) + `data/*.ifgeo` + `doctrina_iron_front.json`.
- **Verificacion estatica** (gate obligatorio antes de entregar):
  ```bash
  python3 scripts/check_pe.py dist/windows7/iron_front_win32.exe --expect x86
  python3 scripts/check_pe.py dist/windows7/iron_front_win64.exe --expect x64
  ```
  `check_pe.py` falla (RC=1) si machine ≠ 0x14C/0x8664, subsystem ≠ GUI (2), OS
  version > 6.1, o se importa alguna funcion Win8+ (`GetSystemTimePreciseAsFileTime`,
  `WaitOnAddress`, `WakeByAddress*`, `SetProcessDpiAwarenessContext`,
  `GetCurrentPackageId`). Advierte (no falla) si hay UCRT. Tambien se puede verificar
  que no quede referencia al simbolo: `strings dist/windows7/iron_front_win32.exe |
  grep GetSystemTimePreciseAsFileTime` debe dar 0.
- ⚠️ **UCRT**: zig (0.13 y 0.17; targets gnu y msvc) enlaza siempre el UCRT **dinámico**
  (`api-ms-win-crt-*.dll`) aunque se pida `-static` o `/MT` (este último ni se acepta).
  En un Windows 7 pelado sin la actualización del Universal CRT (KB2999226) el exe puede
  no arrancar. Si eso importa, la ruta limpia es mingw-w64 con msvcrt (§2), instalada
  fuera del sandbox.

### 4.4 WASM vía realm slicc-kernel (cuando no hay emsdk)

La única vía disponible en estos sandboxes: los paquetes npm `@ai-ecoverse/*` traen
emscripten 6.0.9-git (homescoop) cuyos launchers están pensados para correr **dentro**
de slicc-kernel, un kernel de procesos wasm. Se bootea en Node y se le copian dentro
el toolchain y las fuentes del proyecto.

```bash
bash scripts/setup-toolchain.sh    # npm + clon/build de slicc-kernel + zip SDL de codeload
node --max-old-space-size=3072 scripts/build-wasm-realm.mjs
```

- Setup instala en `/tmp/wasmtool`: `@ai-ecoverse/wasm-emscripten`, `wasm-clang`,
  `wasm-bash`, `wasm-coreutils`, `slicc-jsh` (sus dependencias fijadas traen
  `wasm-binaryen`, `emscripten-cache` y `wasix-python`). Clona
  `github.com/ai-ecoverse/slicc-kernel` en `/tmp/slicc-kernel` y lo construye
  (`npm i esbuild@0.28.2 --ignore-scripts` + `node build.mjs` → `dist/`).
  Descarga SDL 2.32.10 de codeload a `/tmp/SDL-release-2.32.10`.
- **Opciones obligatorias** al crear el kernel: `blocking: 'sync'` + `emscripten: 'kernel'`.
  Con `'async'` exige JSPI (`WebAssembly.Suspending`), que Node 22 no expone ni con
  `--experimental-wasm-jspi` (status 126). Sin `emscripten: 'kernel'`, el host rechaza
  los programas Emscripten. Aunque el kernel declara `engines.node >= 26`, el modo
  `sync` funciona en Node 22 (probado con 22.22.3).
- Copia al realm vía `kernel.writeFile`: excluir los `node_modules` **anidados**
  (wasm-emscripten anida copias de `wasix-sysroot` y `wasm-clang`, ~247 MB redundantes);
  el `wasix-sysroot` top-level tampoco hace falta.
- **Permisos**: todo ejecutable sin extensión necesita modo `0o755` (los de `bin/`, los
  launchers de raíz de paquete como `emcc` y scripts de herramientas como
  `tools/file_packager`, que los puertos invocan por path). La detección debe cubrir
  paquetes con scope (`@ai-ecoverse/...`).
- **Puerto SDL2 sembrado a mano**: el realm no puede descargar
  (`Tunnel connection failed: 501`). Sembrar en
  `<EM_CACHE>/ports/sdl2/SDL-release-2.32.10/` el árbol del zip **y** el marker
  `ports/sdl2/.emscripten_url` con la URL exacta
  `https://github.com/libsdl-org/SDL/archive/release-2.32.10.zip`.
  La versión debe coincidir con `tools/ports/sdl2.py` (`VERSION = '2.32.10'`).
- El comando de em++ va vía **response file** (`@build.rsp`: flags + fuentes + settings);
  los `--preload-file` quedan en argv.
- ⚠️ Bug propio clásico: `...[...].join(' ')` esparce un string carácter a carácter;
  el resultado son tokens de 1 carácter y em++ falla con `error: e: No such file...`.
  Construir arrays y unirlos al final.
- Tiempos: el puerto SDL2 (119 inputs) tarda ~430–710 s y el build completo ~15–20 min;
  RSS ~2.5 GB (sandbox de 4 GB). emcc es silencioso hasta terminar: CPU 130–175% = progreso.
- Salida: `public/iron_front.{js,wasm,data}` (el `.data` solo cambia si cambian los
  preload; el `.js` depende de la versión de emscripten).
- Overrides por entorno: `WASMTOOL`, `SLICC_KERNEL`, `SDL_PORT_DIR`, `IRONFRONT_REPO`.

### 4.5 Tabla síntoma → causa → arreglo

| Síntoma | Causa | Arreglo |
|---|---|---|
| `curl` exit 35 / 000 al descargar zig/emsdk | CDN de GitHub y googleapis bloqueados | git clone, npm, PyPI o zip de codeload |
| `cmake: command not found` | refresh borró el pip `--user` | `pip install --user --break-system-packages cmake` |
| status 126: "needs WebAssembly JSPI" | `blocking: 'async'` en Node 22 | `blocking: 'sync'` + `emscripten: 'kernel'` |
| status 126: "runs Emscripten programs only on kernel personality" | falta `emscripten: 'kernel'` | añadir la opción |
| `Tunnel connection failed: 501` (puerto sdl2) | el realm no tiene salida útil | sembrar puerto SDL2 + marker `.emscripten_url` |
| `PermissionError: .../emcc` o `tools/file_packager` | ejecutable sin `+x` al copiar al realm | 0o755 a todo archivo sin extensión |
| `em++: error: e: No such file or directory` | spread de string en el array del rsp | arrays + `join(' ')` al final |
| `libiron.a: No such file or directory` | lista de fuentes vacía (mismo spread) | idem |
| zig: `unknown architecture: 'i686'` | zig 0.17 renombró la arch | target `x86-windows-gnu` |
| zig: `unknown target CPU 'generic'` | `-mtune=generic` del CMake | wrapper: `-mtune=i686` |
| zig: `unsupported linker arg: --undefined` | interfaz de SDL2main | quitar el flag en argv y en `@rsp` |
| zig: error con `$<1:` en un `@rsp` | genex de CMake en `linkLibs.rsp` | quitar `$<1:...>` en el wrapper |
| exe Win7: "entry point GetSystemTimePreciseAsFileTime ... KERNEL32.dll" | libc++ bundled de zig referencia la función Win8+ (zig predefine `_WIN32_WINNT=0x0A00` al compilarla); los `-D_WIN32_WINNT` del proyecto no afectan esa compilación | patchear la libc++ de zig con `scripts/patch_zig_libcxx_win7.sh` (ver [`docs/win7-zig-libcxx-fix.md`](win7-zig-libcxx-fix.md)); verificar con `scripts/check_pe.py` |
| Un test voltea tras cambiar un radio/constante | fixtures con distancias/tiempos atados al valor anterior | ajustar el fixture; si la batalla puede resolverse antes de la aserción, sondear el invariante durante el avance en vez de un instante final |

### 4.6 Checklist tras un refresh del sandbox

1. `pip install --user --break-system-packages cmake` (y añadir `~/.local/bin` al PATH).
2. Tests nativos: reconfigurar `build/native` y compilar `engine_tests`.
3. WASM: `bash scripts/setup-toolchain.sh`, luego `node --max-old-space-size=3072 scripts/build-wasm-realm.mjs`.
4. Windows (si aplica): `pip install --target build/zig-0.17.0 ziglang==0.17.0`,
   `scripts/patch_zig_libcxx_win7.sh build/zig-0.17.0/ziglang` (**obligatorio**,
   ver §4.3 y `docs/win7-zig-libcxx-fix.md`), clonar SDL2, preparar
   wrappers/toolchains.
5. No commitear toolchains ni artefactos voluminosos en `dist/`; solo lo ya trackeado
   (`public/iron_front.*`) y los scripts de setup.

### 4.7 Gotcha de edición de código

`engine/military/military_system.cpp` tiene ~11 000 líneas: un `edit_file` con
`old_text` corto o ambiguo puede aplicar en el sitio equivocado (ya corrompió
`import_binary` una vez). Usar siempre contexto largo y único y revisar `git diff`
inmediatamente después de editar ese archivo.

### 4.8 Benchmark del motor (`engine_bench`)

Target `engine_bench` (fuente `tests/engine_bench.cpp`): mide **simulación + IA +
renderizado** para localizar cuellos de botella en low-spec (Win7 x86) y WASM
(Chromebook). Detalle completo y interpretación en `dist/bench/README.md`.

- **Sección A — Simulación + IA**: avanza día a día (`step_one_day`) con conteo de
  ejércitos/unidades; agrupa por rangos de 30 días y destaca el **151–160**
  (acumulación de tropas). `PROMEDIO_MS_POR_DIA` es la métrica de comparación
  (la PC low-spec ronda los 42 s/día, el Chromebook ~5 s/día, pero eso incluye el
  bucle completo; la simulación headless es una fracción — compárala entre
  máquinas y follow su evolución con los días).
- **Sección B — IA aislada**: evals forzadas por nación. Si son baratas y el día
  es lento, el cuello de botella es el **tick de simulación** (que escala con
  unidades), no la IA de evaluación.
- **Sección C — Renderizado**: throughput de sprites (1000/2000/5000/10000) en
  ms/frame y FPS, con `TARGET_1000_SPRITES` (1000 sprites a 60 FPS = ≤16.67 ms,
  objetivo mínimo). Solo se compila si se encuentra SDL2
  (`ENGINE_BENCH_HAS_SDL2`); la parte headless (A+B) siempre se compila.

Uso (desde `dist/bench/`, lee `data/europa_1908.ifgeo`):

```bash
engine_bench_win32.exe 180        # 32 bits (PC low-spec Win7)
engine_bench_win64.exe 180        # 64 bits
engine_bench_win32.exe 180 --no-render   # sin render (headless)
```

Build (ver §4.3 para el toolchain zig; SDL2 cruzado como para `iron_front`):

```bash
cmake -S . -B /tmp/bench-build-x64 \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-zig-x86_64-windows.cmake \
  -DCMAKE_BUILD_TYPE=Release -DENGINE_BUILD_TESTS=ON -DENGINE_BUILD_SDL_APP=OFF \
  -DSDL2_DIR=/tmp/sdl-install-x64/lib/cmake/SDL2
cmake --build /tmp/bench-build-x64 --target engine_bench -j2
```

Los binarios listos para usar están en `dist/bench/` (trackeados, al igual que
`dist/windows7/`). Verificarlos con `scripts/check_pe.py`.
