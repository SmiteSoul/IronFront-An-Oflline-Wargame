# 01 — Manuales Oficiales y Mecánicas Fundamentales

Recopilación técnica de las reglas y fórmulas documentadas en los manuales oficiales de *Supremacy 1914* (Bytro Help Center, *Official Game Manual* y documentación del foro oficial).

---

## 1. Flujo de partida y condición de victoria

- **Tiempo real continuo y asíncrono:** Las partidas transcurren en tiempo real durante semanas (habitualmente de 2 a 8 semanas a velocidad 1×, o comprimidas en modos 4×). Las órdenes de construcción, desplazamiento y combate continúan ejecutándose cuando el jugador está desconectado.
- **Índice de Poder (IoP / *Index of Power*):** Es la puntuación oficial que determina la victoria individual o por coalición al alcanzarse el umbral objetivo del escenario. Depende principalmente de:
  1. Número de provincias controladas.
  2. Infraestructura construida y mejorada en dichas provincias.
  3. Nivel medio de moral provincial respecto al total del mapa.
- **Cambio de día (*Day Change*):** Cada 24 horas de tiempo de juego (6 horas reales en velocidad 4×) se ejecuta el pulso maestro global que procesa:
  - Recálculo de moral provincial y comprobación de revueltas.
  - Consolidación de déficits/superávits y mantenimiento diario de edificios/tropas.
  - Resolución de misiones de espionaje e interceptación.
  - Publicación de estadísticas y bajas en el periódico mundial (*Daily European*).

---

## 2. Sistema de recursos, dinero y déficits

Los manuales oficiales estructuran el sostenimiento nacional en **tres grandes grupos** (seis materias primas más el dinero):

| Grupo | Recursos | Usos principales |
| :--- | :--- | :--- |
| **Alimentos** | Grano (*Grain*) y Pescado (*Fish*) | Sustento diario de provincias y tropas; mantenimiento de cuarteles. |
| **Materiales** | Hierro (*Iron*) y Madera (*Wood*) | Construcción de infraestructura (fortalezas, talleres, ferrocarriles, puertos) y unidades terrestres/navales. |
| **Energía** | Carbón (*Coal*), Petróleo (*Oil*) y Gas (*Gas*) | Funcionamiento de ferrocarriles (carbón), vehículos/aviación/flota (petróleo) y fábricas. |
| **Tesorería** | Dinero (*Silver / Cash*) | Mantenimiento diario de edificios (ej. Oficinas de Reclutamiento), compra de espías y comercio en el mercado. |

### Reglas de mantenimiento y escasez
- Cada tropa y cada edificio de mantenimiento activo consumen recursos por día de juego.
- **Penalización por déficit:** Si las existencias globales de un recurso caen a cero o en negativo sin compensación comercial en el mercado, todas las provincias y unidades dependientes sufren pérdidas severas de moral (especialmente grave con falta de grano/pescado o petróleo) y las unidades pueden perder velocidad o puntos de salud.
- **Control por deslizadores (*Resource Sliders*):** El jugador puede redistribuir la demanda interna entre recursos pares dentro de un mismo grupo (por ejemplo, priorizar consumo de pescado sobre grano o carbón sobre petróleo según el mercado).

---

## 3. Moral provincial, producción y rebeliones

La moral de cada provincia (escala `0 %` a `100 %`) es el multiplicador económico central del juego:

1. **Impacto productivo y constructivo:**
   - A **100 % de moral**, la provincia genera el **100 %** de su producción base (referencia estándar clásica: ~`3.150` unidades/día en provincia simple y ~`6.300` en provincia doble) y alcanza hasta el **110 %** de velocidad de construcción/reclutamiento.
   - A **0 % de moral**, el rendimiento económico y constructivo cae hasta un suelo del **20 %**.
2. **Moral objetivo (*Target Morale*):** En cada cambio de día la moral tiende progresivamente hacia un equilibrio determinado por:
   - **Distancia a la capital:** Penalización creciente por lejanía geográfica respecto a la capital propia (hasta alrededor de **-35 %** en los extremos de mapas estándar).
   - **Vecindad:** Influencia positiva o negativa de la moral de provincias limítrofes.
   - **Infraestructura:** Ferrocarriles, puertos y fábricas elevan la moral objetivo y su recuperación diaria.
   - **Guerras abiertas y déficits:** Cada guerra declarada o escasez de recursos penaliza la moral objetivo global.
   - **Pérdida de capital:** Si la capital cae en manos enemigas, todo el país sufre una caída instantánea de moral (aprox. **-20 %**), mientras que capturar una capital enemiga otorga un bono inmediato a las provincias propias.
3. **Umbral de rebelión (< 30 % – 33 %):**
   - Las provincias recién conquistadas parten con moral crítica (~25 %) y requieren guarnición militar para suprimir el riesgo de revuelta.
   - Por debajo de ~30 % de moral en el cambio de día existe probabilidad directa de rebelión: la revuelta destruye edificios, daña/elimina la guarnición insuficiente o provoca la **deserción completa de la provincia** hacia otro país vecino o de origen.

---

## 4. Calendario oficial de infraestructura y edificios

Tras las actualizaciones modernas de equilibrio oficial, los desbloqueos por día de partida y funciones clave quedan fijados así:

| Edificio | Día de desbloqueo | Función oficial y efecto clave |
| :--- | :--- | :--- |
| **Oficina de Reclutamiento** | **Día 1** | Activa la generación automática continua de infantería en la provincia; tiene coste mínimo diario de dinero salvo que se desactive. |
| **Cuartel (*Barracks*)** | **Día 1** | Acelera drásticamente el reclutamiento de infantería, pero impone un alto consumo diario de alimentos (grano). |
| **Taller (*Workshop*)** | **Día 1** | Prerrequisito obligatorio (niveles 1 y 2) para construir fábricas y desbloquear unidades mecanizadas tempranas (coches blindados) y caballería. |
| **Fortaleza (*Fortress*)** | **Día 1+** | Niveles 1 a 5; reduce el daño recibido por las tropas guarnecidas y desde **Nivel 2** oculta el tamaño exacto de la guarnición al enemigo. |
| **Puerto (*Harbor*)** | **Día 2** | Aumenta la producción de recursos de la provincia costera, reduce a la mitad el tiempo de embarque/desembarque y habilita construcción naval junto con fábrica. |
| **Ferrocarril (*Railroad*)** | **Día 3** | Eleva la producción provincial en **+33 %**, mejora la moral y multiplica la velocidad de tránsito terrestre; consume **500 carbón/día**. Requisito para mover/construir cañones ferroviarios. |
| **Fábrica (*Factory*)** | **Día 6** (N1), **Día 8** (N2), **Día 10** (N3), **Día 12** (N4) | Núcleo industrial que aumenta recursos/moral y habilita artillería, tanques, buques pesados, aviación y cañones ferroviarios según nivel. |
| **Aeródromo (*Aerodrome*)** | **Día 8** | Indispensable para desplegar, repostar y reparar cazas y bombarderos dentro de su radio operativo. |

---

## 5. Mecánicas matemáticas de combate y movimiento

### 5.1 Resolución por *ticks* y factor aleatorio
- El combate cuerpo a cuerpo y de bombardeo se resuelve por **pulsos discretos (*ticks*)**: cada **1 hora** en partidas normales (cada **15 minutos** en velocidad 4×).
- Los intercambios incorporan una variación aleatoria acotada (hasta **±10 %** respecto al valor teórico) y utilizan valores diferenciados de **Ataque** (quien asalta) frente a **Defensa** (quien mantiene posición).

### 5.2 Escalado por PS (Salud) y diferencia Orgánica vs. Mecanizada
- **Unidades orgánicas** (infantería, caballería): su fuerza de combate es directamente proporcional a su salud restante (una unidad al 50 % de PS inflige aproximadamente la mitad de daño).
- **Unidades mecanizadas** (coches blindados, artillería, tanques, buques, aviones): mantienen valores fijos de potencia hasta umbrales críticos, si bien el estado actual de daño también modula la capacidad operativa en las reglas modernas.
- **Penalización de marcha por daño:** Por debajo del **80 % de salud**, las tropas sufren reducción progresiva de velocidad de desplazamiento.

### 5.3 Eficiencia de pila — Regla **20 / 50**
Para evitar "ejércitos únicos invencibles", el motor ordena las unidades de una pila de mayor a menor potencia:
1. **Unidades 1 a 20:** Combaten al **100 %** de su fuerza nominal.
2. **Unidades 21 a 50:** Su aportación ofensiva/defensiva decrece linealmente desde el 100 % hasta **0 %**.
3. **Más de 50 unidades:** Aportan **0 % de daño adicional** en combate, aunque sus puntos de vida siguen actuando como reserva (*meatshield*) sobre la que se reparte el daño entrante.

### 5.4 Reducción de daño en Fortalezas (Niveles 1–5)
Una fortaleza en buen estado absorbe la mayor parte del daño dirigido a las tropas defensoras:

| Nivel de Fortaleza | Reducción aproximada (al 100 % de integridad) | Propiedad adicional |
| :---: | :--- | :--- |
| **Nivel 1** | ~50 % – 67 % (según parche/unidad atacante) | Bloqueo inicial económico |
| **Nivel 2** | ~80 % | **Oculta composición y número de tropas** |
| **Nivel 3** | ~86 % | Resistencia media sostenida a artillería |
| **Nivel 4** | ~89 % | Bastión estratégico de frente |
| **Nivel 5** | ~90 % – 91 % | Máxima fortificación; exige asedio prolongado o bombas |

- Al recibir bombardeo o asalto, primero cae la integridad del nivel actual; al llegar a 0 PS desciende al nivel inmediatamente inferior (de N5 a N4, no desaparece de golpe).

### 5.5 Marcha forzada y desembarco anfibio
- **Marcha forzada:** Aumenta la velocidad al **150 %** (+50 %), a costa de una pérdida constante de salud en cada *tick* horario mientras permanezca activa.
- **Embarque / Desembarco:** Base de **3 horas** en costa abierta (**1,5 horas** con Puerto). Mientras las unidades terrestres están embarcadas o en proceso de desembarco sufren una **penalización aproximada del 70 % tanto en salud efectiva como en daño**, quedando expuestas a destrucción masiva.

---

## 6. Sistema oficial de espionaje

El espionaje opera por provincias mediante cuatro tipos de agentes contratados con dinero:
1. **Espía de Inteligencia:** Revela fuerzas locales, construcciones en curso, intercepción parcial de mensajes privados/diplomáticos y órdenes cercanas al cambio de día.
2. **Espía de Sabotaje Económico:** Destruye/roba dinero, drena existencias de recursos locales o genera escasez que repercute en caída de moral provincial.
3. **Espía de Sabotaje Militar:** Daña infraestructuras (fábricas, fortalezas, aeródromos, ferrocarriles) o retrasa colas de producción.
4. **Contraespionaje (Defensa Nacional):** Desplegado en provincias propias clave (especialmente doble recurso o centros industriales) para capturar y neutralizar agentes enemigos.
