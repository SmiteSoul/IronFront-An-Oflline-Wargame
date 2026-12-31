# MANUAL 02 — Inteligencia Artificial, Diplomacia, Espionaje, Política y Victoria

> **Fuente de verdad** extraída de `engine/ai/ai_types.hpp`, `engine/ai/ai_components.cpp`, `engine/ai/doctrine_manager.*`, `engine/diplomacy/*`, `engine/intelligence/*`, `engine/victory/*` y `engine/historical/*`.

---

## 1. Arquitectura de la IA (`AIManager` — Máximo `32` Naciones IA)

Cada nación controlada por la IA opera mediante evaluadores desacoplados con presupuesto estricto de órdenes por ciclo, memoria de objetivos, FSM fiscal y deriva acotada de personalidad.

### 1.1 Personalidades Base y Deriva Acotada (*Personality Drift*)
- **7 Arquetipos base:** `Expansionist`, `Defensive`, `Industrial`, `Militarist`, `Diplomatic`, `Opportunist`, `Balanced`.
- **Modulación adaptativa:** Cada eje de personalidad puede derivar dinámicamente **`±35`** puntos respecto a su perfil base según la situación geopolítica, siempre acotado dentro de **`[40, 190]`** (evita que una nación pacífica se vuelva totalmente suicida o que una militarista deje de construir economía).

### 1.2 Las 6 Cadencias Escalonadas (`kAISubsystemId = 400`)

| Evaluador | Evento | Prioridad | Intervalo | Función principal |
| :--- | :--- | :-: | :-: | :--- |
| **Táctico** (`TacticalEval`) | `+30` | `5` | **`1h`** | Reacción inmediata a contactos, retiradas de moral baja, cobertura aérea local y ajuste de artillería/bombardeo. |
| **Militar** (`MilitaryEval`) | `+31` | `4` | **`4h`** | Emisión de órdenes de frente, guarnición de retaguardia, patrulla naval, invasiones anfibias, ataques aéreos y asignación de generales. |
| **Diplomático** (`DiplomaticEval`) | `+33` | `2` | **`6h`** | Evaluar guerras, tratados de paz, alianzas, derechos de paso (ROP), visión compartida y embargos. |
| **Económico** (`EconomicEval`) | `+32` | `3` | **`24h`** | FSM fiscal, ajuste de sliders IC con histéresis, reclutamiento, obras provinciales y comercio de mercado. |
| **Inteligencia** (`IntelEval`) | `+34` | `2` | **`24h`** | Lanzamiento de operaciones de espionaje y despliegue/rotación de agentes en el extranjero. |
| **Estratégico** (`StrategicEval`) | `+35` | `1` | **`24h`** | `ThreatAssessment`, `GoalManager`, `StrategicPlanner`, objetivos de conquista y polarización en bloques (`>= Día 4`). |

---

## 2. Presupuestos de Decisión por Ciclo (Anti-Spam y Equilibrio)

Para garantizar estabilidad de CPU/WASM y evitar órdenes caóticas en un solo tick:
- **`max_orders_per_military_eval = 10`:** Máximo 10 movimientos/ataques por evaluación de 4h. De ellas, **reserva hasta `4` ranuras prioritarias** para cerrar huecos de guarnición en retaguardia y defensa costera antes de ordenar ofensivas lejanas.
- **`max_recruits = 2`:** Máximo 2 colas de reclutamiento por ciclo económico/militar.
- **`max_builds = 2`:** Máximo 2 construcciones provinciales nuevas por ciclo.
- **`max_market = 2`:** Máximo 2 operaciones comerciales de mercado por ciclo.
- **`max_disbands = 1`:** Como máximo 1 disolución de unidad obsoleta/excedente en crisis fiscal por ciclo.
- **`max_diplo = 4`:** Hasta 4 acciones diplomáticas por evaluación de 6h.
- **`max_espionage_ops = 2`**, **`max_agents = 6`** activos simultáneamente por nación.

---

## 3. Subsistemas Internos de la IA (`ai_components.cpp`)

### 3.1 `EconomicAI` — Máquina de Estados Fiscales (FSM) e Histéresis
- **Estados:** `Healthy -> Caution -> Austerity -> Crisis -> Insolvent -> Recovering`.
- **Histéresis de transiciones y sliders (`SliderHysteresisState`):** Mantiene un enfriamiento mínimo de **2 días** antes de revertir cambios bruscos en los deslizadores IC (`ConsumerGoods`, `Production`, `Supplies`, `Reinforcements`, `Upgrades`), evitando oscilaciones diarias.
- **Banderas de causa raíz:** Identifica si el déficit proviene de mantenimiento militar excesivo, paro industrial por falta de materias primas (`raw_material_throttle_pct`), disidencia alta o deuda acumulada, y prioriza la acción correctiva exacta (mercado vs construcción de ferrocarril/fábrica vs austeridad).

### 3.2 `MilitaryAI` y `LogisticsAI` — Doctrina por Dominio
1. **Piso de guarnición de retaguardia (`compute_province_garrison_floor`):** Calcula tropas mínimas en fronteras amenazadas, capital y costas expuestas antes de liberar divisiones para el frente activo.
2. **Clasificación real de islas (`is_real_island_province`):** Comprueba `landmass_id != main_lm` (conectividad real por píxeles/tierra, no suposiciones por nombre), permitiendo detectar qué provincias son auténticas islas que requieren transporte marítimo (ej. Reino Unido, Irlanda, islas nórdicas/mediterráneas).
3. **Guerra naval y patrullas (`execute_naval_warfare_and_patrols`):**
   - Agrupa flotas de combate (`Cruiser`, `Battleship`, `Submarine`) en lugar de mandar barcos sueltos al suicidio.
   - Reconoce **mares cerrados** (`NavalGraph` — ej. Mar Negro antes de controlar o cruzar los Estrechos Turcos) para no quedar bloqueada intentando rutas imposibles.
4. **Operaciones anfibias (`amphibious`):**
   - Reasigna objetivos insulares cuando el corredor naval está libre o escoltado.
   - Extrae excedentes continentales hacia puertos de embarque cuando dispone de `Transport` suficiente.
   - Exige **escolta naval defensiva** cuando detecta bloqueo enemigo en la ruta marítima (evita mandar 1 tropa indefensa contra 5 buques enemigos).
5. **Doctrina aérea (`AirOps`):**
   - **`ObservationBalloon`:** Nunca sobrevuela territorio enemigo sin control; se posiciona en el frente propio, costa o junto a grupos de **artillería** para otorgar el bono `+12%` y visión a `300 km`.
   - **`Fighter`:** Prioriza interceptación sobre el frente activo, capital y puertos/costas estratégicas.
   - **`Bomber`:** Evita blancos con alta densidad antiaérea (`Cruiser`, `ArmoredCar`, `Fighter`, `ObservationBalloon` en cobertura); realiza saltos escalonados (*leapfrog*) hacia aeródromos adelantados y respeta RTB automático al `<= 20%` de combustible.
6. **Asedio y artillería:** Posiciona `Artillery` y `RailroadGun` en el borde de alcance seguro (1 o 2 hops) apoyadas por pantalla de infantería/blindados para no sufrir el `-25%` por falta de cobertura.
7. **Concentración de generales:** Asigna sus mejores generales a los cuerpos de choque principales y a frentes activos.

### 3.3 `StrategicAI` y `DoctrineManager`
- **`StrategicAI`:** A partir del **`Día >= 4`**, inicia la polarización geopolítica diaria formando y equilibrando bloques/coaliciones frente a potencias hegemónicas en ascenso (evitando pasividad cuando una potencia como Alemania o los Otomanos domina Europa).
- **`DoctrineManager`:** Carga hasta **64 principios doctrinales** desde `data/doctrina_iron_front.json` que parametrizan prioridades de artillería, reservas, guerra naval y doctrina de alianzas.

---

## 4. Diplomacia (`DiplomaticSystem`)

- **6 Estados Bilaterales:** `War`, `Peace`, `NonAggression`, `RightOfWay`, `Alliance`, `Coalition` (más estado de tregua/enfriamiento).
- **Permisos direccionales unilaterales:** `RightOfWay` (Paso Militar), `ShareVision` (Visión Compartida), `ShareIntel` (Inteligencia Compartida) y `TradeEmbargo` (Embargo Comercial).
- **Tratados con comercio integrado (`TradeOfferTerms`):** Permite empaquetar intercambios de recursos/dinero junto a acuerdos diplomáticos.
- **Penalizaciones por traición:** Romper pactos de no agresión, paso o alianzas antes de su expiración penaliza severamente la confianza diplomática global e incrementa la hostilidad de terceros en `ThreatAssessment`.

---

## 5. Inteligencia, Niebla de Guerra y Espionaje (`IntelligenceSystem`)

- **Niveles de conocimiento:** `Unknown` -> `Rumored` -> `Estimated` -> `Confirmed` -> `Exact`.
- **4 Operaciones activas** (ajustadas históricamente al **50% de tiempo y costo** respecto al diseño inicial):
  1. Reconocimiento económico/militar
  2. Infiltración de planes y visión
  3. Sabotaje industrial/infraestructura
  4. Corrupción/agitación de moral provincial
- **Agentes persistentes (hasta `6` por nación IA) con 9 tipos de misión (`AgentMissionType`):** contrainteligencia defensiva, vigilancia militar, robo de recursos, sabotaje de fábrica/fortaleza/ferrocarril, propaganda de baja moral, revelación de ejércitos ocultos (incluidas fortalezas N2+) e interceptación diplomática.

---

## 6. Política Histórica (`HistoricalPoliticsSystem`) y Victoria (`CoalitionVictorySystem`)

### 6.1 Política Histórica (`historical_types.hpp`, `kHistoricalSubsystemId = 550`)
- **8 Arquetipos políticos** (Monarquía Constitucional, Imperio Autocrático, República Parlamentaria, Imperio Otomano/Teocrático, etc.) que modulan la predisposición diplomática y estabilidad interna.
- **17 Eventos históricos documentados (1908–1914):** Crisis de Bosnia, Guerras Balcánicas, Crisis de Agadir, Carrera Naval Anglo-Alemana, Movilizaciones de 1914, etc.
- **4 Ramas hipotéticas:** Escenarios alternativos de alianzas y escalada temprana.

### 6.2 Sistema de Victoria (`victory_types.hpp`, `kVictorySubsystemId = 700`)
- **`PowerIndexBreakdown` (7 pilares):**
  1. Provincias controladas y núcleos
  2. Población / Moral media
  3. Capacidad Industrial (IC y Fábricas)
  4. Infraestructura (Ferrocarriles, Puertos, Aeródromos, Fortalezas)
  5. Poder Militar Terrestre
  6. Poder Naval y Aéreo
  7. Estabilidad Económica / Tesoro
- **Condición por defecto:** Conquista del **100%** de las provincias del mapa (en solitario o mediante una **Coalición de 2–3 miembros**). Los puntos de victoria diarios se calculan con prioridad `0` (`VictoryScoreTick` / `CoalitionSync`).

---

## 7. Invariantes de Balanceo para Tocar la IA sin Romper Partidas

1. **Nunca quitar el filtro `is_real_island_province` ni `NavalGraph`:** Si la IA confunde pasos marítimos cerrados o islas con rutas terrestres, atascará divisiones enteras en puertos y dejará flotas encerradas en el Mar Negro.
2. **Respetar las 4 ranuras reservadas en `max_orders_per_military_eval`:** Bajar `max_orders` por debajo de `6` paraliza el frente; quitar la reserva de guarnición deja la capital vacía durante ofensivas.
3. **Mantener histéresis de 2 días en `EconomicAI`:** Quitar el cooldown provoca que la IA cambie sus sliders IC cada día y entre en *thundering herd* en el Mercado Mundial.
4. **No bajar el umbral de RTB aéreo por debajo del 15%:** Los bombarderos y cazas necesitan margen para volver a un aeródromo dentro de `280 px` si la base adelantada cae durante el ataque.
5. **Validar cambios con `telemetry_match`:** Cualquier cambio en pesos de IA debe probarse simulando múltiples días para confirmar que las potencias continentales construyen armada, escoltan desembarcos sobre islas reales y no entran en bancarrota permanente.
