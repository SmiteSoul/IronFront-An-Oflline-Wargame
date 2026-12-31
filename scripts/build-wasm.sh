#!/usr/bin/env bash
set -euo pipefail

# Rebuilds public/iron_front.js and public/iron_front.wasm using Emscripten + SDL2.
# Expects EMSDK to be installed (default lookup: /tmp/emsdk) or em++ in PATH.

if ! command -v em++ >/dev/null 2>&1; then
  if [ -f "${EMSDK:-/tmp/emsdk}/emsdk_env.sh" ]; then
    # shellcheck disable=SC1090
    EMSDK_QUIET=1 source "${EMSDK:-/tmp/emsdk}/emsdk_env.sh"
  else
    echo "Error: em++ not found and emsdk_env.sh missing." >&2
    exit 1
  fi
fi

mkdir -p public

em++ -std=c++17 -O2 -DNDEBUG -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror -I. \
  engine/core/error.cpp \
  engine/core/lifecycle.cpp \
  engine/core/engine_context.cpp \
  engine/platform/platform_emscripten.cpp \
  engine/memory/memory_tracker.cpp \
  engine/logging/logger.cpp \
  engine/configuration/config.cpp \
  engine/time/clock.cpp \
  engine/runtime/app_loop.cpp \
  engine/graphics/camera2d.cpp \
  engine/graphics/resource_manager.cpp \
  engine/graphics/texture_atlas.cpp \
  engine/graphics/pixel_renderer.cpp \
  engine/graphics/test_sprites.cpp \
  engine/world/rng_noise.cpp \
  engine/world/world_generator.cpp \
  engine/geo/geo_binary.cpp \
  engine/geo/geo_projector.cpp \
  engine/geo/geo_scale.cpp \
  engine/geo/geo_economy_bridge.cpp \
  engine/geo/scenario_save.cpp \
  engine/simulation/world_clock.cpp \
  engine/simulation/event_queue.cpp \
  engine/simulation/simulation_scheduler.cpp \
  engine/simulation/simulation_manager.cpp \
  engine/localization/localization.cpp \
  engine/economy/economy_system.cpp \
  engine/economy/world_market.cpp \
  engine/military/military_data.cpp \
  engine/military/generals_data.cpp \
  engine/military/naval_graph.cpp \
  engine/military/military_system.cpp \
  engine/ai/doctrine_manager.cpp \
  engine/ai/diplomacy_system.cpp \
  engine/ai/intelligence_system.cpp \
  engine/ai/ai_components.cpp \
  engine/ai/ai_manager.cpp \
  engine/politics/historical_politics_system.cpp \
  engine/victory/coalition_victory_system.cpp \
  engine/newspaper/news_language_es.cpp \
  engine/newspaper/newspaper_system.cpp \
  engine/province/province_manager.cpp \
  engine/province/iso_city_renderer.cpp \
  engine/runtime/feedback_system.cpp \
  engine/runtime/tooltip_system.cpp \
  engine/runtime/economy_ui.cpp \
  engine/runtime/help_ui.cpp \
  engine/runtime/market_ui.cpp \
  engine/runtime/newspaper_ui.cpp \
  engine/runtime/province_ui.cpp \
  engine/runtime/diplomacy_ui.cpp \
  engine/runtime/coalitions_ui.cpp \
  engine/runtime/intel_ui.cpp \
  engine/runtime/army_ui.cpp \
  engine/runtime/combat_ui.cpp \
  engine/runtime/quick_build_ui.cpp \
  engine/runtime/generals_ui.cpp \
  engine/runtime/iron_front_main.cpp \
  -DENGINE_HAS_SDL2=1 \
  -sUSE_SDL=2 \
  -sINITIAL_MEMORY=33554432 \
  -sALLOW_MEMORY_GROWTH=1 \
  -sMAXIMUM_MEMORY=268435456 \
  -sENVIRONMENT=web \
  -lidbfs.js \
  -sEXPORTED_RUNTIME_METHODS=FS,IDBFS \
  --preload-file data/europa_1908.ifgeo@/data/europa_1908.ifgeo \
  --preload-file data/germany.ifgeo@/data/germany.ifgeo \
  --preload-file data/doctrina_iron_front.json@/data/doctrina_iron_front.json \
  -o public/iron_front.js
