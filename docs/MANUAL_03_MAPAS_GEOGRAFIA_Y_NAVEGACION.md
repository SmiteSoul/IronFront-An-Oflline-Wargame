# MANUAL 03 — Mapas, Geografía, Navegación Naval y Persistencia

> **Fuente de verdad técnica** de `engine/geo/*`, `engine/persistence/*`, `WorldGenerator`, `GeoProjection`, `GeoScaleEngine`, `NavalGraph`, `geo_projector.cpp`, `geo_economy_bridge` y `scenario_save`.

---

## 1. Arquitectura Dual de Mapas

El motor soporta dos orígenes geográficos con interfaces unificadas para que la simulación y la IA funcionen igual sobre mapas sintéticos o históricos reales:

| Modo | Origen | Uso principal | Formato / Carga |
| :--- | :--- | :--- | :--- |
| **Procedimental** | `WorldGenerator` | Pruebas rápidas, escenarios balanceados simétricos, benchmarks `sim_bench` | Generado determinísticamente en memoria por semilla |
| **Mapa Real Histórico** | `RealWorld` (`data/europa_1908.ifgeo`, `data/germany.ifgeo`) | Campaña histórica Europa 1908–1914 (`iron_front` WASM y escritorio) | Formato binario **`IFGEO001`** / **`IFGEO002`** con suma **CRC32** verificada |

> En WASM, ambos archivos `.ifgeo` se precargan obligatoriamente mediante `--preload-file` en `CMakeLists.txt`. Si se añade o reemplaza un archivo `.ifgeo`, debe regenerarse el paquete `.data` de Emscripten.

---

## 2. Proyección Geográfica y Escala Real Invariante (`GeoProjection` & `GeoScaleEngine`)

- **`GeoProjection`:** Convierte coordenadas geodésicas `(lat, lon)` del teatro europeo/norteafricano a coordenadas de lienzo del mapa en píxeles `(x, y)` y viceversa.
- **`GeoScaleEngine`:**
  - Calcula distancias geodésicas reales mediante la **fórmula de Haversine sobre el elipsoide/esfera WGS84**.
  - Garantiza **invariancia absoluta respecto al nivel de zoom de la cámara**: que el jugador haga zoom máximo `12x` o mínimo `1x` **no altera** ni la velocidad en `km/h`, ni el radio de `road_contact_radius_px (4.0f)`, ni el radio de bombardeo (`3x`), ni el alcance de reconocimiento del globo (`300 km`).
  - Proporciona calibración uniforme para distancias entre centros de provincias, tiempo de vuelo aéreo (`max_air_hop_distance_px = 260 px`), saltos navales (`max_naval_hop_distance_px = 180 px`) y penalización de moral por distancia desde la capital (máximo `-35` en modo `GeoScale` vs `-28` en malla clásica).

---

## 3. Estrechos Turcos, Masas Terrestres e Islas (`geo_projector.cpp`)

Un problema crítico en mapas rasterizados de Europa es el bloqueo artificial de pasos marítimos estrechos (como los Dardanelos y el Bósforo) o la confusión de penínsulas con islas. El motor resuelve ambos aspectos explícitamente en `geo_projector.cpp`:

1. **Tallado de los Estrechos Turcos (`carve_strait_segment`):**
   - Al rasterizar o cargar el mapa, se tallan explícitamente píxeles navegables continuos a lo largo de **Bósforo -> Mar de Mármara -> Dardanelos**.
   - Esto garantiza que las flotas entren y salgan libremente entre el **Mar Negro**, el **Mar Egeo** y el **Mar Mediterráneo** siempre que el paso no esté bloqueado diplomática o militarmente, sin quedar atrapadas por redondeo de píxeles de costa.
2. **Detección de masas terrestres e islas (`landmass_id` 4-conectado):**
   - Se ejecuta un recorrido por componentes conexas de **4-conectividad** sobre la máscara terrestre.
   - Cada componente recibe un `landmass_id` único; la masa continental principal se registra como `main_lm`.
   - Una provincia es isla real (`is_real_island_province`) **únicamente si `landmass_id != main_lm`**. Esto evita que la IA intente invadir por tierra Gran Bretaña o Irlanda, o que embarque tropas sin motivo en penínsulas conectadas como Italia o Iberia.

---

## 4. Grafo Naval y Navegación Marítima (`NavalGraph`)

`NavalGraph` (`engine/geo/naval_graph.hpp` y `.cpp`) gestiona toda la topología oceánica y costera:

- **Máscaras de píxeles:**
  - `water_mask`: identifica píxeles navegables por buques de superficie y submarinos.
  - `neighbor_land_mask`: identifica píxeles de interfaz litoral aptos para puertos, embarque y desembarco anfibio.
- **Nodos del grafo:**
  - **`SeaZone`:** regiones/nodos marítimos interconectados para ruteo A*/Dijkstra naval de largo alcance y patrullas de combate.
  - **`Port`:** anclaje marítimo asociado a provincias costeras con o sin edificio `Harbor` (los puertos construidos reducen el tiempo de embarque/desembarque en un **-50%**).
- **Validación de línea de agua (*Supercover Bresenham*):**
  - Todo segmento entre dos puntos marítimos o costeros se verifica píxel a píxel mediante algoritmo **Supercover Bresenham** sobre `water_mask`. Si una línea toca tierra sólida aunque sea en diagonal, el segmento se rechaza o se descompone por nodos `SeaZone` para impedir que los barcos atraviesen istmos o penínsulas en diagonal.
- **Detección de mares cerrados:**
  - Antes de planificar rutas o producciones navales costosas (como Acorazados), la IA y el enrutador consultan la componente conexa naval de la provincia costera. En lagos interiores o mares sin salida (ej. Mar Caspio), se inhiben misiones hacia océanos exteriores.

---

## 5. Puente Geoeconómico (`geo_economy_bridge`)

`geo_economy_bridge` conecta la geografía histórica real con la dotación de recursos y demografía inicial de cada provincia en 1908:
- Asigna los **8 recursos** (`Grain, Fish, Wood, Iron, Coal, Oil, Gas, Money`), propiedades de **doble producción**, núcleos (`core`) y población/IC base según la región histórica cargada desde `IFGEO001/002`.
- Configura si la provincia es costera (habilitando la Parcela `6` para `Harbor`) y sus etiquetas de terreno combinado (`Plains`, `Forest`, `Mountains`, `RiverCrossing`, `Coast`, `Urban`, `Island`).

---

## 6. Formato de Guardado Binario Atómico (`scenario_save` — `IFSAV001` v3)

`engine/persistence/` implementa partidas guardadas deterministas y seguras contra cortes de escritura o corrupción:

- **Firma y versión:** Cabecera **`IFSAV001` versión `3`**.
- **Estructura modular:** **12 chunks** independientes identificados por etiqueta y tamaño (metadatos de escenario, reloj/semilla RNG, provincias, edificios/colas, economía/IC, mercado mundial, ejércitos/generales/órdenes, diplomacia, inteligencia/agentes, IA/personalidades/FSM, historia/política, periódico/victoria).
- **Escritura atómica y respaldo:**
  1. Serializa íntegramente a `<nombre>.tmp`.
  2. Rota el guardado previo válido a `<nombre>.bak`.
  3. Renombra atómicamente `<nombre>.tmp` al archivo destino.
  4. En navegador (WASM), sincroniza los cambios con **IndexedDB** mediante `IDBFS`.

---

## 7. Protocolo Estricto para Modificar Mapas, Regiones o Estrechos

Si necesitas añadir provincias, corregir fronteras, abrir un canal/estrecho o ajustar costas:

1. **Nunca modifiques coordenadas a ojo solo en render:** Todo cambio geométrico en mapas reales debe reflejarse en el archivo fuente y regenerar `europa_1908.ifgeo` (formato `IFGEO002` con CRC32 actualizado).
2. **Verifica los Estrechos y Mares Cerrados tras el cambio:**
   - Ejecuta la herramienta **`world_eval`** y las pruebas de **`engine_tests`** (en particular la suite geográfica y naval).
   - Confirma que **Mar Negro <-> Egeo <-> Mediterráneo** mantienen ruta libre en `NavalGraph` (gracias a `carve_strait_segment`) y que **Bósforo/Dardanelos** tienen al menos 2–3 píxeles de holgura en `water_mask` para evitar falsos bloqueos en Supercover Bresenham.
3. **Recalcula `landmass_id`:** Verifica que toda isla real (Gran Bretaña, Irlanda, Sicilia, Cerdeña, Creta, Chipre, Gotland, etc.) conserve un `landmass_id != main_lm` y que ningún puente de un píxel erróneo la conecte al continente europeo.
4. **Actualiza el puente económico si cambian IDs de provincia:** Revisa `geo_economy_bridge` para asegurar que ninguna provincia nueva quede sin asignación de recursos o con `Grain/Money` en cero.
5. **Compatibilidad de guardados:** Si cambia el número o orden de IDs de provincias respecto a campañas guardadas en `IFSAV001` v3, incrementa versión o documenta que los guardados previos pertenecen a la topología anterior.
6. **Reempaquetado WASM:** Si el cambio ocurrió en `data/*.ifgeo`, la compilación de `iron_front` debe regenerarse para actualizar el filesystem precargado (`.data`).
