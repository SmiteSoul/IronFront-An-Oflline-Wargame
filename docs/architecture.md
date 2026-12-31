# Arquitectura de la Fundación del Motor (C++17)

## Principios de diseño

- **C++17 puro, sin dependencias externas**: solo la biblioteca estándar de C++17 y encabezados mínimos del sistema operativo aislados dentro de `engine/platform/`.
- **Monohilo por diseño**: sin hilos, mutex ni tareas en segundo plano.
- **Baja huella de memoria**: el objetivo base es < 256 MiB. La infraestructura actual opera en el orden de pocos kilobytes/pocos megabytes de RSS y evita asignaciones dinámicas dentro del ciclo principal y del logger.
- **Sin acoplamiento con Windows ni WebAssembly en la lógica central**: los encabezados públicos (`platform.hpp`) nunca exponen `<windows.h>` ni `<emscripten/emscripten.h>`.
- **Sin carpetas vacías ni sistemas especulativos**: `third_party/` no se incluye en el árbol porque no existen dependencias externas.

## Módulos

| Directorio | Responsabilidad |
|---|---|
| `engine/platform/` | Detección en tiempo de compilación (`platform_info.hpp`), interfaz neutral (`platform.hpp`) y backends separados: `platform_win32.cpp`, `platform_emscripten.cpp`, `platform_posix.cpp`. |
| `engine/core/` | Códigos de error sin asignaciones dinámicas (`error.hpp/.cpp`), estados y hooks de ciclo de vida (`lifecycle.hpp/.cpp`), y `EngineContext` para inicialización ordenada y cierre en orden inverso. |
| `engine/memory/` | Utilidad ligera de seguimiento (`allocate`, `deallocate`, `record_*`), picos de uso, límite de presupuesto (256 MiB por defecto) y consulta de memoria RSS del proceso. |
| `engine/logging/` | Niveles (`TRACE`..`FATAL`/`OFF`), salida a consola y archivo mediante buffer fijo en pila (1024 bytes). En Release (`NDEBUG`), `TRACE` y `DEBUG` se eliminan en tiempo de compilación. |
| `engine/configuration/` | Lectura/escritura de archivo plano `clave = valor` con comentarios `#`/`;`, valores predeterminados seguros y reporte detallado ante archivos ausentes o entradas inválidas. |
| `engine/time/` | Reloj monotónico basado en enteros de 64 bits (nanosegundos) para evitar pérdida de precisión, con límite superior (*clamping*) para `delta_seconds`. |
| `engine/runtime/` | `ApplicationLoop` cooperativo monohilo con `run_frame()` (compatible con `emscripten_set_main_loop_arg` en el futuro) y `main.cpp` mínimo sin contenido de juego. |
| `tests/` | Arnés de pruebas sin dependencias externas y suites para cada componente. |
| `cmake/` | Opciones compartidas de compilador y archivos *toolchain* para MinGW-w64 i686 y Emscripten. |
