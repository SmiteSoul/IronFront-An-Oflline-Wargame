# Sistema Militar, Movimiento y Combate — IRON FRONT

Documentación técnica y funcional en español del subsistema militar determinista implementado sobre la arquitectura C++17, SDL2 y WebAssembly de **IRON FRONT**.

---

## 1. Arquitectura general

El sistema militar reside en `engine/military/` y está estrictamente desacoplado del renderizador y de SDL2:

| Archivo | Responsabilidad |
|---|---|
| `engine/military/military_types.hpp` | Estructuras compactas de datos, enumeraciones (`UnitDomain`, `UnitType`, `OperationalState`, `TerrainType`, `UpkeepShortagePolicy`, `BattleOutcome`), eventos discretos (`kMilitaryProdCompleteEvent`, `kMilitaryMoveArriveEvent`, `kMilitaryCombatTickEvent`, `kMilitaryUpkeepCycleEvent`), informes y diagnósticos. |
| `engine/military/military_data.hpp/.cpp` | Catálogo configurable inicial de las 11 categorías de unidades, tabla de los 7 modificadores de terreno y construcción del perfil territorial honesto (`build_province_terrain_profile`). |
| `engine/military/military_system.hpp/.cpp` | Implementación monohilo y determinista de `MilitarySystem` heredando `simulation::ISimulationSubsystem`. Gestiona producción, ejércitos, enrutamiento Dijkstra, combate por rondas horarias, bombardeo a distancia, moral/organización, retirada, ocupación territorial y sincronización con `EconomySystem`. |
| `engine/military/military_renderer.hpp` | Glifos pixel art minimalistas 8×8 de alto contraste para las 11 unidades y dibujo ligero de rutas punteadas sin texturas adicionales. |
| `tests/test_military.cpp` | Pruebas automatizadas y medición de rendimiento (`military.units_movement_combat_and_determinism`). |

No existe simulación militar por fotograma: cada producción, llegada de movimiento, ronda de combate y ciclo diario de mantenimiento se programa como un evento discreto en `SimulationManager`.

---

## 2. Catálogo inicial de unidades (configurable por datos)

Los valores están centralizados en `make_default_military_config()` (`engine/military/military_data.cpp`). Son parámetros de equilibrio iniciales inspirados en doctrina histórica y de armas combinadas (`docs/doctrina_estrategica/`), no constantes dispersas en el código.

Orden de recursos: `[Alimentos, Madera, Hierro, Carbón, Petróleo, Dinero]`.

### Terrestres
| Unidad | Salud | Atq | Def | Vel (px/h) | Alcance | Prod. | Coste `[A,M,H,C,P,D]` | Mant./día `[A,M,H,C,P,D]` | Justificación |
|---|---:|---:|---:|---:|---:|---:|---|---|---|
| **Infantería** (`INF`) | 100 | 12 | 15 | 8 | 0 | 1 h | `[10,4,4,0,0,20]` | `[2,0,0,0,0,2]` | Fuerza base de ocupación, pantalla defensiva y absorción de bajas. |
| **Caballería** (`CAB`) | 110 | 22 | 12 | 15 | 0 | 2 h | `[18,6,4,0,0,35]` | `[3,0,0,0,0,3]` | Flanqueo y explotación rápida temprana antes de blindados. |
| **Artillería** (`ART`) | 90 | 28 | 10 | 6 | 1 | 3 h | `[6,12,16,4,2,50]` | `[1,0,1,1,1,4]` | Apoyo de fuego indirecto; penalizada sin escolta cuerpo a cuerpo. |
| **Vehículo blindado** (`BLI`) | 130 | 18 | 24 | 16 | 0 | 3 h | `[4,6,18,4,4,55]` | `[1,0,1,0,1,4]` | Reconocimiento veloz y contención móvil ligera. |
| **Tanque** (`TAN`) | 220 | 42 | 36 | 9 | 0 | 6 h | `[6,8,32,8,10,95]` | `[1,0,2,1,2,6]` | Ruptura acorazada pesada con alto consumo de hierro y combustible. |

### Navales (requieren provincia costera)
| Unidad | Salud | Atq | Def | Vel (px/h) | Alcance | Prod. | Coste `[A,M,H,C,P,D]` | Mant./día `[A,M,H,C,P,D]` | Justificación |
|---|---:|---:|---:|---:|---:|---:|---|---|---|
| **Transporte** (`TRP`) | 100 | 6 | 10 | 11 | 0 | 2 h | `[4,16,10,6,2,35]` | `[1,0,0,1,1,3]` | Logística marítima y soporte anfibio ligero. |
| **Submarino** (`SUB`) | 140 | 32 | 18 | 12 | 0 | 4 h | `[4,6,24,6,8,70]` | `[1,0,1,1,2,5]` | Emboscada naval furtiva vulnerable a escoltas ASW. |
| **Crucero** (`CRU`) | 190 | 30 | 28 | 13 | 1 | 5 h | `[6,14,30,10,8,90]` | `[1,0,1,2,2,6]` | Escolta rápida (+35% antiaéreo, +30% antisubmarino) y bombardeo costero. |
| **Acorazado** (`ACO`) | 320 | 56 | 48 | 9 | 1 | 8 h | `[8,22,52,18,16,140]` | `[2,0,2,3,3,10]` | Buque capital de supremacía naval y fuego costero pesado. |

### Aéreas
| Unidad | Salud | Atq | Def | Vel (px/h) | Alcance | Prod. | Coste `[A,M,H,C,P,D]` | Mant./día `[A,M,H,C,P,D]` | Justificación |
|---|---:|---:|---:|---:|---:|---:|---|---|---|
| **Caza** (`CAZ`) | 95 | 24 | 22 | 34 | 1 | 3 h | `[4,14,12,4,8,65]` | `[1,0,1,0,2,5]` | Superioridad aérea e interceptación (+45% vs aire). |
| **Bombardero** (`BOM`) | 120 | 40 | 14 | 24 | 1 | 5 h | `[4,20,18,6,12,95]` | `[1,0,1,1,3,7]` | Ataque táctico a distancia contra tropas terrestres y buques. |

---

## 3. Terreno y honestidad cartográfica

| Terreno | Velocidad terrestre | Ataque | Defensa | Def. a distancia |
|---|---:|---:|---:|---:|
| **Llanura** | 100 % | 100 % | 100 % | 100 % |
| **Bosque** | 82 % | 92 % | 122 % | 118 % |
| **Montaña** | 62 % | 80 % | 140 % | 130 % |
| **Río** | 88 % | 90 % | 116 % | 105 % |
| **Costa** | 95 % | 96 % | 108 % | 100 % |
| **Urbano** | 90 % | 88 % | 130 % | 120 % |
| **Insular** | 80 % | 88 % | 125 % | 112 % |

- **Modo Procedural:** deriva llanuras, bosques, montañas, costas, ríos e islas a partir del campo real generado (`world.elevation`, `is_coastal`, `landmass_id`).
- **Modo Mundo Real (Alemania):** utiliza únicamente costa, islas, ríos reales proyectados (`real_ctx->rivers`) y cobertura forestal/urbana reportada por fuentes verificadas (`ForestKm2`, `UrbanKm2`, `PopDensityKm2`). **Nunca inventa montañas ni relieve sin un DEM verificado** (`has_verified_relief = false` queda explícito en la pestaña `TERR`).

---

## 4. Movimiento, combate, moral y ocupación

- **Movimiento por grafo:** Dijkstra sobre adyacencia de provincias (`neighbors`) para fuerzas terrestres; enlaces costero-costero dentro del alcance marítimo para navales (rechaza provincias interiores); saltos dentro de `max_air_hop_distance_px` para aéreas. La velocidad de cada ejército queda limitada por su unidad más lenta y el terreno destino.
- **Eficiencia de pila (doctrina 20/50):** hasta 20 unidades operan al 100 %; entre 20 y 50 decae linealmente hasta un piso operativo del 35 %.
- **Armas combinadas:** +12 % al combinar infantería/blindados con apoyo; −25 % a la artillería sin escolta.
- **Combate determinista por eventos:** rondas cada 1 hora mundial con variación controlada ±10 % extraída exclusivamente de `SimulationManager::rng()`. Aplica factores de salud, moral, organización, suministro, aislamiento (−18 %), terreno, bono antiaéreo/antisubmarino y penalización anfibia en islas (−50 %).
- **Retirada:** manual (`RETIRADA`) o automática al caer la moral por debajo de 22 con provincia aliada adyacente.
- **Ocupación territorial:** al entrar un ejército terrestre en provincia enemiga sin defensores (o tras vencer/retirar al defensor), actualiza `world.provinces[].nation_id`, las listas `nations[].provinces`, invoca `EconomySystem::transfer_province_owner(...)`, registra el evento en `TerritoryChangeRecord` y marca el mapa para volver a hornearse.
- **Integración económica:** la producción comprueba fondos y descuenta recursos de forma atómica (nunca gasta reservas inexistentes). El mantenimiento diario se sincroniza con `NationalEconomy::military_upkeep`. Ante impago, la política configurable (`UpkeepShortagePolicy`) aplica penalización de moral y desgaste (`MoraleAndHpAttrition` por defecto).

---

## 5. Controles de la interfaz temporal (`MIL`)

- Botón superior **`MIL`** o tecla **`B`**: abre/cierra el panel militar izquierdo (compatible en paralelo con el panel `ECO` a la derecha).
- Pestañas:
  - **`EJÉR`**: inspección de ejército, composición, fuerza efectiva, `ORD.MOV`, `ATQ.DIS`, `CANC.MOV`, `RETIRADA`, `DIVIDIR 1`, `FUSIONAR` y `DISOLVER`.
  - **`RECL`**: selección entre las 11 unidades, cantidad (`1` / `5`), coste, mantenimiento diario, validación de costa/fondos y `RECLUTAR EN PROV. SEL`.
  - **`BAT`**: batallas activas e historial paginado de informes con bajas exactas, rondas, terreno y ocupación.
  - **`TERR`**: modificadores y verificación cartográfica del terreno seleccionado, diagnósticos globales e historial de ocupaciones.

---

## 6. Resultados de pruebas y rendimiento medidos

Compilación estricta GCC 13 (`-std=c++17 -O2 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror`):
- Suite `engine_tests`: **13/13 pruebas aprobadas, 1.377 comprobaciones, 0 fallos**.
- Prueba `military.units_movement_combat_and_determinism`: **134 comprobaciones aprobadas** cubriendo las 11 categorías de unidades, costes/mantenimiento, formación/división/fusión, armas combinadas, movimiento/cancelación, rechazo de rutas inválidas, combate terrestre/naval/aéreo, bombardeo a distancia, terreno, moral/retirada, ocupación + transferencia económica, rechazo por fondos insuficientes, escasez de mantenimiento y determinismo exacto.
- Rendimiento real medido en contenedor Linux:
  - Escenario: 36 ejércitos simultáneos marchando y combatiendo durante 10 días mundiales discretos.
  - Tiempo total: **1,14 ms** (4 batallas completas, 6 ocupaciones territoriales, checksum determinista `8B1D18B8B657E700`).

---

## 7. Limitaciones actuales conocidas

1. El transporte marítimo de tropas terrestres (embarque y desembarco compuesto sobre `Transport`) aún no existe como orden separada de dos fases; los `Transportes` operan como buques navales independientes.
2. En el Modo Mundo Real, el terreno carece de datos de elevación (DEM), por lo que no genera montañas ni colinas artificiales.
3. No se incluye inteligencia artificial estratégica, diplomacia, tratados, espionaje, edificios ni cadenas industriales complejas (excluidos explícitamente de esta fase).
4. Los gráficos de unidades son iconos pixel art provisionales 8×8 de alto contraste; pueden refinarse en una futura fase visual.
