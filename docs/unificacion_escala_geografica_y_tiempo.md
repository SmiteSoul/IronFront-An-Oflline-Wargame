# Informe de Unificación de Escala Geográfica y Simulación Temporal — IRON FRONT

Este documento resume la unificación del motor métrico geográfico (`GeoScaleEngine`) y de las frecuencias temporales de **IRON FRONT**, tomando como referencia la implementación estándar **1× de Supremacy 1914** sin inventar valores no verificados.

---

## 1. Simulación temporal unificada

| Sistema | Frecuencia implementada | Comportamiento verificado | Estado |
|---|---|---|---|
| Producción de recursos | **Por hora (`3600 s`)** | Acumulación progresiva mediante acumuladores enteros de resto (`prod_rem % 24`), garantizando suma exacta al ciclo diario (`24 h`) sin deriva ni duplicación. | Implementado (`EconomySystem`) |
| Consumo de recursos | **Por hora (`3600 s`)** | Descuento progresivo por hora (`cons_rem % 24`) previo a la consolidación fiscal diaria. | Implementado (`EconomySystem`) |
| Movimiento terrestre | **Continuo** | Interpolación suave sobre sub-nodos fronterizos (`army_world_position`) según distancia real en `km` y velocidad real en `km/h`. | Implementado (`MilitarySystem` + `GeoScaleEngine`) |
| Movimiento naval | **Continuo** | Avance continuo sobre aristas estrictamente marítimas (`NavalGraph`) según distancia real en `km` y velocidad naval en `km/h`. | Implementado (`MilitarySystem` + `GeoScaleEngine`) |
| Combate y bombardeo | **Por rondas horarias (`3600 s`)** | Resolución por ticks discretos de 1 hora mundial; los submarinos revelan temporalmente su firma durante el combate activo. | Implementado (`MilitarySystem`) |
| Reclutamiento y construcción | **Continuo** | Progreso temporal continuo mediante eventos discretos hasta completarse. | Conservado (`MilitarySystem` / `ProvinceManager`) |
| Moral provincial | **Diario (`86400 s`)** | Recálculo diario con límite oficial `-35` por distancia efectiva a la capital (ferrocarril `÷ 2.5`, puerto `× 0.65`). | Implementado (`ProvinceManager` + `GeoScaleEngine`) |
| Estabilidad / revuelta | **Diario (`86400 s`)** | Evaluada bajo el umbral oficial `< 33.33 %` de moral según `(33.33 - moral) × 3 - defensa_guarnición`. | Implementado (`ProvinceManager` + `GeoScaleEngine`) |
| Economía nacional | **Por hora + diario (`3600 s / 86400 s`)** | Flujos horarios de recursos + balance fiscal, intereses de deuda, CI y déficit al cierre del día (`priority = 10` < `15`). | Implementado (`EconomySystem`, guardado binario `ECO1 v4`) |
| Comercio recurrente | **Diario (`86400 s`)** | Liquidación bilateral diaria en `WorldMarket`. | Conservado (`WorldMarket`) |
| Eventos históricos y alertas | **Por condición / fecha** | Activación discreta al cumplirse fecha o requisitos diplomáticos/militares. | Conservado (`HistoricalPoliticsSystem`, `NewspaperSystem`) |

> **Nota sobre compatibilidad de guardado:** `EconomySystem` actualiza el esquema binario a `ECO1 v4` para preservar los restos horarios acumulados en mitad del día y mantiene migración retrocompatible con capturas `v2` y `v3`.

---

## 2. Arquitectura geográfica única (`GeoScaleEngine`)

Se establece una **fuente única de verdad** en `engine/geo/geo_scale.{hpp,cpp}` con separación estricta de tres capas de coordenadas:

1. **Coordenadas geográficas reales (`WGS84` y metros/kilómetros):**
   - Distancia exacta sobre esfera terrestre (`R = 6371.0088 km`) mediante fórmula **Haversine** (`haversine_distance_km`, `haversine_distance_m`).
   - Proyección local métrica reversible (`lonlat_to_meters`, `meters_to_lonlat`) respecto al centro del mapa activo.
2. **Coordenadas de referencia del mapa:**
   - En mapas reales (`RealMapContext`), `distance_km_map(mx0, my0, mx1, my1)` desproyecta ambos puntos a `(lon, lat)` mediante `GeoProjection::map_to_lonlat` y calcula su distancia geodésica real en km.
   - Los tiempos de viaje, alcances de artillería, radios de visión, autonomía aérea y distancia a la capital dependen **únicamente** de kilómetros reales y `km/h`, siendo invariantes frente a resolución visual (`640×304` vs `1920×912`) y nivel de zoom de cámara.
3. **Coordenadas de pantalla / zoom:**
   - Reservadas exclusivamente a la cámara y renderizado SDL2 (`Camera2D`), sin intervenir en ningún cálculo de simulación.

En el arranque de partida y al cargar partidas guardadas (`engine/runtime/iron_front_main.cpp`), el mismo `GeoScaleEngine` se enlaza explícitamente tanto a `MilitarySystem` como a `ProvinceManager`.

---

## 3. Auditoría de valores de referencia (Supremacy 1914 1×)

Clasificación transparente de los parámetros utilizados en `GeoScaleEngine` (`ReferenceSource`):

### 3.1 Confirmados (Manual oficial y Wiki de Supremacy 1914)

| Parámetro | Valor canónico | Fuente |
|---|---|---|
| Velocidad Infantería / Caballería / Artillería / Blindado / Tanque | `36 / 48 / 25 / 72 / 30 km/h` | Confirmado (wiki S1914) |
| Velocidad Cañón ferroviario / Globo de observación | `15 / 21 km/h` | Confirmado (wiki S1914) |
| Velocidad Transporte / Submarino / Crucero / Acorazado | `21 / 30 / 40 / 30 km/h` | Confirmado (wiki S1914) |
| Velocidad Caza / Bombardero (vuelo) | `216 / 144 km/h` | Confirmado (wiki S1914) |
| Modificadores de velocidad terrestre (territorio propio / enemigo / ferrocarril) | `100 % / 35 % / 250 %` | Confirmado (wiki S1914) |
| Alcance Artillería (`10p Europe` vs `31p Great War`) | `50 km` / `100 km` | Confirmado (wiki S1914) |
| Alcance Acorazado (`10p Europe` vs `31p Great War`) | `75 km` / `200 km` | Confirmado (wiki S1914) |
| Alcance Crucero (`10p`) y Cañón ferroviario (`10p/31p`) | `40 km` / `150 km` | Confirmado (wiki S1914) |
| Alcance visual Globo de observación / Unidades navales (`10p`) | `300 km` / `90 km` | Confirmado (wiki S1914) |
| Tope de penalización moral por distancia a capital | `-35` (umbral libre `~0.4 d`, `-1` cada `+0.1 d`) | Confirmado (oficial / wiki S1914) |
| Umbral y fórmula de revuelta provincial | `< 33.33 %` moral, `(33.33 - moral) × 3 - guarnición` | Confirmado (wiki S1914) |
| Sigilo de submarinos | Ocultos ante tropas ordinarias salvo combate o detección naval/aérea cercana | Confirmado (oficial / wiki S1914) |

### 3.2 Estimaciones comunitarias documentadas (no publicadas como cifra oficial única)

| Parámetro | Valor utilizado | Motivo / Origen |
|---|---|---|
| Visión terrestre general / Blindado / Aviación | `150 km` / `190 km` / `180 km` | Estimación comunitaria a escala estándar de mapas `10p/31p`. |
| Anillo interior de identificación (doble círculo S1914) | `0.5 × radio_visión` (`75 km` / `95 km` / `45 km` naval) | Proporción documentada por la comunidad; Bytro no publica fórmula exacta en metros. |
| Radio operativo desde aeródromo (Caza / Bombardero) | `250 km` / `350 km` | Estimación comunitaria equivalente para plantilla Europa `10p`. |

> Cuando se usan mapas procedurales sintéticos sin proyección lon/lat real (`has_projection_ == false`), `MilitarySystem` y `ProvinceManager` conservan de forma explícita el modo de respaldo por píxeles de referencia para preservar la compatibilidad con escenarios procedurales heredados.

---

## 4. Subsistemas actualizados y pruebas automatizadas

### Archivos creados y modificados
- `engine/geo/geo_scale.hpp`, `engine/geo/geo_scale.cpp`
- `engine/economy/economy_types.hpp`, `engine/economy/economy_system.hpp`, `engine/economy/economy_system.cpp`
- `engine/military/military_system.hpp`, `engine/military/military_system.cpp`
- `engine/province/province_manager.hpp`, `engine/province/province_manager.cpp`
- `engine/runtime/iron_front_main.cpp`
- `tests/test_unified_scale_time.cpp`, `tests/test_main.cpp`, `CMakeLists.txt`, `scripts/build-wasm.sh`, `index.html`

### Resultados de pruebas (`engine_tests`)
- **Nuevas suites de unificación (`4/4` en verde, `228` verificaciones):**
  - `unified_scale_time.haversine_and_zoom_invariance` (**29 checks PASS**): distancias reales Berlín–París (`~878 km`), Londres–París (`~344 km`), Roma–Viena (`~765 km`), Madrid–París (`~1053 km`), ida y vuelta `lon/lat ↔ metros`, e invarianza de distancia, velocidad, alcances, visión y tiempos entre `640×304` y `1920×912`.
  - `unified_scale_time.movement_ranges_visibility_stealth` (**50 checks PASS**): velocidades canónicas terrestres (`36/48/25/72 km/h`, enemigo `35 %`, ferrocarril `250 %`), movimiento continuo e interpolación en carretera y grafo marítimo, perfiles `10p/31p`, doble círculo de visión/identificación y sigilo submarino.
  - `unified_scale_time.province_capital_morale_and_revolt` (**17 checks PASS**): tope `-35` por lejanía a capital y regla de revuelta `< 33.33 %` con supresión por guarnición.
  - `unified_scale_time.hourly_economy_and_cross_subsystems` (**132 checks PASS**): flujo horario progresivo cada `3600 s`, conservación exacta de inventario tras `24 h` vs salto directo de `1 día`, persistencia binaria `ECO1 v4` a mitad de día y cadencia conjunta de `EconomySystem` (`1h / 24h`), `ProvinceManager` (`24h`) y `WorldMarket` (`24h`).
- **Suites existentes:** **38 / 46** suites totales aprobadas (`0` regresiones introducidas en `economy.*`, `market.*`, `geo.*`, `persistence.*`, `newspaper.*`, `victory.*`, `military.naval_navigation_strict_maritime`, `military.movement_supremacy_anti_p2w`, `military.orders_and_capabilities_prompt15` y `ai.prompt3_europa1908_30day_benchmark`). Las 6 suites previas con fallos heredados no relacionados permanecen sin cambios (`military.units_movement_combat_and_determinism`, `military.amphibious_transport_and_landing`, `ai.twelve_strategic_scenarios`, `province.*`, `politics.historical_events_1908_1914_prompt14`, `ai.resource_fiscal_assistant_crisis_recovery`).
