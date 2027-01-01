# Toolchain cruzado a Windows x86_64 (64 bits) usando zig 0.17.
# El compilador real es zig; un wrapper (scripts/zig-cc-wrapper.py) sanea
# las banderas que zig rechaza pero que CMake/SDL2 inyectan.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

set(ZIGBIN "python3;${CMAKE_CURRENT_LIST_DIR}/../scripts/zig-cc-wrapper.py")
set(ZIGTARGET "x86_64-windows-gnu")

set(CMAKE_C_COMPILER "${ZIGBIN};cc;${ZIGTARGET}")
set(CMAKE_CXX_COMPILER "${ZIGBIN};c++;${ZIGTARGET}")
# zig ar es target-independent; CMake no acepta listas en CMAKE_AR.
set(CMAKE_AR "${CMAKE_CURRENT_LIST_DIR}/../scripts/zig-ar.sh")
set(CMAKE_RANLIB "${CMAKE_CURRENT_LIST_DIR}/../scripts/zig-ranlib.sh")

# En cruzado no se pueden probar executables; todo se compila como librería.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

# No buscar binarios de la máquina host.
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
