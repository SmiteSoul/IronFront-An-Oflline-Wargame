# Navegación Marítima Exclusiva y Grafo Naval (`Corrección 6.1.1`)

## 1. Investigación sobre *Supremacy 1914* y su saga

En *Supremacy 1914*, *Call of War* y *Conflict of Nations* (Bytro Labs), el sistema marítimo funciona mediante una arquitectura estrictamente desacoplada del mapa terrestre:

- **Zonas marítimas y rutas navales (*sea zones / waypoints*)**: el océano está dividido en vértices y carriles discretos de navegación conectados exclusivamente sobre agua continua.
- **Separación estricta de grafos**: el movimiento terrestre utiliza el grafo de adyacencia de provincias y carreteras; el movimiento naval jamás reutiliza aristas terrestres ni puede cruzar píxeles de tierra firme.
- **Puertos y conexiones costeras**: los puertos actúan como puentes explícitos entre el grafo terrestre y el grafo marítimo (embarque, desembarco, suministro y producción naval). Las unidades navales permanecen siempre situadas sobre agua frente a la costa o en alta mar.
- **Estrechos y pasos críticos (*chokepoints*)**: canales angostos (p. ej. entre penínsulas o islas) se representan como pasos obligatorios del grafo marítimo donde las flotas pueden bloquear o interceptar el tránsito.
- **Mares cerrados / cuencas aisladas**: las masas de agua sin continuidad navegable entre sí nunca comparten aristas; las rutas entre ellas se rechazan de forma explícita.

## 2. Causa raíz del fallo anterior

Antes de esta corrección, no existía ningún grafo de navegación marítima:

1. `Army` almacenaba únicamente `location_province` (ID de una provincia terrestre), y el renderizado dibujaba los buques en `(province.center_x, province.center_y)`, es decir, en tierra firme.
2. `MilitarySystem::can_step_between(UnitDomain::Naval, ...)` permitía saltar entre provincias costeras adyacentes o entre cualesquiera dos costas a `<= 180 px` en línea recta, **ignorando por completo `world.land_mask`** (y `neighbor_land_mask` en mapas reales como Alemania).
3. Como consecuencia, tanto la lógica de rutas como las líneas dibujadas atravesaban penínsulas, continentes y provincias interiores.

## 3. Arquitectura implementada (`NavalGraph`)

Archivos principales: `engine/military/naval_graph.hpp`, `engine/military/naval_graph.cpp`, `engine/military/military_system.cpp` y `engine/runtime/iron_front_main.cpp`.

### 3.1 Construcción de la máscara de agua real
- `NavalGraph::build(world, extra_land_mask, cell_size=16)` combina `world.land_mask` con `real_ctx->neighbor_land_mask` cuando está activo un escenario real (por ejemplo, Alemania 2026), de modo que países vecinos (Dinamarca, Polonia, Francia, Países Bajos, etc.) actúan como tierra infranqueable para las flotas.
- Etiquetado por **componentes conexos (BFS 4-conectado)**: cada cuenca de agua recibe un identificador único (`water_component`) y se detectan automáticamente los **mares cerrados** (`is_closed_sea`).
- Transformada exacta de distancia a tierra (`water_distance`): los pasos angostos (`water_distance <= 4`) se marcan como **estrechos** (`is_strait`).

### 3.2 Nodos explícitos diferenciados
- **Zona marítima (`NavalNodeKind::SeaZone`)**: un nodo por cada tupla `(celda_x, celda_y, water_component)` situado en el píxel de agua más profundo de su celda (evita unir lados opuestos de un istmo estrecho dentro de una misma celda).
- **Puerto (`NavalNodeKind::Port`)**: nodo ubicado **sobre un píxel de agua** adyacente a cada provincia costera, separado por cuenca (`(province_id, water_component)`) para impedir teletransportes entre dos mares distintos que toquen la misma provincia. Guarda `land_x, land_y` solo como enlace visual de muelle.
- **Estrechos y mares cerrados**: distinguidos explícitamente en metadatos y en la capa visual de depuración.

### 3.3 Validación píxel a píxel de aristas (*Supercover Bresenham*)
- `segment_is_pure_water(x0, y0, x1, y1)` recorre cada píxel y las dos esquinas ortogonales de cada paso diagonal. Ninguna arista puede cruzar una franja terrestre de 1 píxel.
- Búsqueda **A\*** (`find_path_nodes`, `find_path_to_province`, `find_path_between_provinces`) con validación obligatoria `validate_path()` sobre toda ruta devuelta.

### 3.4 Separación estricta de movimiento y estado
- `can_step_between(UnitDomain::Naval, ...)` devuelve siempre **`false`**.
- `Army` añade estado marítimo propio (`naval_node_id`, `nav_x`, `nav_y`, `naval_route`, `naval_route_index`, `hop_start_x/y`, `hop_end_x/y`). En alta mar, `location_province == kNoProvince` y la interfaz muestra **`ALTA MAR`**.
- `army_world_position()` es la **única fuente de verdad** para la posición visual del buque, los combates navales, el bombardeo costero y las líneas de ruta.
- El embarque y el desembarco (`order_embark` / `order_disembark`) exigen que la flota esté **atracada en un nodo `Port` válido** de esa provincia costera; no se permite desembarcar en alta mar.
- ElChecksum determinista (`compute_checksum()`) incorpora `naval_graph_.compute_checksum()`, `naval_node_id` y las coordenadas redondeadas `nav_x, nav_y`.

### 3.5 Capa de depuración visual (`G.MAR`)
- Botón **`G.MAR`** en la pestaña `ANF` del panel militar o atajo de teclado **`G`**.
- Muestra:
  - Aristas marítimas (cian), **estrechos** (aguamarina brillante) y **mares cerrados** (ámbar).
  - Nodos `SeaZone` (puntos 2×2) y nodos **`Port`** (cuadrados dorados 3×3 unidos a su línea de costa).
  - Rutas activas y vistas previas reales (verde válida / roja rechazada), incluyendo destino sobre **agua abierta**.

## 4. Verificación automatizada

Suite estricta nativa (`-std=c++17 -O2 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror`):

- **15/15 pruebas superadas** (**1.504 comprobaciones**, **0 fallos**).
- Prueba `military.naval_navigation_strict_maritime` (**52 comprobaciones**) cubriendo los 10 escenarios exigidos:
  1. Navegación entre dos puertos separados por mar.
  2. Rodeo completo alrededor de una península.
  3. Rodeo alrededor de una isla sin cruzar su interior.
  4. Imposibilidad de atravesar un continente.
  5. Rechazo explícito de provincias interiores terrestres y puntos en tierra.
  6. Rechazo de destinos en cuencas/mares desconectados.
  7. Navegación válida a través de un estrecho angosto.
  8. Transporte con tropas embarcadas navegando por agua, bloqueo de desembarco en alta mar, atraque en puerto, desembarco y captura.
  9. Reconstrucción limpia del grafo naval tras regenerar mapas procedurales con distintas semillas.
  10. Movimiento terrestre intacto utilizando exclusivamente el grafo de provincias.

## 5. Provincias con puertos inhabilitados (cuencas aisladas)

**Motivo.** Existe un subconjunto de provincias costeras donde, aunque técnicamente
se cumple las condiciones para construir un puerto (`requires_coast` satisfecho,
provincia `is_coastal`, parcela costera/muelle 6 disponible), **los barcos que
spawnean en esa provincia quedan atrapados en una cuenca marítima aislada**: no
existe ruta naval (en el grafo `NavalGraph`) hacia las masas marítimas principales
del escenario Europa 1908 — **Báltico, Atlántico, Mediterráneo, Mar Negro y
Canal de Suez**. En el grafo, las cinco masas principales pertenecen a la misma
cuenca conectada (`water_component = 1`). Una provincia cuyo puerto caiga en
otra cuenca (`water_component ≠ 1`) no tiene acceso a ese océano unificado.

**Consecuencia.** Construir un puerto allí daría una **apariencia falsa de
capacidad naval**: el jugador construiría el puerto, los barcos aparecerían en
el mapa, pero no podrían salir de la cuenca aislada ni llegar a ningún océano
principal. Por eso **tanto la construcción de puertos como la producción y
aparición de buques** están **inhabilitados** para esas provincias.

### 5.1 Análisis de detección

Se reconstruyó el `NavalGraph` exactamente como lo hace `MilitarySystem`
(`naval_graph_.build(world, extra_land, 16)` en `engine/military/military_system.cpp`,
con `neighbor_land_mask` como máscara de tierra extra) sobre el escenario Europa
1908 (mapa 960x490, 146 provincias, 30 naciones).

| Masa marítima principal | bbox geográfico (lon/lat) | `water_component` |
|---|---|---|
| Báltico | 11–24 E, 54–66 N | 1 |
| Atlántico | 12 W–5 E, 45–60 N | 1 |
| Mediterráneo | 5 W–25 E, 30–45 N | 1 |
| Mar Negro | 28–44 E, 41–47 N | 1 |
| Canal de Suez | 31–34 E, 29–32 N | 1 |

**Todas las masas principales mapean a la misma cuenca (1)**: están conectadas
entre sí por estrechos navegables y conforman un océano único navegable.

De las **97 provincias costeras** totales:

- **94** tienen acceso a la cuenca principal (`water_component = 1`) → puerto válido.
- **3** tienen su puerto en una cuenca aislada → **puerto inhabilitado**:

### 5.2 Provincias con puerto inhabilitado

| ID | Provincia | Nación | Puerto | `water_component` | Tipo de cuenca |
|---|---|---|---|---|---|
| **53** | Moscovia central (auxiliar) | Imperio ruso | puerto 1135 | **6** | Mar cerrado (`is_closed_sea`), estrecho |
| **72** | Mesopotamia / Frontera árabe (auxiliar) | Imperio otomano | puerto 1159 | **31** | Cuenca aislada (sin `is_closed_sea`) |
| **143** | Hiyaz septentrional (auxiliar) | Imperio otomano | puerto 1233 | **32** | Cuenca aislada (sin `is_closed_sea`) |

- **Provincia 53** — su puerto cae en la cuenca **6**, un mar cerrado. Los barcos
  que spawnean ahí quedan atrapados en ese cuerpo de agua interior, sin conexión
  con el océano principal.
- **Provincias 72 y 143** — sus puertos caen en las cuencas **31** y **32**,
  separadas por tierra y sin aristas que las vinculen al océano conectado (cuenca 1).

### 5.3 Implementación del bloqueo

La inhabilitación se aplica en **dos frentes** para que no exista ningún
camino por el que se pueda construir un puerto **ni producir/aparecer
buques** en estas provincias:

**A. Construcción y reconstrucción de puertos:**

1. **`ProvinceManager::can_build_in_parcel`** (`engine/province/province_manager.cpp`):
   rechaza la orden de construcción con el mensaje
   `"Esta provincia no admite Puerto: su cuenca marítima está aislada del océano principal."`
2. **`MilitarySystem::order_harbor_construction`** y el camino delegado
   `start_delegated_infra_from_queue` (`engine/military/military_system.cpp`):
   rechazan la orden con un `ErrorCode::InvalidState` y el mismo motivo.

**B. Producción y aparición de buques** (Transport, Submarine, Cruiser,
Battleship — las unidades navales):

1. **`MilitarySystem::order_unit_production`** y
   **`MilitarySystem::spawn_units_direct`** (`engine/military/military_system.cpp`):
   rechazan la orden de producción o spawn con el mensaje
   `"Esta provincia no admite buques: su cuenca marítima está aislada del océano principal"`.
2. **`ProvinceManager::can_recruit_unit_in_province`**
   (`engine/province/province_manager.cpp`): rechaza el reclutamiento de
   unidades navales en la validación de la UI.
3. **`nation_can_recruit_unit_at`** (`engine/ai/ai_components.cpp`): la IA
   tampoco reclutará buques en estas provincias.

La lista de provincias inhabilitadas se define en
**`engine/province/province_types.hpp`**:

- `kHarborDisabledProvinces = {53, 72, 143}` — constante de datos.
- `harbor_disabled_for_province(province_id)` — lógica de consulta.
- `is_naval_unit_type(t)` — identifica las unidades navales (Transport,
  Submarine, Cruiser, Battleship) para aplicar el bloqueo en la producción.

**Reconstrucción**: si una de estas provincias llegara a tener un puerto
destruido (por ejemplo, por un evento previo), la reconstrucción también se
bloquea en `ProvinceManager` para mantener la coherencia del estado.

### 5.4 Cómo detectar futuras incidencias

Si se regenera el escenario (o cambia el mapa), el análisis se puede repetir con
una herramienta que:

1. Carga el escenario (IFGEO001 / Europa 1908) con `build_real_world_map`.
2. Construye el `NavalGraph` con la misma invocación que `MilitarySystem`
   (`build(world, &ctx.neighbor_land_mask, 16)`).
3. Identifica las masas principales (Báltico, Atlántico, Mediterráneo, Mar Negro,
   Canal de Suez) y su cuenca `water_component` común (la cuenca conectada).
4. Para cada provincia costera, revisa el `water_component` de sus nodos de
   puerto (`ports_for_province`). Cualquier provincia cuyo puerto no pertenezca
   a la cuenca principal está aislada y su puerto debería inhabilitarse.

**Nota**: el grafo naval se construye una sola vez durante la inicialización de
`MilitarySystem`. La cuenca aislada de un puerto se refleja en el campo
`NavalNode::water_component` de cada nodo de puerto.
