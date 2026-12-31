# MANUAL 01 — Balanceo Militar, Economía y Provincias

> **Fuente de verdad de diseño y balanceo** extraída directamente de `military_types.hpp`, `military_data.cpp`, `military_system.cpp`, `generals_data.hpp`, `economy_types.hpp`, `economy_system.cpp`, `world_market_types.hpp`, `province_types.hpp` y `province_manager.cpp`.

---

## 1. Unidades Militares (`UnitType 0..12` — 13 Unidades)

El orden estándar de costos y mantenimiento de los 8 recursos es siempre:
**`{Grano, Pescado, Madera, Hierro, Carbón, Petróleo, Gas, Dinero}`** (`{Grain, Fish, Wood, Iron, Coal, Oil, Gas, Money}`).

| ID | Unidad | Dominio | HP | Atq | Def | Vel (`px/h` / `km/h`) | Alcance | Carga | Prod. Base | Req. Técnico | Costo `{G,F,W,I,C,O,Gs,$}` | Upkeep/d `{G,F,W,I,C,O,Gs,$}` |
| :-: | :--- | :--- | :-: | :-: | :-: | :---: | :-: | :-: | :---: | :--- | :--- | :--- |
| `0` | **Infantería** (`Infantry`) | Tierra | 100 | 12 | 15 | `3.27` (`36`) | 0 | 1 | `57600s` (`16h`, `8h` dbl) | Día 1 | `{10,0,4,4,0,0,0,20}` | `{1,0,0,0,0,0,0,1}` |
| `1` | **Caballería** (`Cavalry`) | Tierra | 110 | 22 | 12 | `4.36` (`48`) | 0 | 2 | `86400s` (`24h`) | Día 1 | `{14,4,6,4,0,0,0,35}` | `{1,1,0,0,0,0,0,2}` |
| `2` | **Artillería** (`Artillery`) | Tierra (Mec) | 90 | 28 | 10 | `2.27` (`25`) | 1 hop | 2 | `172800s` (`48h`) | Fábrica N1, Día 6+ | `{4,2,12,16,4,2,2,50}` | `{1,0,0,0,1,1,0,3}` |
| `3` | **Auto Blindado** (`ArmoredCar`) | Tierra (Mec) | 130 | 18 | 24 | `6.55` (`72`) | 0 | 2 | `86400s` (`24h`) | Fábrica N1 (N2 en Día 5+) | `{3,1,6,18,4,4,2,55}` | `{0,0,0,0,0,1,0,2}` |
| `4` | **Tanque** (`Tank`) | Tierra (Mec) | 220 | 42 | 36 | `2.73` (`30`) | 0 | 4 | `129600s` (`36h`) | Fábrica N4, Día 12+ | `{4,2,8,32,8,10,4,95}` | `{1,0,0,1,1,1,0,4}` |
| `5` | **Transporte** (`Transport`) | Mar (Mec, Costa) | 80 | 2 | 4 | `1.91` (`21`) | 0 | Cap 8 | `10800s` (`3h`) | Costa, Día 1 | `{2,2,16,10,6,2,0,35}` | `{0,0,0,0,1,0,0,2}` |
| `6` | **Submarino** (`Submarine`) | Mar (Mec, Sigilo) | 140 | 32 | 18 | `2.73` (`30`) | 0 | 0 | `129600s` (`36h`) | F1 + Puerto + Día 6+ | `{2,2,6,24,6,8,2,70}` | `{0,0,0,0,1,1,0,3}` |
| `7` | **Crucero** (`Cruiser`) | Mar (Mec, Costa) | 200 | 36 | 32 | `3.64` (`40`) | 1 hop | 0 | `172800s` (`48h`) | F1 (F2) + Puerto + Día 8+ | `{3,3,14,30,10,8,3,90}` | `{0,0,0,0,1,1,1,4}` |
| `8` | **Acorazado** (`Battleship`) | Mar (Mec, Costa) | 320 | 56 | 48 | `2.73` (`30`) | 1 hop | 0 | `172800s` (`48h`) | F3 + Puerto + Día 14+ | `{4,4,22,52,18,16,5,140}` | `{0,1,0,1,2,2,1,7}` |
| `9` | **Caza** (`Fighter`) | Aire (Mec) | 95 | 24 | 22 | `19.64` (`216`) | 1 hop | 0 | `129600s` (`36h`) | F2 + Aeródromo + Día 10+ | `{2,2,14,12,4,8,2,65}` | `{0,0,0,0,0,1,0,3}` |
| `10` | **Bombardero** (`Bomber`) | Aire (Mec) | 120 | 40 | 14 | `13.09` (`144`) | 1 hop | 0 | `144000s` (`40h`) | F2 (F3) + Aeródromo + Día 16+ | `{2,2,20,18,6,12,4,95}` | `{0,0,0,0,1,2,0,5}` |
| `11` | **Cañón Ferroviario** (`RailroadGun`) | Tierra (Mec, Solo Riel) | 180 | 68 | 14 | `1.36` (`15`, sin mult riel) | 2 hops | 0 (no embarca) | `172800s` (`48h`) | F3 + Ferrocarril + Día 22+ | `{0,0,10,60,26,8,6,180}` | `{0,0,0,1,2,1,0,7}` |
| `12` | **Globo de Observación** (`ObservationBalloon`) | Aire (No Mec) | 80 | 0 | 12 | `1.91` (`21`) | 1 (`300 km` recon) | 1 (embarcable) | `172800s` (`48h`) | F1 + Día 4+ | `{0,0,12,4,2,0,6,40}` | `{0,0,0,0,0,0,1,1}` |

### Bonificaciones y Reglas Especiales por Unidad
- **Anti-Aéreo (AA):** `Fighter` **+45%**, `ObservationBalloon` **+40%**, `Cruiser` **+35%**, `Battleship` **+15%**. (Además `ArmoredCar` ofrece fuerte cobertura antiaérea en campo y las baterías en tierra contrafuego capado al 65%).
- **Anti-Submarino (ASW):** `Cruiser` **+30%**, `Battleship` **+10%**.
- **Spotter de artillería:** `ObservationBalloon` da **+12%** de bonificación al bombardeo amigo dentro de su radio (`300 km` calibrados). Se mueve usando conectividad terrestre (`can_step_between_for_army`) para no quedar bloqueado por provincias extensas como Marruecos.
- **Cañón Ferroviario (`RailroadGun`):** Solo transita por nodos con **Ferrocarril** operativo, no recibe multiplicador adicional de velocidad ferroviaria (`15 km/h` fijos) y `cargo = 0` impide su embarque marítimo.

---

## 2. Terrenos Combinados (`compute_combined_terrain_modifier`)

Cuando una provincia combina múltiples etiquetas de terreno, los porcentajes se multiplican y se acotan (**clamp**):
- **Velocidad:** `[35%, 120%]`
- **Ataque:** `[60%, 120%]`
- **Defensa cuerpo a cuerpo:** `[85%, 165%]`
- **Defensa a distancia:** `[90%, 150%]`

| Terreno | Velocidad | Ataque | Defensa | Defensa a Distancia |
| :--- | :---: | :---: | :---: | :---: |
| **Llanuras** (`Plains`) | 100% | 100% | 100% | 100% |
| **Bosque** (`Forest`) | 76% | 92% | 122% | 118% |
| **Montañas** (`Mountains`) | 52% | 80% | 140% | 130% |
| **Cruce de Río** (`RiverCrossing`) | 80% | 90% | 116% | 105% |
| **Costa** (`Coast`) | 95% | 96% | 108% | 100% |
| **Urbano** (`Urban`) | 88% | 88% | 130% | 120% |
| **Isla** (`Island`) | 78% | 88% | 125% | 112% |

---

## 3. Reglas de Combate, Logística y Generales (`MilitaryConfig` & `military_system.cpp`)

### 3.1 Apilamiento (*Stack Rule* 20/50) y Rondas de Combate
- **Factor de eficacia de pila:**
  - Unidades `1..20`: **100%** de potencia de fuego efectiva.
  - Unidades `21..50`: decaimiento lineal marginal hasta **0%** en la unidad 50.
  - Unidades `> 50`: aportan **0% de ataque** (actúan únicamente como esponja de HP / rotación de daño).
- **Resolución por rondas:**
  - `combat_round_seconds = 3600` (1 ronda por hora de juego).
  - `damage_scale_pct = 24`, `combat_variance_pct = 10` (±10% determinista vía RNG).
  - Límite de rondas por batalla continua: **48**.
  - **Armas combinadas:** `combined_arms_bonus_pct = +12%` cuando coexisten infantería/caballería/blindados o apoyo integrado.
  - **Artillería sin escolta:** `unscreened_artillery_penalty_pct = -25%` si combate sin unidades de primera línea cubriéndola.
  - **Retirada automática por moral:** `retreat_morale_threshold = 22` (sube a **`40`** si la postura del ejército es `Passive`, `+18`).

### 3.2 Fortificaciones (`Fortress` Niveles 1..5)
| Nivel Fortaleza | Reducción Daño Cuerpo a Cuerpo | Reducción Máx. Bombardeo | Ocultación de Guarnición |
| :---: | :---: | :---: | :--- |
| 1 | **67%** (escalado por integridad) | Clampeado `[0%, 75%]` | Visible |
| 2 | **80%** | Clampeado `[0%, 75%]` | **Oculta** si integridad `>= 25%` |
| 3 | **86%** | Clampeado `[0%, 75%]` | **Oculta** si integridad `>= 25%` |
| 4 | **89%** | Clampeado `[0%, 75%]` | **Oculta** si integridad `>= 25%` |
| 5 | **91%** (tope `[0%, 91%]`) | Clampeado `[0%, 75%]` | **Oculta** si integridad `>= 25%` |

### 3.3 Bombardeo y Operaciones Aéreas
- **Alcance de bombardeo:** `3x` el radio base calibrado en píxeles (según `GeoScaleEngine`).
  - Límite de salto aéreo: `max_air_hop_distance_px = 260 px`
  - Límite de salto naval: `max_naval_hop_distance_px = 180 px`
- **Daño colateral / ciudad / AA:**
  - *Splash*: radio `10 px` con **30%** del daño.
  - Daño a infraestructura/ciudad cuando el objetivo está a `<= 20 px` del nodo urbano.
  - Contrafuego AA en tierra capado al **65%**; interceptación aérea reduce potencia atacante en **-35%**; globo amigo en cobertura suma **+12%** spotter.
- **Autonomía y repostaje aéreo (`AirOpsTick`):**
  - Consumo en **Patrulla**: `-8%/h`
  - Consumo en **Intercepción**: `-10%/h`
  - Consumo por **Ataque (*Strike*)**: `-12%` por salida
  - **Repostaje**: `+20%/h` estando dentro de `air_resupply_range_px = 280 px` de un Aeródromo aliado operativo.
  - **Retorno a base (RTB) automático:** se dispara cuando el combustible baja a **`<= 20%`**.

### 3.4 Movimiento, Contacto en Ruta, Ferrocarril, Anfibio y Cerco
- **Contacto analítico en carretera (`RoadContact`):** Radio de intercepción `road_contact_radius_px = 4.0f` sobre los segmentos de trayectoria (impide que dos ejércitos se crucen "atravesándose" en el camino y evita combates prematuros a larga distancia visual).
- **Marcha forzada:** `+50%` velocidad (no aplica sobre ferrocarril), `-5%` moral por hora (se detiene automáticamente si la moral cae a `<= 15%`), **0 desgaste** de HP u organización adicional.
- **Ferrocarril:** **`250%`** de velocidad (con tope `railroad_max_base_speed_px_h = 16.4f` y **75%** de mitigación de penalizaciones de terreno).
- **Territorio enemigo sin riel:** velocidad reducida al **`35%`**.
- **Embarque / Desembarque:**
  - Duración base: `10800s` (**3 horas**).
  - En costa hostil (*contested landing*): `+50%` tiempo (**4.5 horas**).
  - Con Puerto amigo operativo: `-50%` tiempo (**1.5 horas**).
  - Modificadores en combate de desembarco: atacante **`75%`** poder (`landing_attacker_power_pct`), defensor recibe **`+35%`** vulnerabilidad (`landing_defender_vulnerability_pct`).
  - Hundimiento en tránsito naval: pérdida del **`75%`** de la carga embarcada (`sinking_cargo_loss_pct`).
- **Aislamiento por cerco (*Encirclement*):** Sin conexión logística con núcleo propio: **`-35%`** potencia de combate (rinde al `65%`), **`-6`** moral/día y **`-15`** suministro/día.

### 3.5 Generales (`generals_data.hpp`)
- **Cupo máximo por nación:** `5` ranuras activas.
- **Niveles L1..L5:** Umbrales de XP `0 / 100 / 250 / 500 / 900`.
- **Tiempos y condiciones:** Movilización `2h`, recuperación tras herida/derrota `12h`, moral mínima para operar `65`.
- **9 habilidades (`GeneralSkillType`):** Infantería, Asalto, Defensa, Artillería, Blindados, Ingeniería/Fortaleza, Logística, Naval y Reconocimiento/Aéreo.

---

## 4. Economía Nacional (`economy_types.hpp`, `economy_system.cpp`) y Mercado (`world_market_types.hpp`)

### 4.1 Los 8 Recursos y Fondos Compartidos
1. **8 recursos:** `Grain`, `Fish`, `Wood`, `Iron`, `Coal`, `Oil`, `Gas`, `Money`.
2. **Pool de Alimentos (conservación automática):** Se consume según `grain_share_pct` (el resto de `Fish`).
3. **Pool de Energía (conservación automática):** Se consume según `coal_share_pct` + `oil_share_pct` (el remanente se cubre con `Gas`).
4. **Política fiscal y racionamiento:**
   - `tax_rate_pct`: rango `[50%, 150%]`
   - `rationing_pct`: rango `[50%, 125%]`
5. **Corrupción y escasez:**
   - Corrupción progresiva al superar el umbral `overexpansion_free_provinces`.
   - Déficit de recursos concede **1 día de gracia** antes de aplicar penalizaciones plenas; `total_prod_efficiency_pct` queda acotado en **`[40%, 100%]`**.

### 4.2 Modelo Industrial *Darkest Hour* (IC)
En `EconomySystem::recalculate_national_aggregates`:
- `base_ic = provinces * base_ic_per_prov + factories * ic_per_factory`
- **Demanda de materias primas por cada 10 IC:** consume proporcionalmente `Coal`, `Iron`, `Wood`, `Oil`, `Gas`.
- **Estrangulamiento por falta de insumos:**
  `raw_material_throttle_pct = max((min_ratio * 65 + avg_ratio * 35) / 100, min_ratio == 0 ? 0 : 25)`
- **5 deslizadores de asignación de IC (`IcCategory`):** valores iniciales `{30, 25, 25, 10, 10}` en orden:
  1. `ConsumerGoods` (30% — reduce disidencia)
  2. `Production` (25% — financia líneas militares y edificios)
  3. `Supplies` (25% — sostenimiento del ejército)
  4. `Reinforcements` (10% — reemplazos de bajas)
  5. `Upgrades` (10% — modernización)
- **Disidencia (`dissent`):** rango `[0, 100]`; genera penalización directa a la capacidad industrial (`ic_dissent_penalty_pct`, máximo **50%**).
- **8 etapas de crisis (`CrisisStage 0..7`):** desde `Normal (0)` hasta `FiscalRecoveryProtocol (7)`, activando intereses de deuda de emergencia y límite de endeudamiento antes de forzar austeridad/disolución.

### 4.3 Mercado Mundial (`world_market_types.hpp`)
- Soporta intercambio abierto con hasta **64 naciones fuera del mapa** más las potencias activas, ajustando oferta/demanda diaria en `MarketCycle (1040)` por cada uno de los 7 bienes comerciables contra `Money`.

---

## 5. Provincias, Edificios, Tecnología y Moral (`province_types.hpp`, `province_manager.cpp`)

### 5.1 Parcelas y Edificios (Tiempos de Construcción Reducidos al 50% Actual)
- **8 parcelas por provincia:** Parcela `0` = Núcleo Cívico, Parcela `5` = Ferrocarril, Parcela `6` = Puerto (solo costa), Parcelas `1..4, 7` = uso general.
- **Cola de construcción:** `kMaxConstructionQueuePerProvince = 6`.

| ID | Edificio (`BuildingType`) | Tiempo Base | Máx./Prov. | Req. / Día Desbloqueo | Mantenimiento Diario | Restricciones |
| :-: | :--- | :---: | :---: | :--- | :--- | :--- |
| `0` | **Oficina de Reclutamiento** (`RecruitingOffice`) | **`30s`** | 1 | Día 1 | 0 | Habilita reclutamiento básico |
| `1` | **Cuartel** (`Barracks`) | **`12h`** | 2 | Día 1 | Según diseño | Acelera/desbloquea infantería/caballería |
| `2` | **Fábrica** (`Factory`) | **`24h`** | 4 | Día 1 | **0 mantenimiento** | Base de IC y unidades mecanizadas |
| `3` | **Fortaleza** (`Fortress`) | **`12h`** | 5 | Día 1 | 0 | +Reducción daño (`67%..91%`), oculta guarnición en N2+ |
| `4` | **Ferrocarril** (`Railroad`) | **`36h`** | 1 | Día 2+ | **`2 Carbón + 1 $ / día`** | Parcela 5; 250% vel.; requisito `RailroadGun`; reduce penalización de moral a distancia a la mitad |
| `5` | **Puerto** (`Harbor`) | **`36h`** | 1 | Día 2+ | Según costa | Parcela 6; solo provincias costeras; -50% tiempo embarque; req. naval |
| `6` | **Aeródromo** (`Aerodrome`) | **`12h`** | 1 | Día 8+ | Según aire | Requisito `Fighter`/`Bomber`; repostaje aéreo (`280 px`, `+20%/h`) |

### 5.2 Escala de Desbloqueo Tecnológico por Día (`unit_tech_requirement`)
- **Día 1:** `Infantry`, `Cavalry`, `Transport`, `RecruitingOffice`, `Barracks`, `Factory`, `Fortress`
- **Día 2:** `Railroad`, `Harbor`
- **Día 4:** `ObservationBalloon` (Fábrica 1)
- **Día 5:** `ArmoredCar` (Fábrica 2 desde Día 5 / F1 previo)
- **Día 6:** `Artillery` (F1), `Submarine` (F1 + Puerto)
- **Día 8:** `Aerodrome`, `Cruiser` (F1/F2 + Puerto)
- **Día 10:** `Fighter` (F2 + Aeródromo)
- **Día 12:** `Tank` (F4)
- **Día 14:** `Battleship` (F3 + Puerto)
- **Día 16:** `Bomber` (F2/F3 + Aeródromo)
- **Día 22:** `RailroadGun` (F3 + Ferrocarril)

### 5.3 Fórmula de Moral Objetivo y Revueltas
- **Base:** `85` (provincia núcleo) / `62` (territorio ocupado).
- **Penalización por distancia a la capital (Dijkstra):** `-4` por salto medio (máx `-28` en malla clásica o `-35` bajo `GeoScaleEngine`). Si está **desconectada** de la capital: `-24`. Tener **Ferrocarril** reduce a la mitad la penalización por distancia.
- **Factores dinámicos:** Déficit de comida/energía/dinero, fatiga bélica (`-3` por guerra activa, máximo `-12`), choque de ocupación (`-4 * días`, máximo `-20`), guarnición estacionada, edificios cívicos/fortalezas e influencia de provincias vecinas.
- **Convergencia:** La moral se ajusta cada hora (`MoraleHourly`) hacia su objetivo con un paso máximo de `max_morale_step_per_day = 30`.
- **Riesgo de revuelta:** Se activa si la moral permanece **`< 33%` durante `>= 2` días consecutivos**, sumando `+3%` de probabilidad por cada punto debajo de 33, mitigado directamente por la guarnición estacionada (`g_power / 3.0`).

---

## 6. Tabla de Ajuste Rápido (Qué Tocar y Límites Seguros)

| Qué quieres ajustar | Archivo(s) exactos | Constante / Campo | Rango seguro recomendado | Riesgo si excedes el límite |
| :--- | :--- | :--- | :--- | :--- |
| Costo / Vel / HP de unidad | `engine/military/military_data.cpp` | `UnitStats` por `UnitType` | Velocidades `1.0..25.0 px/h`, HP `50..500` | Rondas eternas (>48) o aviones incapaces de interceptar |
| Distancia real de combate en ruta | `engine/military/military_types.hpp` | `road_contact_radius_px` (`4.0f`) | `2.5f .. 6.0f` | `<2px` hace túneles (ejércitos se cruzan); `>8px` combate a gran distancia visual |
| Daño global / duración batallas | `engine/military/military_types.hpp` | `damage_scale_pct` (`24`), `combat_round_seconds` (`3600`) | `15 .. 35%`, `1800 .. 7200s` | Batallas instantáneas (poca respuesta táctica) o empates infinitos a 48 rondas |
| Regla de apilamiento (*stack*) | `engine/military/military_system.cpp` | Umbrales `20 / 50` | `15..25` pleno, `40..60` tope | Mega-stacks invencibles que anulan la maniobra |
| Autonomía y repostaje aéreo | `engine/military/military_types.hpp` | `air_resupply_range_px` (`280`), consumos `8/10/12`, RTB `20%` | Radio `180..360 px`, RTB `15..25%` | Escuadrones estrellados o atrapados sin aeropuerto cercano |
| Estrangulamiento IC por insumos | `engine/economy/economy_system.cpp` | `base_ic_per_prov`, `ic_per_factory`, `raw_material_throttle_pct` | Piso `20..35%` cuando `min_ratio > 0` | Colapso en espiral irreversible de toda la IA mundial |
| Tiempos de edificios | `engine/province/province_manager.cpp` | `base_build_seconds` en tabla de edificios | `30s`..`72h` (`259200s`) | Tiempos `<10s` rompen el ritmo de días tecnológicos; `>72h` estancan frentes |
| Desbloqueo tecnológico por día | `engine/province/province_manager.cpp` | `unit_tech_requirement(...)` | Días `1 .. 30` | Desbloquear tanques/bombarderos antes de existir economía de petróleo colapsa la IA |
