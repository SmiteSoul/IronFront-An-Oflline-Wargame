cmake_minimum_required(VERSION 3.16)

project(engine_foundation LANGUAGES CXX)

# Strict C++17 without compiler-specific extensions.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(ENGINE_BUILD_TESTS "Build the engine foundation unit tests" ON)
option(ENGINE_BUILD_SDL_APP "Build the SDL2 graphical target (iron_front)" ON)
option(ENGINE_STATIC_RUNTIME "Link the C/C++ runtime statically on Windows to simplify Win7 deployment" ON)
option(ENGINE_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
set(ENGINE_ENABLE_VERBOSE_LOGS "AUTO" CACHE STRING "Enable TRACE/DEBUG logs (AUTO, ON, OFF)")
set_property(CACHE ENGINE_ENABLE_VERBOSE_LOGS PROPERTY STRINGS AUTO ON OFF)

include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/compiler-options.cmake)

# Select exactly one OS backend at configure time.
if(EMSCRIPTEN)
    set(ENGINE_PLATFORM_SOURCE engine/platform/platform_emscripten.cpp)
    set(ENGINE_PLATFORM_LABEL "Emscripten / WebAssembly")
elseif(WIN32)
    set(ENGINE_PLATFORM_SOURCE engine/platform/platform_win32.cpp)
    set(ENGINE_PLATFORM_LABEL "Win32 (Windows 7 SP1 target)")
else()
    set(ENGINE_PLATFORM_SOURCE engine/platform/platform_posix.cpp)
    set(ENGINE_PLATFORM_LABEL "POSIX (Linux development backend)")
endif()

message(STATUS "Engine platform backend: ${ENGINE_PLATFORM_LABEL}")

add_library(engine_core STATIC
    engine/core/error.cpp
    engine/core/lifecycle.cpp
    engine/core/engine_context.cpp
    ${ENGINE_PLATFORM_SOURCE}
    engine/memory/memory_tracker.cpp
    engine/logging/logger.cpp
    engine/configuration/config.cpp
    engine/time/clock.cpp
    engine/runtime/app_loop.cpp
)

target_include_directories(engine_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
engine_apply_compiler_options(engine_core)

if(ENGINE_ENABLE_VERBOSE_LOGS STREQUAL "ON")
    target_compile_definitions(engine_core PUBLIC ENGINE_ENABLE_VERBOSE_LOGS=1)
elseif(ENGINE_ENABLE_VERBOSE_LOGS STREQUAL "OFF")
    target_compile_definitions(engine_core PUBLIC ENGINE_ENABLE_VERBOSE_LOGS=0)
endif()

if(WIN32 AND NOT EMSCRIPTEN)
    # Lock API surface strictly to Windows 7 SP1 (0x0601).
    target_compile_definitions(engine_core PUBLIC
        _WIN32_WINNT=0x0601
        WINVER=0x0601
        PSAPI_VERSION=1
        WIN32_LEAN_AND_MEAN
        NOMINMAX
    )
    # psapi provides GetProcessMemoryInfo on Windows 7 SP1.
    target_link_libraries(engine_core PUBLIC psapi)
endif()

# Minimal native foundation executable (produces engine_app.exe on Windows).
add_executable(engine_app
    engine/runtime/main.cpp
)
target_link_libraries(engine_app PRIVATE engine_core)
engine_apply_compiler_options(engine_app)

if(WIN32 AND NOT EMSCRIPTEN)
    # GUI subsystem + runtime statico: exe autocontenente para Windows 7.
    target_link_options(engine_app PRIVATE
        "-static"
        "-Wl,--subsystem,windows"
    )
endif()

if(EMSCRIPTEN)
    # Single-threaded is the default in Emscripten when -pthread is not enabled.
    target_link_options(engine_app PRIVATE
        "-sENVIRONMENT=web"
    )
endif()

# Graphical C++17 + SDL2 target (produces iron_front.js + iron_front.wasm on Emscripten,
# or iron_front.exe natively on Windows x86 when SDL2 is available).
if(ENGINE_BUILD_SDL_APP)
    add_executable(iron_front
        engine/graphics/camera2d.cpp
        engine/graphics/resource_manager.cpp
        engine/graphics/texture_atlas.cpp
        engine/graphics/pixel_renderer.cpp
        engine/graphics/test_sprites.cpp
        engine/world/rng_noise.cpp
        engine/world/world_generator.cpp
        engine/geo/geo_binary.cpp
        engine/geo/geo_projector.cpp
        engine/geo/geo_scale.cpp
        engine/geo/geo_economy_bridge.cpp
        engine/geo/scenario_save.cpp
        engine/simulation/world_clock.cpp
        engine/simulation/event_queue.cpp
        engine/simulation/simulation_scheduler.cpp
        engine/simulation/simulation_manager.cpp
        engine/localization/localization.cpp
        engine/economy/economy_system.cpp
        engine/economy/world_market.cpp
        engine/military/military_data.cpp
        engine/military/generals_data.cpp
        engine/military/naval_graph.cpp
        engine/military/military_system.cpp
        engine/ai/doctrine_manager.cpp
        engine/ai/diplomacy_system.cpp
        engine/ai/intelligence_system.cpp
        engine/ai/ai_components.cpp
        engine/ai/ai_manager.cpp
        engine/politics/historical_politics_system.cpp
        engine/victory/coalition_victory_system.cpp
        engine/newspaper/news_language_es.cpp
        engine/newspaper/newspaper_system.cpp
        engine/province/province_manager.cpp
        engine/province/iso_city_renderer.cpp
        engine/runtime/feedback_system.cpp
        engine/runtime/tooltip_system.cpp
        engine/runtime/economy_ui.cpp
        engine/runtime/help_ui.cpp
        engine/runtime/market_ui.cpp
        engine/runtime/newspaper_ui.cpp
        engine/runtime/province_ui.cpp
        engine/runtime/diplomacy_ui.cpp
        engine/runtime/coalitions_ui.cpp
        engine/runtime/intel_ui.cpp
        engine/runtime/army_ui.cpp
        engine/runtime/combat_ui.cpp
        engine/runtime/generals_ui.cpp
        engine/runtime/quick_build_ui.cpp
        engine/runtime/iron_front_main.cpp
    )
    target_link_libraries(iron_front PRIVATE engine_core)
    target_compile_definitions(iron_front PRIVATE ENGINE_HAS_SDL2=1)
    engine_apply_compiler_options(iron_front)

    if(EMSCRIPTEN)
        target_compile_options(iron_front PRIVATE "-sUSE_SDL=2")
        target_link_options(iron_front PRIVATE
            "-sUSE_SDL=2"
            "-sINITIAL_MEMORY=33554432"
            "-sALLOW_MEMORY_GROWTH=1"
            "-sMAXIMUM_MEMORY=268435456"
            "-sENVIRONMENT=web"
            "-lidbfs.js"
            "-sEXPORTED_RUNTIME_METHODS=FS,IDBFS"
            "--preload-file" "${CMAKE_CURRENT_SOURCE_DIR}/data/europa_1908.ifgeo@/data/europa_1908.ifgeo"
            "--preload-file" "${CMAKE_CURRENT_SOURCE_DIR}/data/germany.ifgeo@/data/germany.ifgeo"
            "--preload-file" "${CMAKE_CURRENT_SOURCE_DIR}/data/doctrina_iron_front.json@/data/doctrina_iron_front.json"
        )
        set_target_properties(iron_front PROPERTIES SUFFIX ".js")
    else()
        find_package(SDL2 REQUIRED)
        target_link_libraries(iron_front PRIVATE SDL2::SDL2)
        if(TARGET SDL2::SDL2main)
            target_link_libraries(iron_front PRIVATE SDL2::SDL2main)
        endif()
        # GUI subsystem + runtime estatico: exe autocontenente para Windows 7.
        # -static evita dependencias de runtime; --subsystem,windows marca GUI.
        target_link_options(iron_front PRIVATE
            "-static"
            "-Wl,--subsystem,windows"
        )
        add_custom_command(TARGET iron_front POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:iron_front>/data"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/data/europa_1908.ifgeo"
                "$<TARGET_FILE_DIR:iron_front>/data/europa_1908.ifgeo"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/data/germany.ifgeo"
                "$<TARGET_FILE_DIR:iron_front>/data/germany.ifgeo"
            COMMENT "Copiando paquetes geográficos sin conexión data/europa_1908.ifgeo y data/germany.ifgeo"
        )
    endif()
endif()

if(ENGINE_BUILD_TESTS)
    add_executable(engine_tests
        engine/graphics/camera2d.cpp
        engine/world/rng_noise.cpp
        engine/world/world_generator.cpp
        engine/geo/geo_binary.cpp
        engine/geo/geo_projector.cpp
        engine/geo/geo_scale.cpp
        engine/geo/geo_economy_bridge.cpp
        engine/geo/scenario_save.cpp
        engine/simulation/world_clock.cpp
        engine/simulation/event_queue.cpp
        engine/simulation/simulation_scheduler.cpp
        engine/simulation/simulation_manager.cpp
        engine/localization/localization.cpp
        engine/economy/economy_system.cpp
        engine/economy/world_market.cpp
        engine/military/military_data.cpp
        engine/military/generals_data.cpp
        engine/military/naval_graph.cpp
        engine/military/military_system.cpp
        engine/ai/doctrine_manager.cpp
        engine/ai/diplomacy_system.cpp
        engine/ai/intelligence_system.cpp
        engine/ai/ai_components.cpp
        engine/ai/ai_manager.cpp
        engine/politics/historical_politics_system.cpp
        engine/victory/coalition_victory_system.cpp
        engine/newspaper/news_language_es.cpp
        engine/newspaper/newspaper_system.cpp
        engine/province/province_manager.cpp
        engine/province/iso_city_renderer.cpp
        engine/runtime/feedback_system.cpp
        tests/test_main.cpp
        tests/test_core.cpp
        tests/test_platform.cpp
        tests/test_memory.cpp
        tests/test_logging.cpp
        tests/test_configuration.cpp
        tests/test_time_and_loop.cpp
        tests/test_graphics.cpp
        tests/test_world.cpp
        tests/test_simulation.cpp
        tests/test_economy.cpp
        tests/test_market.cpp
        tests/test_geo.cpp
        tests/test_military.cpp
        tests/test_ai.cpp
        tests/test_province.cpp
        tests/test_persistence.cpp
        tests/test_politics.cpp
        tests/test_victory.cpp
        tests/test_newspaper.cpp
        tests/test_unified_scale_time.cpp
    )
    target_link_libraries(engine_tests PRIVATE engine_core)
    engine_apply_compiler_options(engine_tests)

    add_executable(world_eval
        engine/world/rng_noise.cpp
        engine/world/world_generator.cpp
        tests/world_eval.cpp
    )
    target_link_libraries(world_eval PRIVATE engine_core)
    engine_apply_compiler_options(world_eval)

    add_executable(sim_bench
        engine/simulation/world_clock.cpp
        engine/simulation/event_queue.cpp
        engine/simulation/simulation_scheduler.cpp
        engine/simulation/simulation_manager.cpp
        tests/sim_bench.cpp
    )
    target_link_libraries(sim_bench PRIVATE engine_core)
    engine_apply_compiler_options(sim_bench)

    add_executable(telemetry_match
        engine/graphics/camera2d.cpp
        engine/world/rng_noise.cpp
        engine/world/world_generator.cpp
        engine/geo/geo_binary.cpp
        engine/geo/geo_projector.cpp
        engine/geo/geo_scale.cpp
        engine/geo/geo_economy_bridge.cpp
        engine/geo/scenario_save.cpp
        engine/simulation/world_clock.cpp
        engine/simulation/event_queue.cpp
        engine/simulation/simulation_scheduler.cpp
        engine/simulation/simulation_manager.cpp
        engine/localization/localization.cpp
        engine/economy/economy_system.cpp
        engine/economy/world_market.cpp
        engine/military/military_data.cpp
        engine/military/generals_data.cpp
        engine/military/naval_graph.cpp
        engine/military/military_system.cpp
        engine/ai/doctrine_manager.cpp
        engine/ai/diplomacy_system.cpp
        engine/ai/intelligence_system.cpp
        engine/ai/ai_components.cpp
        engine/ai/ai_manager.cpp
        engine/politics/historical_politics_system.cpp
        engine/victory/coalition_victory_system.cpp
        engine/newspaper/news_language_es.cpp
        engine/newspaper/newspaper_system.cpp
        engine/province/province_manager.cpp
        engine/province/iso_city_renderer.cpp
        engine/runtime/feedback_system.cpp
        tests/telemetry_match.cpp
    )
    target_link_libraries(telemetry_match PRIVATE engine_core)
    engine_apply_compiler_options(telemetry_match)

    # Telemetría de victoria: simula el escenario Europa 1908 completo con IA
    # total durante 120 días y verifica que la IA gana/avanza (CHECKS + VERDICT).
    add_executable(scenario_victory_telemetry
        engine/world/rng_noise.cpp
        engine/world/world_generator.cpp
        engine/geo/geo_binary.cpp
        engine/geo/geo_projector.cpp
        engine/geo/geo_scale.cpp
        engine/geo/geo_economy_bridge.cpp
        engine/geo/scenario_save.cpp
        engine/simulation/world_clock.cpp
        engine/simulation/event_queue.cpp
        engine/simulation/simulation_scheduler.cpp
        engine/simulation/simulation_manager.cpp
        engine/localization/localization.cpp
        engine/economy/economy_system.cpp
        engine/economy/world_market.cpp
        engine/military/military_data.cpp
        engine/military/generals_data.cpp
        engine/military/naval_graph.cpp
        engine/military/military_system.cpp
        engine/ai/doctrine_manager.cpp
        engine/ai/diplomacy_system.cpp
        engine/ai/intelligence_system.cpp
        engine/ai/ai_components.cpp
        engine/ai/ai_manager.cpp
        engine/politics/historical_politics_system.cpp
        engine/victory/coalition_victory_system.cpp
        engine/newspaper/news_language_es.cpp
        engine/newspaper/newspaper_system.cpp
        engine/province/province_manager.cpp
        engine/province/iso_city_renderer.cpp
        engine/runtime/feedback_system.cpp
        tests/scenario_victory_telemetry.cpp
    )
    target_link_libraries(scenario_victory_telemetry PRIVATE engine_core)
    engine_apply_compiler_options(scenario_victory_telemetry)

    # Simulación de conquista total: 540 días con IA total; detecta estancamiento
    # del líder (60+ días sin crecimiento) y la conquista de las Islas Británicas.
    # Telemetría del conflicto Weimar vs Baviera (1920 histórico): reproduce
    # headless la carga del escenario 1920 y captura batallas + decisiones de
    # retiro entre Weimar y Baviera.
    add_executable(telemetry_1920_weimar_bavaria
        engine/world/rng_noise.cpp
        engine/world/world_generator.cpp
        engine/geo/geo_binary.cpp
        engine/geo/geo_projector.cpp
        engine/geo/geo_scale.cpp
        engine/geo/geo_economy_bridge.cpp
        engine/geo/scenario_save.cpp
        engine/simulation/world_clock.cpp
        engine/simulation/event_queue.cpp
        engine/simulation/simulation_scheduler.cpp
        engine/simulation/simulation_manager.cpp
        engine/localization/localization.cpp
        engine/economy/economy_system.cpp
        engine/economy/world_market.cpp
        engine/military/military_data.cpp
        engine/military/generals_data.cpp
        engine/military/naval_graph.cpp
        engine/military/military_system.cpp
        engine/ai/doctrine_manager.cpp
        engine/ai/diplomacy_system.cpp
        engine/ai/intelligence_system.cpp
        engine/ai/ai_components.cpp
        engine/ai/ai_manager.cpp
        engine/politics/historical_politics_system.cpp
        engine/victory/coalition_victory_system.cpp
        engine/newspaper/news_language_es.cpp
        engine/newspaper/newspaper_system.cpp
        engine/province/province_manager.cpp
        engine/province/iso_city_renderer.cpp
        engine/runtime/feedback_system.cpp
        tests/telemetry_1920_weimar_bavaria.cpp
    )
    target_link_libraries(telemetry_1920_weimar_bavaria PRIVATE engine_core)
    engine_apply_compiler_options(telemetry_1920_weimar_bavaria)

    # Simulación de conquista total: 540 días con IA total; detecta estancamiento
    # del líder (60+ días sin crecimiento) y la conquista de las Islas Británicas.
    add_executable(scenario_conquest_sim
        engine/world/rng_noise.cpp
        engine/world/world_generator.cpp
        engine/geo/geo_binary.cpp
        engine/geo/geo_projector.cpp
        engine/geo/geo_scale.cpp
        engine/geo/geo_economy_bridge.cpp
        engine/geo/scenario_save.cpp
        engine/simulation/world_clock.cpp
        engine/simulation/event_queue.cpp
        engine/simulation/simulation_scheduler.cpp
        engine/simulation/simulation_manager.cpp
        engine/localization/localization.cpp
        engine/economy/economy_system.cpp
        engine/economy/world_market.cpp
        engine/military/military_data.cpp
        engine/military/generals_data.cpp
        engine/military/naval_graph.cpp
        engine/military/military_system.cpp
        engine/ai/doctrine_manager.cpp
        engine/ai/diplomacy_system.cpp
        engine/ai/intelligence_system.cpp
        engine/ai/ai_components.cpp
        engine/ai/ai_manager.cpp
        engine/politics/historical_politics_system.cpp
        engine/victory/coalition_victory_system.cpp
        engine/newspaper/news_language_es.cpp
        engine/newspaper/newspaper_system.cpp
        engine/province/province_manager.cpp
        engine/province/iso_city_renderer.cpp
        engine/runtime/feedback_system.cpp
        tests/scenario_conquest_sim.cpp
    )
    target_link_libraries(scenario_conquest_sim PRIVATE engine_core)
    engine_apply_compiler_options(scenario_conquest_sim)

    add_executable(economy_bench
        engine/world/rng_noise.cpp
        engine/world/world_generator.cpp
        engine/simulation/world_clock.cpp
        engine/simulation/event_queue.cpp
        engine/simulation/simulation_scheduler.cpp
        engine/simulation/simulation_manager.cpp
        engine/localization/localization.cpp
        engine/economy/economy_system.cpp
        tests/economy_bench.cpp
    )
    target_link_libraries(economy_bench PRIVATE engine_core)
    engine_apply_compiler_options(economy_bench)

    # Benchmark del motor (simulacion, IA, renderizado). Siempre se compila la
    # parte headless (simulacion + IA); la seccion de renderizado solo se activa
    # si se encuentra SDL2 (ENGINE_BENCH_HAS_SDL2), para que el benchmark se
    # pueda buildear en cualquier config.
    set(ENGINE_BENCH_SOURCES
        engine/world/rng_noise.cpp
        engine/world/world_generator.cpp
        engine/geo/geo_binary.cpp
        engine/geo/geo_projector.cpp
        engine/geo/geo_scale.cpp
        engine/geo/geo_economy_bridge.cpp
        engine/geo/scenario_save.cpp
        engine/simulation/world_clock.cpp
        engine/simulation/event_queue.cpp
        engine/simulation/simulation_scheduler.cpp
        engine/simulation/simulation_manager.cpp
        engine/localization/localization.cpp
        engine/economy/economy_system.cpp
        engine/economy/world_market.cpp
        engine/military/military_data.cpp
        engine/military/generals_data.cpp
        engine/military/naval_graph.cpp
        engine/military/military_system.cpp
        engine/ai/doctrine_manager.cpp
        engine/ai/diplomacy_system.cpp
        engine/ai/intelligence_system.cpp
        engine/ai/ai_components.cpp
        engine/ai/ai_manager.cpp
        engine/politics/historical_politics_system.cpp
        engine/victory/coalition_victory_system.cpp
        engine/newspaper/news_language_es.cpp
        engine/newspaper/newspaper_system.cpp
        engine/province/province_manager.cpp
        engine/province/iso_city_renderer.cpp
        engine/runtime/feedback_system.cpp
        tests/engine_bench.cpp
    )
    add_executable(engine_bench ${ENGINE_BENCH_SOURCES})
    target_link_libraries(engine_bench PRIVATE engine_core)
    engine_apply_compiler_options(engine_bench)

    find_package(SDL2 QUIET)
    if(SDL2_FOUND)
        target_sources(engine_bench PRIVATE
            engine/graphics/camera2d.cpp
            engine/graphics/resource_manager.cpp
            engine/graphics/texture_atlas.cpp
            engine/graphics/pixel_renderer.cpp
            engine/graphics/test_sprites.cpp
        )
        target_compile_definitions(engine_bench PRIVATE ENGINE_BENCH_HAS_SDL2=1)
        target_link_libraries(engine_bench PRIVATE SDL2::SDL2)
        if(TARGET SDL2::SDL2main)
            target_link_libraries(engine_bench PRIVATE SDL2::SDL2main)
        endif()
        if(WIN32 AND NOT EMSCRIPTEN)
            target_link_options(engine_bench PRIVATE
                "-static"
                "-Wl,--subsystem,windows"
            )
        endif()
    else()
        message(STATUS "SDL2 no encontrado: engine_bench compilado sin seccion de renderizado")
    endif()

    enable_testing()
    if(NOT CMAKE_CROSSCOMPILING)
        add_test(NAME engine_tests COMMAND engine_tests)
    endif()
endif()
