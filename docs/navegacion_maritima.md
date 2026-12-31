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
