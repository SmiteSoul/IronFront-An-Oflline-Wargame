# 03 — Estrategia Militar, Expansión, Defensa y Logística

Doctrina táctica consolidada a partir de guías de jugadores experimentados, simuladores de combate (`dxcalc`) y análisis de mecánicas terrestres, navales, aéreas y logísticas.

---

## 1. Catálogo táctico de unidades (roles reales)

### 1.1 Fuerzas terrestres
| Unidad | Tipo | Rol doctrinal principal | Fortalezas / Cuidados |
| :--- | :--- | :--- | :--- |
| **Infantería** | Orgánica | Escudo de absorción (*meatshield*), ocupación, guarnición anti-revueltas. | Barata y abundante; su potencia escala directamente con su salud restante. No asaltar fortalezas a cuerpo limpio. |
| **Caballería** | Orgánica | Ofensiva rápida, flanqueo temprano y toma de provincias vacías. | Daño ofensivo muy superior al defensivo; ideal en oleadas iniciales combinada con infantería, débil en defensa estática. |
| **Coche Blindado** | Mecanizada | Reconocimiento temprano, defensa rápida y contención fronteriza. | Alta velocidad y buena defensa contra infantería temprana; rendimiento ofensivo modesto. Excelente escolta antinfantería de inicio. |
| **Artillería** | Mecanizada | Columna vertebral de asedio y desgaste sin recibir contraataque. | Alcance medio; demuele fortalezas y ablanda pilas enemigas sin bajas si va protegida por una vanguardia de infantería. |
| **Tanque / Tanque Pesado** | Mecanizada | Ruptura acorazada de líneas fortificadas y duelo directo tardío. | Reserva masiva de PS y gran daño tanto en ataque como en defensa; caro en hierro/petróleo. Decide las guerras móviles tardías. |
| **Cañón Ferroviario** | Mecanizada | Artillería pesada estratégica y batería costera de largo alcance. | Máximo alcance terrestre del mapa; castiga desembarcos y fortalezas a gran distancia. Lento, solo transita por ferrocarril y vulnerable si queda aislado frente a bombarderos o tanques rápidos. |

### 1.2 Fuerzas navales y aéreas
- **Submarino:** Unidad furtiva invisible (salvo combate directo, mapa compartido o detección). Ideal como explorador avanzado de océanos y cazador de convoyes de transporte sin escolta o buques capitales aislados.
- **Crucero Ligero:** Escolta rápida, bombardeo costero ágil y **defensa antiaérea naval principal** de una flota. Indispensable junto a acorazados y convoyes para castigar patrullas de bombarderos enemigos.
- **Acorazado (*Battleship*):** Rey del dominio costero y duelo naval; arrasa fortalezas y ciudades costeras fuera del alcance de la artillería estándar. Vulnerable sin escolta submarina/crucero si queda expuesto a submarinos o bombarderos masivos.
- **Caza (*Fighter*):** Control del espacio aéreo, exploración mediante patrulla y destrucción de bombarderos enemigos en tránsito o patrulla.
- **Bombardero (*Bomber*):** Golpe estratégico sobre pilas en campo abierto, flotas de desembarco sin cruceros e infraestructura interna tras las líneas.

---

## 2. Principios de combate terrestre y optimización de pilas

1. **Regla de armas combinadas bajo el límite 20/50:**
   - Mezclar infantería suficiente delante o dentro de la pila para absorber el daño entrante sin sacrificar piezas pesadas (artillería, tanques).
   - Evitar que 60+ unidades de infantería luchen apiladas sin sentido cuando es más eficaz operar con **dos o tres pilas coordinadas de 20–35 unidades** sincronizadas al mismo objetivo, manteniendo el máximo potencial ofensivo de artillería/tanques dentro del grupo de las 20 unidades activas.
2. **Simulación previa en campañas decisivas:**
   - Antes de comprometer divisiones enteras contra una fortaleza Nivel 2+, calcular las bajas estimadas por *tick* horario considerando terreno, nivel intacto de fortificación y distribución de PS (referencia comunitaria: `dxcalc.com/s1914`).
3. **La táctica *Flower* (estado histórico actual):**
   - **Origen:** Dividir un gran ejército en decenas de micro-pilas de 1 unidad dispuestas en abanico alrededor de un nodo para explotar el redondeo/eficiencia por pila o interceptar múltiples rutas simultáneamente.
   - **Por qué hoy es obsoleta / contraproducente:** Los parches modernos de equilibrio ajustaron las fórmulas de factor de tamaño y daño por PS de modo que el fraccionamiento extremo pierde potencia real y permite a pilas enemigas concentradas o patrullas aéreas aniquilar cada pétalo por separado sin resistencia sostenida. Se mantiene solo el micro-control táctico puntual de interceptación o bloqueo de carreteras, nunca el abuso antiguo de flores masivas.

---

## 3. Tácticas de expansión

- **Guerra secuencial, nunca simultánea:** Liquidar un frente completo (preferiblemente una nación IA vecina o un rival debilitado por otra guerra) antes de abrir el siguiente.
- **Eje de doble recurso primero:** Trazar las rutas de invasión priorizando la captura de provincias dobles de hierro, madera, carbón o grano de las naciones fronterizas antes que provincias simples periféricas.
- **Sincronización con cambio de día:** Limpiar la periferia y capturar la capital rival justo antes del cambio de día para estabilizar de inmediato la moral de la nueva región conquistada.
- **Ruptura móvil tardía (*Blitz* acorazado):** Cuando el enemigo fía su defensa a líneas estáticas de artillería y cañones ferroviarios, concentrar tanques pesados con cobertura de cazas/bombarderos para rodear o arrollar las baterías antes de que puedan replegarse.

---

## 4. Tácticas de defensa y contrainsurgencia

1. **Defensa en profundidad con Fortalezas Nivel 2+:**
   - Construir al menos **Nivel 2** en los cuellos de botella frente a jugadores humanos: además de ~80 % de mitigación de daño, **oculta el número real de defensores**, obligando al enemigo a atacar a ciegas o gastar espías.
   - Mantener **guarnición mínima** en provincias recién conquistadas (infantería herida sirve perfectamente como policía interna mientras las unidades sanas avanzan al frente) hasta superar el **35 % de moral**.
2. **Defensa de costas — La trampa del desembarco:**
   - Nunca salir a alta mar con infantería a interceptar transportes salvo superioridad naval clara.
   - **Táctica óptima:** Dejar que el invasor inicie el desembarco en la playa mientras sufre el **-70 % en salud y ataque** durante la ventana de 1,5–3 horas, manteniendo infantería/coches blindados dentro de fortaleza costera y artillería/cañones ferroviarios batiendo desde la segunda línea.
3. **Uso disciplinado de la Marcha Forzada:**
   - Reservarla exclusivamente para emergencias reales: llegar 1–2 horas antes a defender una capital o fortaleza vacía, cerrar una brecha crítica o capturar una provincia desguarnecida antes del cambio de día. Desactivarla en cuanto deje de ser imprescindible para no desangrar la salud del ejército.

---

## 5. Doctrina aérea y logística operativa

1. **Patrulla aérea (*Patrol*) frente a Ataque Directo (*Attack*):**
   - **Patrulla (regla general superior):** Crea un círculo operativo permanente donde los aviones atacan automáticamente **cada 15 minutos** a cualquier unidad enemiga dentro del área. Produce daño progresivo controlable, permite retirar el escuadrón si aparece defensa antiaérea severa (cruceros o cazas) y destruye de forma implacable convoyes navales en tránsito o desembarco sin necesidad de microgestión continua.
   - **Ataque directo:** Útil únicamente para asestar un golpe puntual de ráfaga a una pila herida que está a punto de escapar del alcance; obliga al bombardero a volver al aeródromo tras cada pasada y lo expone a mayor riesgo de fuego defensivo completo en cada salida.
2. **Salto de aeródromos (*Leapfrogging*):**
   - Como el alcance operativo depende del círculo alrededor del aeródromo base, todo avance continental o defensa marítima requiere construir aeródromos avanzados en la segunda línea recién consolidada para proyectar la cobertura de cazas y bombarderos sin huecos.
3. **Ejes logísticos ferroviarios y navales:**
   - Conectar mediante ferrocarril continuo la retaguardia industrial (donde se producen artillería y tanques lentos) con los centros de distribución cercanos al frente multiplica la cadencia real de refuerzos.
   - Ningún convoy oceánico debe cruzar sin **exploración previa de submarinos/aviones** y **escolta de cruceros ligeros** (defensa AA) o acorazados.
