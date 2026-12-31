# MANUAL 00 — Índice Maestro y Arquitectura del Motor (*Iron Front 1908*)

> **Fuente de verdad técnica** del motor C++17 (*Iron Front*). Este documento consolida la topología de módulos, restricciones de compilación y plataformas, gestión de memoria, bucle de simulación discreta por eventos y el registro maestro libre de colisiones de todos los subsistemas y eventos.
>
> **Nota sobre documentos históricos en `docs/`:** Los archivos antiguos en `docs/` (como `sistema_militar.md`, `architecture.md`, etc.) reflejan etapas previas del proyecto (p. ej. 6 recursos / 11 unidades / tiempos sin reducir a la mitad). Ante cualquier discrepancia, **la serie `MANUAL_00`..`MANUAL_04` y el código C++ vigente prevalecen siempre**.

---

## 1. Mapa de la Serie de Manuales Únicos

| Manual | Archivo | Cobertura |
| :--- | :--- | :--- |
| **00** | `MANUAL_00_INDICE_Y_ARQUITECTURA_MOTOR.md` | Arquitectura general, targets de CMake, límites Win7/WASM, núcleo de tiempo y registro maestro de IDs/eventos. |
| **01** | `MANUAL_01_BALANCEO_MILITAR_ECONOMIA_PROVINCIAS.md` | 13 unidades, 7 terrenos, combate/forts/bombardeo/aire/mar, generales, 8 recursos, IC *Darkest Hour*, mercado mundial, 7 edificios, moral/revuelta y tabla de ajuste rápido. |
| **02** | `MANUAL_02_IA_DIPLOMACIA_E_INTELIGENCIA.md` | `AIManager` (7 personalidades, 6 cadencias), FSM fiscal, doctrina naval/anfibia/aérea/artillería, diplomacia, espionaje (9 misiones), victoria por coalición y política histórica 1908–1914. |
| **03** | `MANUAL_03_MAPAS_GEOGRAFIA_Y_NAVEGACION.md` | Mapa procedimental vs `IFGEO001/002`, `GeoScaleEngine` (Haversine), tallado de los Estrechos Turcos, `NavalGraph`, detección de islas, puente geoeconómico y formato de guardado `IFSAV001` v3. |
| **04** | `MANUAL_04_INTERFAZ_RENDER_Y_PROTOCOLOS.md` | `PixelRenderer`, LOD 0..4, etiquetas curvas HOI4, `army_ui` por dominio, anillo de alcance en cursor, periódico, tooltips, audio/toasts y protocolos estrictos de modificación. |

---

## 2. Topología de Módulos (`engine/`)

El código del motor reside bajo `engine/` organizado en **20 submódulos**, compilados en la librería estática `engine_core` y consumidos por el ejecutable de aplicación, el frontend WASM y las baterías de pruebas y benchmarks:

| Subdirectorio | Responsabilidad principal |
| :--- | :--- |
| `engine/core/` | Tipos base (`Types`), configuración (`AppConfig`), punto de entrada `Application`, utilidades de ciclo de vida. |
| `engine/platform/` | Abstracción de SO, temporización de alta resolución, utilidades de plataforma (Win32 / Emscripten / POSIX). |
| `engine/memory/` | `MemoryTracker` (rastreo de asignaciones y presupuesto duro por defecto `kDefaultMemoryBudgetBytes = 256 MiB`). |
| `engine/configuration/` | Carga/validación de parámetros de arranque (`target_fps`, `max_frame_dt_ms`, `memory_budget_mb`). |
| `engine/logging/` | `Logger` sin asignaciones dinámicas (búferes en stack; niveles `TRACE/DEBUG` eliminados en `NDEBUG` salvo `ENGINE_ENABLE_VERBOSE_LOGS=1`). |
| `engine/time/` | `Clock` determinista basado en nanosegundos enteros de 64 bits (`int64_t`) sin deriva flotante acumulada. |
| `engine/simulation/` | Cola de prioridad determinista `SimulationManager`, `SimulationEvent`, `RNG` determinista con semilla (`rng_seed = 1900`). |
| `engine/persistence/` | Serialización atómica binaria `IFSAV001` v3 (escritura `.tmp`, respaldo `.bak`, verificación CRC/tamaños, 12 chunks). |
| `engine/geo/` | Proyección geográfica, `GeoScaleEngine` (Haversine), cargador binario `IFGEO001`/`IFGEO002`, grafos de mar y tallado de estrechos. |
| `engine/province/` | Gestión provincial (`ProvinceManager`), 8 parcelas por provincia, 7 edificios, cola de construcción, moral y riesgo de revuelta. |
| `engine/economy/` | `EconomySystem`, 8 recursos, racionamiento/impuestos, capacidad industrial (IC) *Darkest Hour*, deuda y `CrisisStage` 0..7. |
| `engine/market/` | `WorldMarket`, bolsa de 8 recursos, órdenes con naciones fuera del mapa (hasta 64). |
| `engine/military/` | `MilitarySystem`, 13 unidades, 7 terrenos combinados, combate, fortificaciones, bombardeo, autonomía aérea, embarque/desembarque, contacto en ruta y generales. |
| `engine/diplomacy/` | `DiplomaticSystem`, 6 estados diplomáticos, permisos direccionales unilaterales y tratados bilaterales con términos comerciales. |
| `engine/intelligence/` | `IntelligenceSystem`, niebla de guerra, niveles de inteligencia (`Unknown..Exact`), 4 operaciones y 9 misiones de agentes persistentes. |
| `engine/ai/` | `AIManager`, evaluadores escalonados, FSM fiscal, logística naval/anfibia/aérea, táctico, planificación estratégica y `DoctrineManager`. |
| `engine/historical/` | `HistoricalPoliticsSystem`, 8 arquetipos políticos y eventos históricos 1908–1914 + ramas hipotéticas. |
| `engine/victory/` | `CoalitionVictorySystem`, `PowerIndexBreakdown` de 7 pilares y condición de victoria por conquista/coalición. |
| `engine/newspaper/` | `NewspaperSystem`, publicaciones diarias con 17 temáticas y 3 niveles de visibilidad. |
| `engine/ui/` & `engine/render/` | `PixelRenderer` (`640x360`), `Camera2D`, LOD 0..4, `army_ui` por dominio, `TooltipManager` (pila de 4 niveles), `FeedbackManager` (toasts + audio SDL2). |

---

## 3. Targets de Compilación (`CMakeLists.txt`)

| Target | Tipo | Propósito |
| :--- | :--- | :--- |
| `engine_core` | Librería `STATIC` | Todo el motor de simulación, economía, IA, geografía, persistencia y UI sin acoplamiento al host final. |
| `engine_app` | Ejecutable nativo | Aplicación de escritorio SDL2/nativa para pruebas locales y compilación Windows/Linux. |
| `iron_front` | Ejecutable WASM | Build web Emscripten (`public/iron_front.wasm` + `.js` + `.data`). |
| `engine_tests` | Suite de tests | +20 suites unitarias y de integración (militar, economía, IA, geografía, naval, guardado, etc.). |
| `world_eval` | Herramienta CLI | Evaluación de mapas, conectividad marítima/terrestre y métricas geográficas. |
| `sim_bench` | Benchmark | Benchmark de rendimiento y estabilidad de ticks de simulación sin render. |
| `telemetry_match` | Simulador headless | Simulación automática de partidas completas para auditar IA, frentes, economía y desembarcos. |
| `economy_bench` | Benchmark económico | Pruebas de estrés del modelo IC, mercado mundial y transiciones de `CrisisStage`. |

### Flags Críticos del Build WASM (`iron_front`)
- `--preload-file` empaqueta en el sistema virtual Emscripten:
  - `data/europa_1908.ifgeo`
  - `data/germany.ifgeo`
  - `data/doctrina_iron_front.json`
- Memoria WASM:
  - `-sINITIAL_MEMORY=33554432` (**32 MiB** iniciales)
  - `-sALLOW_MEMORY_GROWTH=1`
  - `-sMAXIMUM_MEMORY=268435456` (**256 MiB** máximo duro)
- Persistencia web: `-lidbfs.js` y `-sEXPORTED_RUNTIME_METHODS=FS,IDBFS`.
- Entorno web monohilo: `-sENVIRONMENT=web` (**sin pthreads / `SharedArrayBuffer`**).

---

## 4. Restricciones de Compilador, Hardware y Runtime (`cmake/compiler-options.cmake`)

1. **Estándar C++17 estricto:** `CMAKE_CXX_EXTENSIONS OFF`. No se permiten extensiones GNU/MSVC no estándar.
2. **Warnings estrictos tratados con severidad:**
   - GCC/Clang: `-Wall -Wextra -Wpedantic -Wshadow -Wconversion`
   - MSVC: `/W4 /permissive- /utf-8 /EHsc`
   - **Implicación directa:** Toda conversión implícita que pierda precisión (ej. `double` a `float`, `size_t` a `int`, `int` a `uint8_t`) debe llevar `static_cast<...>` explícito y verificarse sin sombreado de variables (`-Wshadow`).
3. **Objetivo Windows legado (Win7 SP1 32-bit IA-32):**
   - Macros forzadas: `_WIN32_WINNT=0x0601`, `WINVER=0x0601`, `PSAPI_VERSION=1`.
   - Set de instrucciones: **sin SSE / SSE2 / AVX** (`-march=i686 -mno-sse -mno-sse2 -mno-avx -mfpmath=387` en GCC/MinGW o `/arch:IA32` en MSVC).
   - Enlazado estático de runtime (`-static`).
   - **Implicación directa:** Prohibido usar intrínsecos SIMD (`xmmintrin.h`, `immintrin.h`) o APIs de Windows 8/10/11 sin fallback o fuera de `platform/`.
4. **Configuración de Runtime y Límites (`AppConfig`):**
   - `target_fps = 60` (rango válido `0..240`).
   - `max_frame_dt_ms = 100` (rango válido `1..1000` — evita saltos en espiral si el navegador congela la pestaña).
   - `memory_budget_mb = 256` (rango válido `1..2048`; coincide con `kDefaultMemoryBudgetBytes = 256 MiB` y el tope WASM).
   - `Logger`: `TRACE` y `DEBUG` se eliminan en tiempo de compilación cuando `NDEBUG` está activo, salvo que se defina `ENGINE_ENABLE_VERBOSE_LOGS=1`.

---

## 5. Reloj y Motor de Simulación Discreta (`Clock` & `SimulationManager`)

- **Tiempo base:** Entero en nanosegundos de 64 bits desde época (`default_epoch = 1908-01-01 00:00:00`).
- **Semilla determinista:** `rng_seed = 1900` por defecto. A igualdad de semilla e inputs del jugador, dos ejecuciones deben producir exactamente la misma secuencia de eventos y combates.
- **Escala temporal (`time_scale`):** Por defecto `3600.0` (1 segundo real = 1 hora de juego).
  - Preajustes del HUD: `{60, 600, 3600, 21600, 86400}` segundos/s -> **`1M/S`**, **`10M/S`**, **`1H/S`**, **`6H/S`**, **`1D/S`**.
- **Desempate determinista absoluto (`event_precedes`):**
  1. `trigger_time` ascendente (el más temprano primero)
  2. `priority` ascendente (**menor número = mayor prioridad**)
  3. `sequence` ascendente (orden FIFO de inserción)
  4. `id` ascendente

---

## 6. Registro Maestro de Subsistemas y Eventos (`EventType::CustomStart = 1000`)

Todos los eventos personalizados del juego parten de `CustomStart (1000)` más un desplazamiento único por subsistema. **Nunca reutilices un ID o desplazamiento ya asignado en esta tabla.**

| Subsystem ID | Constante C++ | Eventos (`EventType` o `CustomStart + N`) | Prioridad | Cadencia / Disparo |
| :--- | :--- | :--- | :--- | :--- |
| `0` | `kSystemSubsystemId` | `SystemHeartbeat (1)`<br>`HourlyMarker (2)`<br>`DailyMarker (3)`<br>`MonthlyMarker (4)`<br>`YearlyMarker (5)`<br>`DiagnosticProbe (6)` | —<br>`100`<br>`90`<br>—<br>—<br>— | Diagnóstico / Marcadores globales de 1h, 24h, 30d, 365d |
| `200` | `kEconomySubsystemId` | `+1` (`1001`) `EconomyCycle`<br>`+2` (`1002`) `EconomyHourly` | — | Ciclo económico diario (24h) y flujo por hora (1h) |
| `250` | `kProvinceSubsystemId` | `+20` (`1020`) `MoraleCycle`<br>`+21` (`1021`) `BuildComplete`<br>`+22` (`1022`) `MoraleHourly` | `18`<br>`14`<br>`17` | Moral diaria (24h), fin de obra programada y paso horario de moral |
| `300` | `kMilitarySubsystemId` | `+10` (`1010`) `ProdComplete`<br>`+11` (`1011`) `MoveArrive`<br>`+12` (`1012`) `CombatTick`<br>`+13` (`1013`) `UpkeepCycle`<br>`+14` (`1014`) `EmbarkComplete`<br>`+15` (`1015`) `DisembarkComplete`<br>`+16` (`1016`) `ForcedMarchTick`<br>`+17` (`1017`) `InfraComplete`<br>`+18` (`1018`) `AirOpsTick`<br>`+19` (`1019`) `DelayStart`<br>`+20` (`1020`)* `BombardTick`<br>`+80` (`1080`) `BorderCross`<br>`+81` (`1081`) `RoadContact`<br>`+82` (`1082`) `GeneralReady`<br>`+83` (`1083`) `GeneralRecover` | —<br>—<br>`30`<br>—<br>—<br>—<br>—<br>—<br>—<br>—<br>—<br>—<br>`22`<br>—<br>— | Producción, llegadas, ronda de combate (1h), mantenimiento, embarque/desembarque, marcha forzada, patrulla/repostaje aéreo, bombardeo, cruce de frontera, intercepción analítica en ruta y estados de general |
| `400` | `kAISubsystemId` | `+30` (`1030`) `TacticalEval`<br>`+31` (`1031`) `MilitaryEval`<br>`+32` (`1032`) `EconomicEval`<br>`+33` (`1033`) `DiplomaticEval`<br>`+34` (`1034`) `IntelEval`<br>`+35` (`1035`) `StrategicEval`<br>`+36` (`1036`) `EspionageComplete`<br>`+37` (`1037`) `AgentTick`<br>`+38` (`1038`) `SabotageTick` | `5`<br>`4`<br>`3`<br>`2`<br>`2`<br>`1`<br>—<br>—<br>— | `1h` Táctico<br>`4h` Militar<br>`24h` Económico<br>`6h` Diplomático<br>`24h` Inteligencia<br>`24h` Estratégico<br>Eventos de espionaje y sabotaje |
| `500` | `kMarketSubsystemId` | `+40` (`1040`) `MarketCycle` | — | Liquidación de mercado y precios diarios |
| `550` | `kHistoricalSubsystemId` | `+50` (`1050`) `HistoricalDaily`<br>`+51` (`1051`) `HistoricalEval` | `6`<br>— | Evaluación diaria de eventos históricos 1908–1914 |
| `700` | `kVictorySubsystemId` | `+60` (`1060`) `VictoryScoreTick`<br>`+61` (`1061`) `CoalitionSync` | `0`<br>`0` | Máxima prioridad (`0`) para puntajes de PowerIndex y sincronización de coalición |
| `800` | `kNewspaperSubsystemId` | `+70` (`1070`) `NewspaperDailyPublish` | — | Edición diaria del periódico mundial |

> **Nota crítica de diseño:** Observa que `+20` en `kProvinceSubsystemId` y `+20` en `kMilitarySubsystemId` comparten el valor numérico `1020`, pero el motor despacha por **par `(subsystem_id, event_type)`** o registro específico de handler; aun así, al añadir nuevos eventos para cualquier subsistema nuevo o existente, **asigna rangos numéricos libres** (p. ej. `+90..+99` o `+100` en adelante) para evitar toda ambigüedad en depuración y trazas de eventos. Consulta el protocolo completo en `MANUAL_04`.
