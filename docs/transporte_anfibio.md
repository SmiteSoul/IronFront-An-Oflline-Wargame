# Transporte y Desembarco Anfibio — IRON FRONT

## 1. Arquitectura general

El subsistema de transporte y desembarco anfibio amplía `engine::military::MilitarySystem` sin introducir lógica en JavaScript/React, sin hilos adicionales y manteniendo compatibilidad completa con Windows 7 SP1 x86 (32 bits, sin SSE2 obligatorio, 64 MB VRAM) y WebAssembly monohilo.

### Fuente única de verdad (sin duplicación)
- Mientras una unidad terrestre se encuentra embarcada, sus grupos `UnitGroup` se **extraen** de `Army::units` en tierra y se almacenan exclusivamente dentro de `Army::embarked_forces` (`EmbarkedForce`) de la flota de transporte.
- Si embarca la fuerza completa, el registro terrestre pasa temporalmente a `OperationalState::Destroyed` con `AmphibiousState::Embarked` y `linked_transport_id` apuntando a la flota. De este modo, no aparece en `armies_in_province()` ni `armies_of_nation()` ni se duplica en cálculos de fuerza o mantenimiento.
- El mantenimiento económico diario (`nation_upkeep()`) suma explícitamente las tropas embarcadas en todas las flotas activas, evitando que los costes desaparezcan durante el tránsito marítimo.
- Al desembarcar la totalidad de una fuerza embarcada cuyo identificador original sigue libre, dicho identificador estable se reactiva en tierra conservando nombre, moral, organización, experiencia, suministro, propietario y salud.

## 2. Estados explícitos (`AmphibiousState`)

| Estado | Etiqueta en español | Significado |
| --- | --- | --- |
| `None` | Ninguna | Fuerza sin operación anfibia en curso. |
| `PreparingEmbark` | Preparando embarque | Tiempo de carga en costa programado mediante evento discreto. |
| `Embarked` | Embarcada | Fuerza alojada exclusivamente a bordo de un transporte. |
| `PreparingLanding` | Preparando desembarco | Fase previa al desembarco (reservada para extensiones). |
| `Landing` | Desembarcando | Flota inmovilizada en costa transfiriendo tropas (vulnerable a ataques). |
| `Interrupted` | Desembarco interrumpido | Operación cancelada o interrumpida; las tropas nunca se pierden ni quedan bloqueadas. |
| `Completed` | Desembarco completado | Fuerza restaurada correctamente en tierra. |

## 3. Eventos discretos

Se utilizan dos eventos adicionales dentro de `SimulationScheduler` (sin lógica por fotograma):
- `kMilitaryEmbarkCompleteEvent` (`CustomStart + 14U`): finaliza la carga y ejecuta la transferencia tierra → buque.
- `kMilitaryDisembarkCompleteEvent` (`CustomStart + 15U`): finaliza la descarga, restaura el ejército terrestre y resuelve ocupación o asalto anfibio.

## 4. Valores configurables basados en datos

### Capacidades y pesos de carga (`UnitDefinition`)
- **Transporte naval (`Transport`)**: `transport_capacity = 8`. Resto de unidades: `0`.
- **Pesos terrestres (`cargo_weight`)**:
  - Infantería: `1`
  - Caballería: `2`
  - Artillería: `2`
  - Vehículos blindados: `2`
  - Tanques: `4`
  - Navales y aéreas: `0` (no embarcable).

### Modificadores anfibios (`MilitaryConfig`)
| Parámetro | Valor por defecto | Justificación |
| --- | --- | --- |
| `embark_time_seconds` | `1800` (30 min) | Representa carga ordenada en puerto o costa amiga. |
| `disembark_time_seconds` | `10800` (3 h) | Tiempo necesario para bajar tropas y equipo en playa. |
| `hostile_landing_extra_time_pct` | `+50 %` | Desembarco bajo fuego o en costa enemiga tarda 4,5 h. |
| `landing_defender_vulnerability_pct` | `+35 %` | Buques inmovilizados en playa sufren daño adicional. |
| `landing_attacker_power_pct` | `75 %` | Penalización ofensiva inicial en asalto anfibio contra costa defendida. |
| `sinking_cargo_loss_pct` | `75 %` | Pérdidas severas si se hunde el transporte con tropas a bordo. |
| `sinking_morale_penalty` | `30` | Impacto moral a supervivientes rescatados en costa. |
| `embark_damage_spill_pct` | `25 %` | Porción del daño al casco que alcanza a la carga embarcada. |

## 5. Integridad y casos límite

- **Capacidad**: se rechaza cualquier embarque si el peso requerido supera `transport_capacity_total - cargo_used`.
- **División y fusión naval**:
  - `split_army` impide separar transportes si la capacidad restante cayese por debajo de la carga embarcada.
  - `merge_armies` transfiere `embarked_forces` de la flota absorbida a la receptora verificando la capacidad combinada.
- **Movimiento**: las tropas embarcadas o en preparación de embarque no pueden recibir órdenes terrestres; una flota en `Landing` debe cancelar el desembarco antes de zarpar.
- **Hundimiento**: si un transporte muere en combate, bombardeo o disolución, se calculan bajas de carga (`sinking_cargo_loss_pct`). Solo hay supervivientes en tierra si la posición es una provincia costera válida y el porcentaje de bajas es `< 100 %`.
- **Serialización**: `capture_transport_snapshots()` y `restore_transport_snapshots()` preservan íntegramente `embarked_forces` y `amphibious_state`, integrándose además en `compute_checksum()`.

## 6. Interfaz pixel art en español

- Dentro del panel **MIL** se incorporó la pestaña **`ANF`** con:
  - Selector de ejército/flota (`<`, `>`, `SIG.FLOTA`).
  - Indicador numérico y barra de capacidad (`CAPACIDAD: X / Y`).
  - Lista de fuerzas y tipos de unidades embarcadas con moral, experiencia, HP y peso.
  - Estado anfibio actual y ETA restante en horas mundiales.
  - Botones **`EMB.TOD`**, **`EMB.1`**, **`DES.TOD`**, **`DES.1`**, **`ORD.NAV`** y **`CANC.ANF`**.
- En el mapa, las flotas con tropas embarcadas muestran una **barra de cubierta verde** (o **ámbar** durante el desembarco) y la etiqueta `N+M` (`buques+tropas`) para distinguirse al instante de los transportes vacíos.
- La pestaña **`BAT`** señala los asaltos con `[ANF]` y muestra `EMB:X` cuando existen bajas en tropas embarcadas.

## 7. Limitaciones conocidas

- No se modelan puertos con niveles de infraestructura, lanchas de desembarco ni escoltas automáticas por IA (fuera del alcance de la fase 6.1).
- En caso de ataque naval durante un desembarco, el daño y vulnerabilidad se aplican sobre la flota completa que transporta la carga; no existe aún desglose individual por buque dentro de una misma flota.
- El guardado en disco definitivo (`SaveGame`) no forma parte de esta fase; únicamente se dejan listas las instantáneas serializables (`MilitaryTransportSnapshot`).
