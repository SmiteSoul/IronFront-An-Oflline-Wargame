# MANUAL 04 — Interfaz, Renderizado, Feedback y Protocolos de Ingeniería

> **Fuente de verdad técnica** de `engine/render/*`, `engine/ui/*`, `engine/newspaper/*`, `iron_front_main.cpp`, `lod_renderer.hpp`, `army_ui.hpp`, `tooltip_system.hpp`, `feedback_system.hpp` y normas de ingeniería del repositorio.

---

## 1. Pipeline de Renderizado y Cámara (`PixelRenderer` & `lod_renderer.hpp`)

El motor utiliza un pipeline rasterizado por software/SDL2 de estilo táctico nítido con escalado entero:

| Parámetro | Valor | Notas de diseño |
| :--- | :---: | :--- |
| **Resolución interna del mapa** | **`640 x 360`** | Lienzo de render del mundo (`PixelRenderer`). |
| **Rejilla lógica del HUD** | **`960 x 540`** | Interfaz nítida superpuesta con escalado `NEAREST` entero. |
| **Zoom de `Camera2D`** | **`1x .. 12x`** | Siempre sobre el espacio de coordenadas calibrado (`GeoScaleEngine` desacopla física/alcances del zoom). |

### 1.1 Niveles de Detalle (`LodLevel 0..4`) con Transiciones por Alpha
- **LOD 0 (Macro / Mundo):** Fronteras nacionales, relleno político limpio y nombres curvos de naciones.
- **LOD 1 (Regional):** Aparecen nombres/centros de provincias principales y ejes ferroviarios troncales mediante *alpha fade*.
- **LOD 2 (Operacional):** Estructuras provinciales visibles (fortalezas, puertos, aeródromos), líneas de frente y flotas/ejércitos detallados.
- **LOD 3 (Táctico):** Rutas de marcha exactas, vectores de ataque/bombardeo, iconos de unidades diferenciados y círculos de alcance.
- **LOD 4 (Máximo detalle `<= 12x`):** Render fino de nodos, separación visual de contacto en carretera (`4.0 px` calibrados) y miniaturas nítidas sin difuminado.

### 1.2 Etiquetas Curvas de Naciones (Estilo *HOI4* — Chamfer + PCA)
- Para dibujar títulos como `ALEMANIA` sobre territorios irregulares, el motor calcula la envolvente del país, aplica suavizado **Chamfer** y orienta el eje principal mediante **PCA** (*Principal Component Analysis*), trazando el texto curvado siguiendo el esqueleto geométrico del territorio en lugar de cajas horizontales rígidas.

---

## 2. Gestión de Regimientos por Dominio (`army_ui.hpp`) y Modos de Objetivo (`MilTargetMode`)

La interfaz de regimientos diferencia explícitamente botones, telemetría y acciones según el dominio dominante de la fuerza seleccionada (evitando menús idénticos inservibles para barcos o globos):

| Vista de `army_ui` | Unidades cubiertas | Controles / Información específica |
| :--- | :--- | :--- |
| **Terrestre (`Land`)** | Infantería, Caballería, Artillería, Auto Blindado, Tanque, Cañón Ferroviario | Marcha normal, **Marcha Forzada** (`+50%` vel, `-5%/h` moral), Ataque/Bombardeo (si hay Artillería/Cañón Ferroviario), postura agresiva/pasiva, asignar General, **Dividir (*Split*) / Fusionar (*Merge*)**. |
| **Flota Naval (`Naval`)** | Transporte, Submarino, Crucero, Acorazado | Navegación por `SeaZone`, **Bombardeo Naval** (Cruceros/Acorazados), Patrulla/Escolta costera, estado de carga anfibia (`Cap 8` por Transporte), sigilo submarino. |
| **Escuadrón Aéreo (`Air`)** | Caza, Bombardero | Barra de **Combustible (%)** y aviso de **RTB `<= 20%`**, distancia al Aeródromo más cercano (`280 px`), órdenes de **Patrulla** (`-8%/h`), **Intercepción** (`-10%/h`) y **Ataque aéreo (*Strike*)** (`-12%`). |
| **Globo de Observación (`Balloon`)** | Globo de Observación | Indicador de **radio de reconocimiento (`300 km`)** y bono de spotter (**`+12%`** a artillería aliada), movimiento por conectividad terrestre amiga/frente sin cruzar sobre territorio hostil sin escolta. |

### 2.1 Modos de Apuntado (`MilTargetMode 0..8`) y Previsualización de Alcance en el Cursor
- **`MilTargetMode 0..8`:** Cubre Movimiento, Ataque, Bombardeo de Artillería/Naval, Patrulla Aérea, Ataque Aéreo, Reconocimiento de Globo, Desembarco y Reasignación de Base.
- **Anillo de alcance en vivo sobre el cursor:**
  - Al mover el ratón mientras se comanda **Artillería, Cañón Ferroviario, Crucero o Acorazado** (incluso al posicionar un destino de movimiento), se dibuja en tiempo real el **círculo de alcance balístico desde la posición del cursor**: se resalta en tono **ámbar/naranja** cuando unidades o provincias enemigas caen dentro del radio de fuego proyectado.
  - Con un **Globo de Observación**, el cursor previsualiza el círculo en tono **cian** correspondiente a los **`300 km`** calibrados de cobertura de reconocimiento y spotter.

---

## 3. Periódico, Tooltips y Feedback (`NewspaperSystem`, `TooltipManager`, `FeedbackManager`)

1. **Periódico Mundial (`NewspaperSystem`, `kNewspaperSubsystemId = 800`, `+70`):**
   - Edición diaria automática con **`17` temáticas** (guerras declaradas, caídas de capitales, batallas decisivas, crisis económicas, tratados, construcciones mayores, espionaje revelado) y **`3` niveles** de visibilidad/importancia.
2. **Tooltips Jerárquicos (`TooltipManager`):**
   - Pila estilo **CK3 de hasta `4` niveles anidados** (permite inspeccionar un modificador dentro de otro tooltip bloqueándolo por tiempo o botón sin perder la vista principal).
3. **Notificaciones y Audio (`FeedbackManager`):**
   - Máximo **`5` toasts activos** simultáneamente en pantalla, con historial de hasta **`48` eventos recientes**.
   - **Audio procedural SDL2** con arbitraje de prioridad para evitar saturación cuando ocurren múltiples combates o notificaciones en el mismo segundo.

---

## 4. Protocolos Obligatorios de Modificación del Código

Cualquier desarrollador que modifique el motor debe seguir estrictamente estas reglas para evitar regresiones silenciosas o rotura de builds WASM / Win32:

### Protocolo A — Añadir un Nuevo Evento de Simulación
1. Consulta la tabla maestra en `MANUAL_00`.
2. Si agregas un subsistema nuevo, asígnale un `subsystem_id` centenario libre (p. ej. `900`, evitando `0, 200, 250, 300, 400, 500, 550, 700, 800`).
3. Define el evento como `EventType::CustomStart + N` asegurándote de no colisionar con ningún `+N` existente del mismo subsistema ni del espacio global `+1..+83`.
4. Asigna `priority` coherente (recordando: **menor número = mayor prioridad**; `0` reservado a Victoria/Coalición).
5. Asegúrate de usar el `RNG` determinista del `SimulationManager` y nunca `std::rand()` ni `std::random_device` dentro de lógica de simulación.

### Protocolo B — Reglas de C++17, Win7 32-bit y WASM
1. **Compilación limpia bajo `-Wall -Wextra -Wpedantic -Wshadow -Wconversion`:**
   - Usa `static_cast` explícito entre tipos enteros/flotantes; no sombras parámetros o miembros de clase con variables locales.
2. **Sin SIMD ni APIs modernas de Windows:**
   - Nunca uses intrínsecos SSE/AVX (`<immintrin.h>`) ni `std::thread` sin `#ifdef` adecuado: el build Windows apunta a **Win7 SP1 IA-32 sin SSE/SSE2** y el build **WASM es monohilo (`-sENVIRONMENT=web`)**.
3. **Presupuesto de Memoria (`256 MiB`):**
   - Evita asignaciones dinámicas por frame en `PixelRenderer`, `Logger` o bucles de `AIManager`. El tope duro compartido entre `MemoryTracker` y `-sMAXIMUM_MEMORY` es `268435456` bytes.
4. **Cero desync de escala:**
   - Toda nueva distancia visual de combate, alcance o velocidad debe calcularse mediante `GeoScaleEngine` / constantes calibradas, jamás en píxeles de pantalla dependientes de `Camera2D::zoom`.

### Protocolo C — Añadir o Modificar Unidades / Edificios
1. Actualiza el `enum class UnitType` o `BuildingType` y **sincroniza en el mismo cambio**:
   - `military_data.cpp` (estadísticas y vector de 8 recursos `{G,F,W,I,C,O,Gs,$}`).
   - `province_manager.cpp` (`unit_tech_requirement`, `base_build_seconds`, requisitos de edificio).
   - `army_ui.hpp` / renderizado de iconos (para que la unidad tenga su dominio correcto y botones acordes).
   - `ai_components.cpp` (para que la IA sepa reclutarla, escoltarla o usarla sin dividir por cero o quedar atrapada).
   - `tests/test_military.cpp` y `MANUAL_01`.

### Protocolo D — Cambios en Datos Precargados o Guardados (`IFSAV001` / `IFGEO002`)
1. Si modificas `data/europa_1908.ifgeo`, `data/germany.ifgeo` o `data/doctrina_iron_front.json`, recuerda que en WASM van embebidos con `--preload-file`; cualquier despliegue web requiere regenerar `iron_front.data` + `.wasm`.
2. Si alteras campos serializados en `scenario_save`, mantén el orden/etiquetas de los **12 chunks** o sube la versión de cabecera `IFSAV001` con ruta explícita de migración/rechazo limpio, conservando siempre el flujo atómico `.tmp` -> `.bak` -> destino.

### Protocolo E — Validación y Límites del Entorno de Compilación WASM
- **Orden mínimo de verificación tras cambios C++:**
  1. Compilar y ejecutar **`engine_tests`** (nativo) para validar regresiones lógicas en segundos con consumo mínimo de RAM.
  2. Si tocaste IA o economía, correr **`telemetry_match`** / **`economy_bench`** headless.
  3. Si tocaste geografía o mapas `.ifgeo`, correr **`world_eval`**.
  4. **Advertencia de memoria en contenedor:** La compilación completa de Emscripten (`scripts/build-wasm-realm.mjs` / enlace WASM) puede disparar picos cercanos al límite de **4 GiB de RAM** del contenedor si se lanza en paralelo con otros procesos pesados. Compila primero en nativo (`engine_tests`) y ejecuta la regeneración de `public/iron_front.wasm` de forma aislada con un único job (`-j1`).
