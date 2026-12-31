# 05 — Análisis de Partidas Reales (AAR) y Lecciones para IRON FRONT

Síntesis analítica de patrones documentados en reportes reales de partida (*After Action Reports*, AAR) de *Supremacy 1914*, contrastando mapas compactos europeos (31 jugadores) con mapas intercontinentales (100 jugadores), y su traducción directa al futuro diseño jugable de **IRON FRONT**.

---

## 1. Comparativa estructural: Mapas de 31 vs. 100 jugadores

| Dimensión estratégica | Escenario de 31 jugadores (*La Gran Guerra / Europa*) | Escenario de 100 jugadores (*Mapa Mundial*) |
| :--- | :--- | :--- |
| **Geometría de frentes** | Distancias cortas, fronteras densas y cuellos de botella inmediatos desde el Día 1. | Frentes continentales amplios separados por océanos y cuellos marítimos/estratégicos. |
| **Valor de los Cañones Ferroviarios** | **Alto en defensa zonal:** un cañón bien cubierto en el núcleo industrial cubre múltiples fronteras cercanas. | **Nicho costero:** excelente batería pasiva de costas contra desembarcos enemigos si estás desconectado, pero difícil de mover por todo el globo. |
| **Peso de la logística marítima** | Secundario (Mediterráneo, Mar del Norte, Báltico) frente al combate terrestre directo. | **Decisivo:** controlar los desembarcos transatlánticos/pacíficos con submarinos, cruceros y aeródromos avanzados define la victoria tardía. |
| **Penalización por distancia a capital** | Manejable en Europa salvo expansiones hacia Norteamérica/Oriente. | Crítica: exige reubicación meditada de capital conforme un imperio absorbe continentes vecinos. |
| **Meta de final de partida** | Choque de bloques de coalición alrededor de Días 14–28 con artillería, tanques y bombarderos medios. | Economía industrial masiva (Días 25–50+): producción en cadena de tanques pesados, bombarderos estratégicos y armadas mixtas. |

---

## 2. Patrones observados en partidas reales (AARs documentados)

### Caso A — El Frente Occidental compacto (Alemania vs. Francia en mapas europeos)
- **Dinámica observada:** En los primeros 3–5 días, ambos países tienden a chocar en la frontera del Rin/Alsacia-Lorena/Bélgica si no pactan diplomáticamente. Un ataque frontal en el Día 2 contra fortalezas Nivel 1–2 termina sistemáticamente en empate sangriento que permite a terceros (Reino Unido, Italia o Austria-Hungría) devorar al país que quedó sin infantería.
- **Patrón ganador:** Los jugadores veteranos aseguran un pacto temporal en el oeste o consolidan **Fortaleza Nivel 2** en las dos provincias fronterizas más estrechas, mientras expanden primero hacia microestados vecinos o IA débiles (Países Bajos, Bélgica, Dinamarca o Suiza) para duplicar su base de Hierro/Carbón antes de lanzar un asalto con artillería en el Día 6–8.

### Caso B — Espacio frente a velocidad (Invasión sobre potencias extensas como Rusia)
- **Dinámica observada:** Invadir rápidamente territorio profundo de un país extenso estira las líneas de suministro, dispara la penalización por distancia a capital y deja las provincias recién tomadas por debajo del 30 % de moral con alta tasa de revueltas nocturnas.
- **Patrón ganador (defensor y atacante):**
  - El defensor cede periferia sin gastar infantería innecesaria, concentra masa en nudos ferroviarios tras fortalezas y desgasta las puntas de lanza enemigas con artillería antes de contraatacar cerca del cambio de día.
  - El atacante evita la "guerra relámpago vacía": avanza por fases ferroviarias, deja guarniciones de contención, construye aeródromos intermedios y sincroniza la toma final de la capital enemiga minutos antes del cambio de día para estabilizar moral en bloque.

### Caso C — Guerra estática de trincheras/artillería vs. Ruptura mecanizada tardía
- **Dilema documentado en AARs tardíos:**
  - *Victoria posicional estática:* En cuellos de botella o archipiélagos defendidos por red ferroviaria completa, fortalezas Nivel 4–5 y cañones ferroviarios respaldados por artillería, el atacante pierde decenas de miles de hombres intentando romper de frente. Los defensores acumulan ratios de bajas muy favorables desgastando cada intento antes de que alcance cuerpo a cuerpo.
  - *Ruptura móvil superior (meta dominante tardía):* Cuando el atacante evita el bombardeo frontal lento y concentra **tanques pesados**, **cazas de superioridad** y **oleadas de bombarderos en patrulla** sobre un sector débil o flanco sin cobertura aérea, la artillería y cañones ferroviarios enemigos —lentos e indefensos en cuerpo a cuerpo— quedan rodeados, superados por movilidad o anulados desde el aire antes de poder replegarse.

### Caso D — Fracaso típico de invasiones anfibias en mapas de 100 jugadores
- **Fallo recurrente:** Enviar una gran flota de 80–150 unidades de infantería en transporte directo sin escolta de cruceros ligeros ni reconocimiento submarino previo.
- **Desenlace habitual en AAR:** El defensor detecta la flota a mitad de travesía o al inicio del desembarco, posiciona 2–4 bombarderos en **Patrulla** junto a artillería costera/cruceros y destruye más del 70 % de la fuerza invasora en pocas horas aprovechando la penalización anfibia de combate sin perder apenas guarnición propia.

---

## 3. Traducción directa al futuro diseño de *gameplay* en IRON FRONT

Al diseñar las futuras mecánicas de juego sobre la base técnica ya construida en **IRON FRONT** (C++17, `SimulationManager`, `EconomySystem` y `geo` con provincias reales como Alemania `2026`/`1989`/`1936`/`1914` y mapas procedurales):

1. **Economía y ciclo diario (`EconomySystem` + `SimulationManager`):**
   - Mantener la resolución económica/moral por ciclos discretos predecibles (pulsos diarios y pulsos tácticos horarios), evitando simulaciones continuas costosas en hardware modesto (`64 MB VRAM` / mononúcleo).
   - Conservar la distinción entre **recursos estratégicos reales** (alimentos, madera, hierro, carbón, petróleo, dinero) y penalizaciones reales cuando exista déficit sostenido.
2. **Moral provincial ligada a geografía real (`geo_projector` / `WorldMap`):**
   - Modelar distancia a la capital, influencia de vecinos, riesgo de inestabilidad bajo umbral bajo (< 30 %) y coste estratégico real de perder o reubicar la capital en mapas como Alemania `1914` vs `2026`.
3. **Combate táctico sin micro-explotación:**
   - Implementar desde el primer día rendimientos decrecientes por exceso de concentración (análogos a la regla 20/50) para premiar frentes amplios y armas combinadas frente a pilas monstruosas únicas, neutralizando de raíz explotaciones tipo *Flower*.
4. **Logística como sistema central:**
   - Dar peso real a puertos (penalización clara al cruzar agua o desembarcar sin dominio naval), infraestructura ferroviaria (aceleración de tránsito + coste energético en carbón) y cobertura progresiva por alcance (artillería y aviación desde bases conectadas), aprovechando los nodos y regiones reales/procedurales ya existentes en el motor.
5. **Diplomacia explícita y legible:**
   - Diferenciar formalmente estado de guerra, alto el fuego/embargo, paz, tránsito y compartición de mapa, con memoria diplomática de agresiones sin declaración previa para la IA futura.
