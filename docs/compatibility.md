# Compatibilidad y Limitaciones Conocidas (Windows 7 SP1 x86)

## Decisiones para Windows 7 SP1 de 32 bits

1. **Superficie Win32 fijada a `0x0601`**:
   - `_WIN32_WINNT=0x0601` y `WINVER=0x0601` excluyen APIs exclusivas de Windows 8, 10 u 11.
   - El reloj usa `QueryPerformanceCounter`/`QueryPerformanceFrequency` con respaldo en `GetTickCount64()` (disponible desde Windows Vista/7).
   - La consulta de memoria del proceso usa `GetProcessMemoryInfo()` con `PSAPI_VERSION=1` enlazando `psapi.lib`.
2. **Sin requerir SSE2/AVX**:
   - En MSVC 32-bit se fuerza `/arch:IA32`.
   - En GCC/MinGW-w64 32-bit se fuerza `-march=i686 -mno-sse -mno-sse2 -mno-avx -mfpmath=387`.
   - Advertencia: las bibliotecas precompiladas de terceros o algunos toolchains modernos de MSVC/MinGW pueden haber sido compilados internamente con SSE2. Para equipos sin SSE2 real, debe verificarse también el runtime C/C++ del toolchain elegido.
3. **Resolución del temporizador en Windows 7**:
   - No se llama a `timeBeginPeriod(1)` globalmente para evitar elevar las interrupciones del kernel y el consumo de CPU en equipos mononúcleo.
   - Por tanto, `Sleep(16)` en Windows 7 puede despertar cada ~15.6 ms (valor típico del temporizador del sistema).
4. **C++ Redistributable / DLLs de MinGW**:
   - En MSVC se habilita `ENGINE_STATIC_RUNTIME=ON` (`/MT` / `/MTd`) para reducir dependencias de `vcruntime*.dll` y `msvcp*.dll`.
   - Visual Studio 2019 (v142) / algunas versiones de VS 2022 siguen permitiendo ejecutar binarios en Windows 7 SP1 con `/MT`, pero versiones muy recientes de MSVC o Windows SDK pueden dejar de soportar Windows 7. Compruebe la matriz de soporte de su versión exacta de Visual Studio/MSVC y el parche KB2999226 si usa UCRT dinámico.
   - En MinGW-w64, prefiera una distribución con runtime `MSVCRT` y modelo de hilos `win32` (en lugar de `UCRT` / `posix`) para evitar dependencias adicionales en instalaciones antiguas de Windows 7 SP1.
5. **E/S de archivos**:
   - Se utiliza `<cstdio>` en lugar de `<filesystem>` para evitar mayor tamaño de binario, más asignaciones dinámicas y posibles incompatibilidades de bibliotecas en toolchains antiguos.
   - Las rutas en `std::fopen()` en Windows usan codificación ANSI del sistema en esta base mínima. Si en el futuro se requieren rutas Unicode arbitrarias en Windows, la capa `platform` deberá añadir un helper UTF-8 -> UTF-16 (`_wfopen`).

## WebAssembly (Emscripten)

- El backend `platform_emscripten.cpp` no ha sido compilado ni probado en este entorno.
- `sleep_milliseconds()` es un *no-op* intencional porque los navegadores no permiten bloquear el hilo principal.
- `get_process_memory_bytes()` devuelve `0` en WebAssembly por no existir una métrica RSS portable estándar.
