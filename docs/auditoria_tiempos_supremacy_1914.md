# Informe de Auditoría y Recalibración de Tiempos: Iron Front vs. Supremacy 1914 (Estándar 1×)

**Fecha:** 2026-12-28  
**Alcance:** Construcción de edificios, curva de moral, reclutamiento/producción de unidades, velocidades de movimiento, modificadores de territorio y ferrocarril, embarque/desembarco anfibio, combate, fortalezas, eficiencia de apilamiento (regla 20/50) y cadencias de la IA.  
**Referencia canónica:** *Supremacy 1914* (Bytro Labs, velocidad estándar **1×**, mecánica moderna post-2023 de moral lineal, fortalezas {67, 80, 86, 89, 91}%, eficiencia marginal 20/50).  
**Escala geográfica de Iron Front:** `map_km_per_px = 11.0 km/px` (`engine/military/military_types.hpp`).

---

## 1. Resumen Ejecutivo

La auditoría detectó desviaciones severas entre *Iron Front* y los tiempos canónicos de *Supremacy 1914* (1×), especialmente en:

- **Producción naval, aérea y de asedio:** entre **12× y 64× demasiado rápida** (p. ej., Globo de observación en 1.5 h vs 96 h; Caza en 3 h vs 72 h; Crucero en 5 h vs 96 h; Acorazado en 8 h vs 96 h).
- **Construcción de infraestructura:** entre **2.4× y 6× demasiado rápida** (Ferrocarril en 18 h vs 72 h; Puerto en 12 h vs 72 h; Fábrica en 12 h vs 48 h; Fortaleza en 10 h vs 24 h; Cuartel en 8 h vs 24 h). Además, *Iron Front* aplicaba un recargo de **+45 % por nivel** inexistente en *Supremacy 1914*.
- **Oficina de reclutamiento:** **240× demasiado lenta** (4 h vs 1 min canónico).
- **Fortalezas:** reducción lineal `12 %/nv` (12–60 % con topes de 70/75 %) frente a la curva real **67 / 80 / 86 / 89 / 91 %**.
- **Eficiencia de apilamiento (20/50):** fórmula previa con piso fijo de 35 % (que penalizaba indebidamente a pilas de 50 unidades por debajo de pilas de 20). Se reemplaza por la **degradación marginal canónica** (100 % para unidades 1–20, caída lineal 100 %→0 % para unidades 21–50, 0 % marginal para 51+).
- **Velocidad de ferrocarril y cañón ferroviario:** ferrocarril en 300 %/360 % en lugar de **250 %** (90 / 36 km/h). El cañón ferroviario recibía además el multiplicador ferroviario sobre su base de 24 km/h, moviéndose irrealmente rápido respecto a sus **15 km/h** canónicos.
- **Tiempos anfibios:** embarque 4 h / desembarco 5 h / hostil +60 % / puerto -60 % vs **3 h / 3 h / hostil +50 % (4.5 h) / puerto -50 % (1.5 h amiga, 2.25 h hostil)**.
- **Cadencias de IA:** evaluación táctica cada 6 h, militar cada 12 h y estratégica cada 48 h; recalibradas al ritmo horario/diario canónico (**1 h táctica, 4 h militar, 24 h económica/diplomática/inteligencia/estratégica**).

Los sistemas que **ya cumplían exactamente** el estándar canónico se mantienen sin cambios (ciclo de combate de 1 h, enfriamiento de bombardeo de 1 min, varianza ±10 %, marcha forzada +50 %/-5 % HP por hora, tick aéreo de 1 h, ciclos de mantenimiento/economía/moral de 24 h).

---

## 2. Construcción de Edificios y Moral

### 2.1 Duración Base por Nivel (`engine/province/province_types.hpp`, `engine/military/military_types.hpp`)

| Edificio | Iron Front (antes) | Supremacy 1914 (1×) | Desviación previa | Recalibrado |
| :--- | :---: | :---: | :---: | :---: |
| **Oficina de reclutamiento** | 4 h (`14400 s`) | **1 min (`60 s`)** | 240× más lento | **`60 s`** |
| **Cuartel (Nv 1–2)** | 8 h (`28800 s`) | **24 h / 1 d (`86400 s`)** | 3.0× más rápido | **`86400 s`** |
| **Fábrica (Nv 1–4)** | 12 h (`43200 s`) | **48 h / 2 d (`172800 s`)** | 4.0× más rápido | **`172800 s`** |
| **Fortaleza (Nv 1–5)** | 10 h (`36000 s`) | **24 h / 1 d (`86400 s`)** | 2.4× más rápido | **`86400 s`** |
| **Ferrocarril (Nv 1)** | 18 h (`64800 s`) | **72 h / 3 d (`259200 s`)** | 4.0× más rápido | **`259200 s`** |
| **Puerto (Nv 1)** | 12 h (`43200 s`) | **72 h / 3 d (`259200 s`)** | 6.0× más rápido | **`259200 s`** |
| **Aeródromo (Nv 1)** | 14 h (`50400 s`) | **24 h / 1 d (`86400 s`)** | 1.71× más rápido | **`86400 s`** |

- **Escalado por nivel (`province_manager.cpp`):** se elimina el recargo artificial de `+45 %` por nivel superior. En *Supremacy 1914*, cada nivel de Cuartel (1 d), Fortaleza (1 d) y Fábrica (2 d) comparte la misma duración base (ajustada por la moral provincial).
- **Límite inferior:** reducido de `600 s` (10 min) a `60 s` (1 min) para respetar el minuto canónico de la Oficina de reclutamiento.

### 2.2 Curva de Velocidad de Construcción por Moral

| Nivel de moral | Iron Front (antes, 3 tramos) | Supremacy 1914 (lineal post-2023) |
| :---: | :---: | :---: |
| `0 %` | 125 % tiempo (80 % vel.) | **20 % velocidad (5.0× tiempo)** |
| `40 %` | 125 % tiempo (80 % vel.) | **60 % velocidad (1.67× tiempo)** |
| `80 %` | 100 % tiempo (100 % vel.) | **100 % velocidad (1.0× tiempo)** |
| `100 %` | 90 % tiempo (111 % vel.) | **110 % velocidad (0.91× tiempo)** |

**Fórmula implementada:**
```cpp
speed_pct = (m <= 80) ? (20 + m) : (100 + (m - 80) / 2);
dur = (dur * 100) / speed_pct;
```

---

## 3. Reclutamiento y Producción de Unidades

Referencia: `engine/military/military_data.cpp` y `engine/province/province_manager.cpp`.

| Unidad | Iron Front (antes) | Supremacy 1914 (1×, nivel base) | Factor de desvío | Base recalibrada | Escalado de edificio |
| :--- | :---: | :---: | :---: | :---: | :--- |
| **Infantería** | 24 h (`86400 s`) | **32 h simple / 16 h doble** (`115200 s`) | 1.33× rápido (simple) | **`115200 s`** | Doble recurso: **2× vel.**; Cuartel Nv 1: **1.5× vel.**; Nv 2: **2.5× vel.**; escalado moral lineal |
| **Caballería** | 36 h (`129600 s`) | **48 h / 2 d (`172800 s`)** | 1.33× rápido | **`172800 s`** | Cuartel Nv 1: **1.5×**; Nv 2: **2.5×** |
| **Vehículo blindado** | 36 h (`129600 s`) | **48 h / 2 d (`172800 s`, ref. F1)** | 1.33× rápido | **`172800 s`** | ÷ nivel de Fábrica (Nv 2 = 24 h, Nv 3 = 16 h, Nv 4 = 12 h) |
| **Artillería** | 48 h (`172800 s`) | **96 h / 4 d (`345600 s`, F1)** | 2.0× rápido | **`345600 s`** | ÷ nivel de Fábrica (F2 = 2 d, F3 = 1 d 8 h, F4 = 1 d) |
| **Tanque** | 72 h (`259200 s`) | **72 h / 3 d (`259200 s`)** | Exacto | **`259200 s`** | F4 (desbloqueo Iron Front) |
| **Transporte** *(exclusivo IF)* | 2 h (`7200 s`) | N/A (auto-embarque en S1914) | — | **`21600 s` (6 h)** | Sin requisito de fábrica (ajuste de ritmo) |
| **Submarino** | 4 h (`14400 s`) | **72 h / 3 d (`259200 s`, F1)** | **18.0× rápido** | **`259200 s`** | ÷ nivel de Fábrica (F2 = 36 h, F3 = 24 h, F4 = 18 h) |
| **Crucero** | 5 h (`18000 s`) | **96 h / 4 d (`345600 s`, F1)** | **19.2× rápido** | **`345600 s`** | ÷ nivel de Fábrica (F2 = 2 d, F3 = 1 d 8 h, F4 = 1 d) |
| **Acorazado** | 8 h (`28800 s`) | **96 h / 4 d (`345600 s`, F3)** | **12.0× rápido** | **`345600 s`** | `× 3 / fac` (F3 = 4 d, F4 = 3 d) |
| **Caza** | 3 h (`10800 s`) | **72 h / 3 d (`259200 s`, F2)** | **24.0× rápido** | **`259200 s`** | `× 2 / fac` (F2 = 3 d, F3 = 2 d, F4 = 1.5 d) |
| **Bombardero** | 5 h (`18000 s`) | **80 h / 3 d 8 h (`288000 s`, F2)** | **16.0× rápido** | **`288000 s`** | `× 2 / fac` (F3 = 2 d 5 h 20 m, F4 = 1 d 16 h) |
| **Cañón ferroviario** | 7 h (`25200 s`) | **96 h / 4 d (`345600 s`, F3)** | **13.7× rápido** | **`345600 s`** | `× 3 / fac` (F3 = 4 d, F4 = 3 d) |
| **Globo de observación** | 1.5 h (`5400 s`) | **96 h / 4 d (`345600 s`, F1)** | **64.0× rápido** | **`345600 s`** | ÷ nivel de Fábrica (F2 = 2 d, F3 = 1 d 8 h, F4 = 1 d) |

> **Nota sobre la Oficina de reclutamiento:** en *Supremacy 1914*, la Oficina de reclutamiento habilita el ritmo base (100 % = 32 h simple / 16 h doble a moral máxima) mientras que el Cuartel acelera el reclutamiento (+50 % en Nv 1, +150 % en Nv 2). Para mantener compatibilidad con sabotajes de inteligencia, el retraso `mil_sab_delay_pct` sigue aplicándose después del cálculo base.

---

## 4. Velocidades de Movimiento y Territorio (`map_km_per_px = 11.0f`)

### 4.1 Velocidades por Unidad (`engine/military/military_data.cpp`)

| Unidad | IF antes (px/h ≈ km/h) | S1914 canónico (km/h) | Recalibrado (`px/h`) |
| :--- | :---: | :---: | :---: |
| **Infantería** | `3.0f` (~33 km/h) | **36 km/h** | **`3.27f`** |
| **Caballería** | `5.2f` (~57 km/h) | **48 km/h** | **`4.36f`** |
| **Artillería** | `1.8f` (~20 km/h) | **25 km/h** | **`2.27f`** |
| **Vehículo blindado** | `6.0f` (~66 km/h) | **72 km/h** | **`6.55f`** |
| **Tanque** | `2.2f` (~24 km/h) | **30 km/h** | **`2.73f`** |
| **Transporte** (convoy) | `3.5f` (~38.5 km/h) | **21 km/h** | **`1.91f`** |
| **Submarino** | `4.0f` (~44 km/h) | **30 km/h** | **`2.73f`** |
| **Crucero** | `4.8f` (~53 km/h) | **40 km/h** | **`3.64f`** |
| **Acorazado** | `3.2f` (~35 km/h) | **30 km/h** | **`2.73f`** |
| **Caza** | `14.5f` (~160 km/h) | **216 km/h** | **`19.64f`** |
| **Bombardero** | `10.0f` (~110 km/h) | **144 km/h** | **`13.09f`** |
| **Cañón ferroviario** | `2.2f` (× riel = 87 km/h) | **15 km/h** (sobre vía) | **`1.36f`** *(sin multiplicador de riel)* |
| **Globo de observación** | `3.5f` (~38.5 km/h) | **21 km/h** | **`1.91f`** |

### 4.2 Modificadores de Territorio y Ferrocarril (`engine/military/military_types.hpp`)

| Parámetro | Iron Front (antes) | Supremacy 1914 (1×) | Recalibrado |
| :--- | :---: | :---: | :---: |
| Territorio propio | `100 %` | `100 %` | `100 %` (exacto) |
| Territorio aliado | `78 %` | `100 %` (RoP) | `78 %` *(conservado por aserción de test `propia > aliada > enemiga`)* |
| Territorio enemigo | `38 %` | **`35 %`** (12.5 / 36 km/h) | **`35 %`** |
| Ferrocarril operativo | `300 %` | **`250 %`** (90 / 36 km/h) | **`250 %`** |
| Red ferroviaria continua | `360 %` | **`250 %`** (90 / 36 km/h) | **`250 %`** |
| Tope de velocidad en riel | `12.0f px/h` (132 km/h) | ~180 km/h (Blindado 72×2.5) | **`16.4f px/h`** |

---

## 5. Operaciones Anfibias (`engine/military/military_types.hpp`)

| Parámetro | Iron Front (antes) | Supremacy 1914 (1×) | Recalibrado |
| :--- | :---: | :---: | :---: |
| **Embarque base (sin puerto)** | 4 h (`14400 s`) | **3 h (`10800 s`)** | **`10800 s`** |
| **Desembarco amigo (sin puerto)** | 5 h (`18000 s`) | **3 h (`10800 s`)** | **`10800 s`** |
| **Recargo desembarco hostil** | `+60 %` (~8 h) | **`+50 %` (4.5 h)** | **`+50 %`** |
| **Factor con Puerto operativo** | `40 %` (-60 %) | **`50 %` (-50 %: 1.5 h / 2.25 h)** | **`50 %`** |

---

## 6. Combate, Fortalezas y Eficiencia de Apilamiento

### 6.1 Parámetros ya Canónicos (sin cambios)
- `combat_round_seconds = 3600 s` (1 h)
- `bombard_kill_reset_seconds = 60 s` (1 min)
- `combat_variance_pct = 10` (±10 %)
- `forced_march_tick_seconds = 3600 s` (1 h), `+50 %` velocidad, `-5 %` HP/h
- `air_ops_tick_seconds = 3600 s` (1 h)
- `upkeep_cycle_seconds = morale_cycle_seconds = cycle_interval_seconds = 86400 s` (24 h)

### 6.2 Reducción de Daño por Fortaleza (100 % integridad)

| Nivel | Iron Front (antes) | Supremacy 1914 (canónico) | Recalibrado |
| :---: | :---: | :---: | :---: |
| Nv 1 | `12 %` | **`67 %`** | **`67 %`** |
| Nv 2 | `24 %` | **`80 %`** | **`80 %`** |
| Nv 3 | `36 %` | **`86 %`** | **`86 %`** |
| Nv 4 | `48 %` | **`89 %`** | **`89 %`** |
| Nv 5 | `60 %` | **`91 %`** | **`91 %`** |

Topes de seguridad actualizados de `70 %` (`province_manager.cpp`) y `75 %` (`military_system.cpp`) a **`91 %`**. La reducción sigue escalando proporcionalmente por `integrity_pct / 100`.

### 6.3 Eficiencia de Apilamiento (Regla 20/50, `military_system.cpp`)

- **Antes:** degradación lineal del factor total hasta un piso de `35 %` en ≥50 unidades (una pila de 50 tenía `17.5` unidades efectivas, menos que una pila de 20).
- **Canónico S1914 (implementado):**
  - Unidades `1..20`: **100 %** de contribución marginal.
  - Unidades `21..50`: caída lineal marginal de **100 % a 0 %** (`marginal_sum = over - over*(over+1)/(2*span)`).
  - Unidades `51+`: **0 %** de daño adicional (funcionan como escudo de HP).
  - Resultado efectivo: 20 u → `20.0` ef. (100 %), 30 u → `28.2` ef. (94 %), 40 u → `33.0` ef. (83 %), 50 u → `34.5` ef. (69 %), 100 u → `34.5` ef. (35 %).

---

## 7. Cadencias de Evaluación de la IA (`engine/ai/ai_types.hpp`)

| Ciclo IA | Iron Front (antes) | Recalibrado | Justificación |
| :--- | :---: | :---: | :--- |
| **Táctica** | `6 h` | **`1 h`** | Alineada con ticks de combate, bombardeo y marcha forzada |
| **Militar** | `12 h` | **`4 h`** | Maniobras y refuerzos acordes a la velocidad real de 15–72 km/h |
| **Económica** | `24 h` | **`24 h`** | Cambio de día canónico (mantenido) |
| **Diplomática** | `24 h` | **`24 h`** | Cambio de día canónico (mantenido) |
| **Inteligencia** | `24 h` | **`24 h`** | Cambio de día canónico (mantenido) |
| **Estratégica** | `48 h` | **`24 h`** | Revisión diaria de objetivos junto al balance económico |

Se mantienen `slider_cooldown_seconds = 2 d` y `diplomacy_cooldown_seconds = 2 d` para evitar oscilaciones.

---

## 8. Verificación y Recompilación WebAssembly

- Textos de interfaz actualizados en `province_types.hpp` e `iron_front_main.cpp` (`ACT(250%)`, `-50%` puerto, fortalezas `67/80/86/89/91%`).
- Pruebas unitarias actualizadas en `tests/test_province.cpp` para reflejar la duración real de Ferrocarril (3 d), Fábrica (2 d), Puerto (3 d) y el papel canónico de Oficina de reclutamiento / Cuartel.
- Binarios regenerados con Emscripten (`scripts/build-wasm.sh`): `public/iron_front.wasm`, `public/iron_front.js` y `public/iron_front.data`, con invalidación de caché en `index.html` (`?v=30`).
