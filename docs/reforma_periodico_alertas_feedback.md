# Reforma del periódico, alertas y sistema de feedback visual y auditivo

Este documento resume la reforma integral aplicada a tres subsistemas de **IRON FRONT**: el periódico mundial (*El Diario Europeo*), el centro de alertas del jugador y el sistema unificado de feedback visual y auditivo.

---

## 1. Funcionalidades implementadas

### A. Periódico (*El Diario Europeo*)
- **Criterio editorial estratégico**: prioriza declaraciones de guerra, grandes batallas, conquistas y pérdidas relevantes, caídas de capitales, tratados y rupturas diplomáticas, crisis económicas nacionales, revueltas, eventos históricos/hipotéticos y disrupciones comerciales importantes.
- **Filtrado estricto de ruido**: se suprimen obras rutinarias en provincias extranjeras (como la construcción de un cuartel), movimientos ordinarios y escaramuzas menores sin impacto estratégico.
- **Tono periodístico y trazabilidad**: se eliminaron marcadores técnicos del motor en titulares y cuerpos (`(Ejército #`, `(Batalla #`, `(cambio #`, `En el ciclo #`). Se preservan explícitamente la niebla de guerra en espionaje (`detected == true`) y la etiqueta `"HIPOTÉTICO"` en eventos políticos contrafactuales.
- **Serialización compatible**: formato binario `NEW1` v2 con lectura retrocompatible de archivos v1 dentro del contenedor `IFSAV001` v3.

### B. Sistema de alertas del jugador
- **Enfoque estricto en la nación del jugador**: las alertas operativas se generan únicamente cuando afectan directamente a la nación controlada o exigen atención (guerras en las que participa, pérdidas territoriales propias, ejércitos propios destruidos, amenazas fronterizas, escasez crítica, insolvencia fiscal, tratados comerciales suspendidos o incumplidos).
- **Tres niveles diferenciados**: **Crítica**, **Importante** e **Informativa**.
- **Agrupación y deduplicación**: deduplicación idempotente por clave hash y agrupación en el mismo día con indicador `xN` para evitar alertas repetidas.
- **Redacción diferenciada**: cuando un mismo hecho se publica en el periódico y genera alerta, ambos emplean redacción distinta (crónica histórica frente a aviso operativo con sugerencia de acción).

### C. Diccionario y gramática en español
- Nuevo módulo `engine/newspaper/news_language_es.{hpp,cpp}` con perfiles gramaticales de naciones (género, artículo, gentilicios, forma formal), contracciones (`del`/`al`), frases de fuerzas armadas y gobierno, concordancia de número, vocabulario contextual (militar, diplomático, económico, comercial, político, geográfico, edificaciones, unidades) y estructuras sintácticas variadas de forma determinista.
- Toda noticia y alerta se basa exclusivamente en datos reales emitidos por el motor, sin inventar cifras, participantes ni motivos.

### D. Sistema de feedback visual y auditivo
- Nuevo módulo `engine/runtime/feedback_system.{hpp,cpp}` (seguro para compilación sin SDL2/headless):
  - **Estados de ciclo de vida explícitos**: `SOLICITADA`, `ACEPTADA`, `EJECUTADA`, `COMPLETADA`, `RECHAZADA` y `SUSPENDIDA` (nunca se finge éxito ante una orden rechazada).
  - **Notificaciones (toasts)**: las confirmaciones se ocultan automáticamente (`3.2 s`), mientras que los errores/rechazos y avisos críticos permanecen visibles más tiempo (`7.5 s` / `10.0 s`) con causa concreta y pista de corrección.
  - **Deltas de valor (`anterior -> nuevo`)**: conectados a ajustes económicos (impuestos, racionamiento, consumo de grano/carbón/petróleo, gestión automática y prioridades de CI, política de reservas) diferenciando efectos inmediatos frente al próximo ciclo económico.
  - **Órdenes militares en el mapa**: verificación real del `core::Error` devuelto por `issue_move_order`, `issue_naval_move_to_point`, `issue_ranged_attack_army`, `issue_ranged_attack`, `issue_attack_move_order`, `append_waypoint`, `issue_air_patrol_order`, `issue_air_intercept_order` y `synchronize_armies_arrival`, tanto en clic izquierdo como en clic derecho, con pulsos visuales sobre la provincia objetivo.
  - **Historial de acciones**: registro circular de las últimas 48 interacciones accesible desde el botón `HIST`.
  - **Audio procedural SDL2**: sintetizador mono (`22050 Hz`, `AUDIO_S16LSB`, 16 señales diferenciadas) con desbloqueo tras el primer gesto del usuario, arbitraje por prioridad, enfriamiento anti-saturación, controles independientes de volumen maestro, efectos y alertas, interruptor de activación y modo silencioso (`AUDIO`).

---

## 2. Funcionalidades verificadas

- **Compilación estricta C++17 (nativa `g++`)**: los módulos nuevos y modificados (`news_language_es.cpp`, `newspaper_system.cpp`, `feedback_system.cpp`, `test_newspaper.cpp`) y el binario completo `engine_tests` compilan sin errores ni advertencias con `-std=c++17 -O2 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror`.
- **Suite `newspaper.daily_alerts_and_archive_prompt18`**: **APROBADA — 1363/1363 comprobaciones**, incluyendo:
  1. Construcción de cuartel extranjero suprimida de periódico y alertas.
  2. Declaración de guerra importante contra el jugador publicada en periódico y alerta **Crítica** (guerras extranjeras solo en periódico, sin saturar alertas).
  3. Pérdida de provincia propia con alerta **Crítica** y crónica (`TerritorialLoss`).
  4. Batalla menor extranjera sin captura suprimida de periódico y alertas.
  5. Destrucción de ejército propio con alerta **Crítica** (`ArmyDestroyed`).
  6. Crisis económica grave del jugador con periódico y alerta **Crítica/Importante**.
  7. Tratado comercial bilateral suspendido por embargo con alerta `TradeDisruption` y publicación en periódico.
  8. Conquista de capital con alerta **Crítica** y crónica (`CapitalFall`).
  9. Ausencia de marcadores técnicos crudos, niebla de guerra en espionaje, etiqueta `"HIPOTÉTICO"`, idempotencia, determinismo, compactación de archivo y persistencia binaria `NEW1` v2 / `IFSAV001` v3.
  10. Pruebas headless de `FeedbackManager`: ciclo de vida, persistencia de errores frente a expiración de confirmaciones, deltas `anterior -> nuevo`, pulsos provinciales, historial, arbitraje de prioridad sonora, enfriamiento desde `t = 0.0 s`, modo silencioso y desactivación total.
- **Resultado global de `engine_tests`**: `36/42` suites aprobadas (`118445` comprobaciones ejecutadas, `33` fallidas en suites preexistentes no modificadas).
- **Compilación WebAssembly / Emscripten**: **APROBADA** con Emscripten 7.0.5 (`-std=c++17 -O2 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror`, sin errores ni advertencias). Artefactos regenerados: `public/iron_front.js` (165 KB), `public/iron_front.wasm` (2.4 MB) y `public/iron_front.data` (1.5 MB). Versión de caché actualizada a `?v=31` en `index.html`.

---

## 3. Limitaciones pendientes

- **Pruebas preexistentes ajenas a esta reforma**: siguen fallando 6 suites anteriores sin relación con periódico, alertas ni feedback: `military.units_movement_combat_and_determinism`, `military.amphibious_transport_and_landing`, `province.ten_categories_and_building_lifecycle`, `province.chronology_morale_capitals_iso_save`, `province.operational_building_management` y `politics.historical_events_1908_1914_prompt14`.
- **Política de autoplay en navegadores**: el audio WebAudio/SDL2 requiere el primer clic o gesto del usuario para desbloquear el dispositivo sonoro.
- **Síntesis procedural**: las señales sonoras se generan mediante síntesis procedural ligera integrada en SDL2; no se incluyen archivos de audio grabados ni música ambiental.
- **Ajustes de CI en el panel de economía**: cuando cambian los porcentajes de reparto interno de sliders CI (`share_pct`) se reproduce el sonido de confirmación, aunque no se emite un toast por cada paso de arrastre para evitar saturación visual.
