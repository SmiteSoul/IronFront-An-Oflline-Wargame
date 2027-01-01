# IronFront — Benchmark del motor (simulación, IA, renderizado)

Herramienta para identificar **cuellos de botella y limitaciones de rendimiento**
en equipos low-spec (Windows 7 x86) y WebAssembly (Chromebook). Mide el avance de
días, la IA y el renderizado de sprites para localizar dónde se pierde tiempo.

## Contenido

| Archivo | Descripción |
|---|---|
| `engine_bench_win64.exe` | Benchmark **64 bits** (PE32+, x86_64) |
| `engine_bench_win32.exe` | Benchmark **32 bits** (PE32, i386) — para la PC low-spec Win7 |
| `data/europa_1908.ifgeo` | Paquete geográfico (necesario para inicializar el mundo) |

Ambos exes están enlazados contra la API de **Windows 7 SP1** (`_WIN32_WINNT=0x0601`,
subsystem GUI, runtime estático) y **no importan `GetSystemTimePreciseAsFileTime`**
(ver `docs/win7-zig-libcxx-fix.md`). Verificados con `scripts/check_pe.py`.

## Cómo ejecutar

Ejecutar **desde esta carpeta** (`dist/bench/`), porque el benchmark lee
`data/europa_1908.ifgeo` relativo al directorio actual:

```bat
:: 32 bits (PC low-spec Windows 7)
engine_bench_win32.exe 180

:: 64 bits
engine_bench_win64.exe 180
```

Argumentos:

- `[dias]` — número de días a avanzar (por defecto `180`, cubre el rango crítico 152–160).
- `--no-render` — omitir la sección de renderizado (útil si no hay display/GPU).

Para ejecutar sin pantalla (headless), usar el driver dummy de SDL:

```bat
set SDL_VIDEODRIVER=dummy
engine_bench_win32.exe 180
```

## Secciones y interpretación

### A) Simulación + IA: avance día a día
Mide el costo de `step_one_day()` (simulación + IA + todos los subsistemas) día a
día, con **conteo de ejércitos y unidades**. Es la métrica que coincide con el
"42 s/día en la PC" vs "5 s/día en el Chromebook".

- **`PROMEDIO_MS_POR_DIA`**: costo medio de avanzar un día. Comparar entre máquinas.
- **Rangos por 30 días**: `ms/dia(prom)` y `ms/dia(max)` por rango, con el conteo
  de ejércitos/unidades al final. El costo **crece con las tropas**.
- **Rango 151–160**: el enlentecimento por **acumulación de tropas**. Si el
  `ms/dia` se dispara ahí y sube con `unidades=`, confirma que el tick de
  simulación escala con la densidad de unidades (el cuello de botella).
- **`EVENTOS_PROCESADOS_TOTAL`**: eventos procesados; el costo del tick depende
  de este volumen.

> Nota: el benchmark mide el avance de simulación **headless** (sin renderizado ni
> bucle real). La cifra de la PC (42 s) incluye el bucle del juego completo; la
> simulación aislada suele ser una fracción. Compárala entre máquinas y follow
> su evolución con los días, no con la cifra absoluta de la PC.

### B) IA aislada
Mide el costo de las evaluaciones forzadas (estratégica, económica, militar,
táctica, diplomática, inteligencia) **por nación**.

- Si las evals son baratas (sub-ms/nación) pero el día es lento, **la IA de
  evaluación no es el cuello de botella**: el tiempo va en el tick de simulación
  (batallas, movs, mantenimiento, etc.) que escala con unidades.
- Si una evaluación específica se dispara, apunta a ese subsistema.

### C) Renderizado: throughput de sprites
Mide el renderizado de N sprites por frame (1000 / 2000 / 5000 / 10000) vía
`PixelRenderer` + `Camera2D` con culling, en **ms/frame y FPS**.

- **`TARGET_1000_SPRITES`**: objetivo mínimo — 1000 sprites a **60 FPS**
  (≤ 16.67 ms/frame). Si falla, el renderizado es el cuello de botella a alto
  zoom (más sprites visibles = más unidades dibujadas).
- A mayor zoom, más sprites visibles; el culling reduce los dibujos, pero con
  miles de unidades el costo del tick + render se acumula (lo que pasa en los
  días 152–160).
- Indicado el renderer usado (`software=1` significa renderer software: más
  lento, típico en Chromebook WASM o PC sin GPU).

## Resumen
La salida termina con un resumen. Para localizar cuellos de botella:

1. ¿`PROMEDIO_MS_POR_DIA` alto y crece en 151–160 con `unidades=` subiendo? →
   **simulación** escala con tropas (tick de eventos/batallas).
2. ¿las evals de IA baratas? → la IA **no** es el problema; mirar el tick.
3. ¿`TARGET_1000_SPRITES` FAIL? → **renderizado** a alto zoom.

## Reconstruir desde fuente
Ver `docs/building.md` §4.3 (toolchain zig). El benchmark es el target
`engine_bench`:

```bash
# zig 0.17.0 + patch (obligatorio)
pip install --target build/zig-0.17.0 ziglang==0.17.0
scripts/patch_zig_libcxx_win7.sh build/zig-0.17.0/ziglang

# SDL2 cruzado (una vez, por target)
cmake -S /tmp/SDL-src -B /tmp/sdl-build-x64 \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-zig-x86_64-windows.cmake \
  -DCMAKE_BUILD_TYPE=Release -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_INSTALL=ON
cmake --build /tmp/sdl-build-x64 -j2 && cmake --install /tmp/sdl-build-x64 --prefix /tmp/sdl-install-x64

# engine_bench (x86_64)
export ZIG_GLOBAL_CACHE_DIR=/tmp/zigcache_bench ZIG_LOCAL_CACHE_DIR=/tmp/zigcache_bench_local
cmake -S . -B /tmp/bench-build-x64 \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-zig-x86_64-windows.cmake \
  -DCMAKE_BUILD_TYPE=Release -DENGINE_BUILD_TESTS=ON -DENGINE_BUILD_SDL_APP=OFF \
  -DSDL2_DIR=/tmp/sdl-install-x64/lib/cmake/SDL2
cmake --build /tmp/bench-build-x64 --target engine_bench -j2

# x86: igual con toolchain-zig-x86-windows.cmake y SDL2_DIR x86
```

La parte headless (simulación + IA) se compila siempre; la sección de render solo
se activa si se encuentra SDL2 (`ENGINE_BENCH_HAS_SDL2`).
