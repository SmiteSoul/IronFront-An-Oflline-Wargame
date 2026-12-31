# Biblioteca de Doctrina Estratégica — Referencia para Diseño de Gameplay

> **Propósito:** Recopilar de forma estructurada manuales oficiales, guías de jugadores veteranos, doctrina militar/económica/diplomática, catálogo de errores frecuentes, tácticas logísticas y análisis de partidas reales de *Supremacy 1914* como referencia directa para diseñar las futuras mecánicas de juego de **IRON FRONT**.  
> **Estado:** Documento exclusivamente de investigación y diseño; no modifica código ni sistemas actuales del motor.

---

## Índice de la Biblioteca

1. **[01 — Manuales oficiales y mecánicas fundamentales](doctrina_estrategica/01_manuales_oficiales_y_mecanicas.md)**
   - Flujo en tiempo real, Índice de Poder (IoP) y condiciones de victoria.
   - Sistema económico de recursos y consumo en el cambio de día.
   - Fórmulas de moral provincial, distancia a la capital y riesgo de rebelión.
   - Tabla oficial de infraestructura, costes/beneficios y calendario de desbloqueo.
   - Matemáticas de combate: *ticks*, escalado por puntos de salud (PS), regla de eficiencia de pila (20/50), reducción de daño por fortalezas (niveles 1–5) y sistema de espionaje.

2. **[02 — Tutoriales avanzados y estrategia económica](doctrina_estrategica/02_guias_jugadores_y_estrategia_economica.md)**
   - Hoja de ruta operativa del Día 1 al Día 12.
   - Rentabilidad por provincia: prioridad absoluta a provincias de doble recurso.
   - Regla de oro de los cuarteles y gestión energética del carbón en ferrocarriles.
   - Blindaje del núcleo industrial (fábricas en retaguardia) y uso del mercado bursátil.
   - Optimización del cambio de día (*Day Change*) y reubicación estratégica de capital.

3. **[03 — Estrategia militar, expansión, defensa y logística](doctrina_estrategica/03_estrategia_militar_y_tacticas.md)**
   - Doctrina por arma: unidades terrestres (orgánicas vs mecanizadas), navales y aéreas.
   - Armas combinadas: infantería como escudo de absorción + artillería/acorazados.
   - Historia técnica y obsolescencia de la táctica *Flower* tras los reajustes de combate.
   - Guerra aérea: superioridad de la *Patrulla* cada 15 min frente al *Ataque Directo* y cadena de aeródromos.
   - Defensa costera, ventana de desembarco (-70 % estadísticas), marcha forzada y ejes ferroviarios.

4. **[04 — Diplomacia, IA, coaliciones y errores frecuentes](doctrina_estrategica/04_diplomacia_y_errores_frecuentes.md)**
   - Los 6 estados diplomáticos oficiales y sus implicaciones de visión, tránsito y comercio.
   - Mecánica oculta de popularidad frente a la IA (umbrales 0–100 %, prevención de guerras múltiples).
   - Formación y supervivencia de coaliciones, vigilancia mediante el periódico y prevención de traiciones.
   - Catálogo de 12 errores frecuentes (principiantes y nivel medio) con contramedida explícita.

5. **[05 — Análisis de partidas reales (AAR) y aplicación a IRON FRONT](doctrina_estrategica/05_analisis_partidas_reales.md)**
   - Comparativa estructural entre escenarios medianos (31 jugadores) y globales (100 jugadores).
   - Arquetipos reales de campaña: Frente Occidental compacto (Alemania/Francia), espacio estratégico profundo (Rusia), bloqueo costero y duelo entre guerra de trincheras y ruptura mecanizada.
   - Matriz de lecciones traducibles al motor **IRON FRONT** (integración futura sobre `SimulationManager`, `EconomySystem`, provincias reales/procedurales y fronteras).

---

## Fuentes principales consultadas

| Fuente | Tipo | Cobertura principal |
| :--- | :--- | :--- |
| **Bytro Support / Help Center (`helpshift.com`)** | Manual y soporte oficial | Combate, moral, reducción de fortalezas, marcha forzada, espionaje y diplomacia. |
| **Supremacy 1914 Official Game Manual (Steam Guide #807746267 & Forum Docs)** | Documentación oficial archivada | Reglas de recursos, edificios, Índice de Poder, cambio de día y relaciones. |
| **Supremacy 1914 Wiki (`fandom.com`)** | Enciclopedia comunitaria | Desbloqueos, fórmulas de producción según moral, costes ferroviarios y unidades. |
| **Guías de veteranos, simuladores (`dxcalc.com`) y AARs comunitarios (`reddit.com/r/Supremacy1914`)** | Análisis empírico y partidas reales | Optimización 20/50, economía temprana, patrullas aéreas, desembarcos y partidas 31p/100p. |

---

## Principios transversales clave para futuro *gameplay* de IRON FRONT

1. **La economía y la moral preceden a la táctica:** un ejército sin respaldo de grano/petróleo o con la capital desprotegida colapsa internamente antes de perder en el frente.
2. **Rendimientos decrecientes frente a masa bruta:** limitar la eficacia ofensiva por tamaño de pila (análogo a la regla 20/50) y penalizar terrenos/desembarcos convierte la maniobra y el terreno real en factores decisivos.
3. **Logística como cuello de botella real:** la red ferroviaria, los puertos, los aeródromos avanzados y la distancia a la capital crean geometrías estratégicas naturales sin necesidad de microgestión artificial.
4. **Simulación por eventos discretos y ciclos diarios:** el modelo de actualización periódica de consumo, moral y espionaje encaja directamente con la arquitectura por eventos del `SimulationManager` y `EconomySystem` ya implementados en C++17.
