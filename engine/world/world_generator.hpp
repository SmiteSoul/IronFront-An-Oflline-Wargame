#ifndef ENGINE_WORLD_WORLD_GENERATOR_HPP
#define ENGINE_WORLD_WORLD_GENERATOR_HPP

#include <cstdint>
#include <vector>

#include "engine/core/error.hpp"
#include "engine/world/world_types.hpp"

namespace engine::world {

/// Intermediate seed point used during region construction and Lloyd relaxation.
struct ProvinceSeed {
    float x = 0.0f;
    float y = 0.0f;
    /// Additive Power-Voronoi weight (positive enlarges region, negative shrinks it).
    float weight = 0.0f;
};

/// Cached domain-warp displacement field computed once per world generation so
/// Lloyd relaxation iterations stay fast on low-power single-core CPUs.
struct WarpField {
    int width = 0;
    int height = 0;
    std::vector<float> dx;
    std::vector<float> dy;
};

// ---- Individual testable stages of the procedural world pipeline ----

/// Stage 1: Generates the continental elevation field and initial land mask.
core::Error stage_generate_continent(const GenerationParams& params, WorldMap& world) noexcept;

/// Stage 2: Removes tiny islands, fills tiny puddles, labels landmasses, and computes
/// coastal water distance bands for cartographic shorelines.
core::Error stage_refine_coastlines(const GenerationParams& params, WorldMap& world) noexcept;

/// Precomputes the border domain-warp field reused across Voronoi passes.
core::Error build_border_warp_field(const GenerationParams& params, const WorldMap& world, WarpField& out_warp) noexcept;

/// Stage 3: Distributes initial province seeds over land using Mitchell's best-candidate sampling.
core::Error stage_place_seeds(
    const GenerationParams& params,
    const WorldMap& world,
    std::vector<ProvinceSeed>& out_seeds) noexcept;

/// Stage 4: Builds domain-warped weighted Voronoi regions over all land cells.
core::Error stage_build_regions(
    const GenerationParams& params,
    const WarpField& warp,
    const std::vector<ProvinceSeed>& seeds,
    WorldMap& world) noexcept;

/// Stage 5: Runs Lloyd relaxation with gentle area balancing and repairs any split provinces.
core::Error stage_relax_and_repair_regions(
    const GenerationParams& params,
    const WarpField& warp,
    std::vector<ProvinceSeed>& seeds,
    WorldMap& world) noexcept;

/// Stage 6: Computes province areas, centers, bounds, coastlines, names, and neighbor graph.
core::Error stage_compute_adjacency(const GenerationParams& params, WorldMap& world) noexcept;

/// Stage 7: Selects 6 geographically spread anchors and grows connected balanced nations.
core::Error stage_assign_nations(const GenerationParams& params, WorldMap& world) noexcept;

/// Stage 8: Smooths awkward protruding border provinces while preserving nation connectivity.
core::Error stage_refine_national_borders(WorldMap& world) noexcept;

/// Stage 9: Validates geographic invariants and fills `world.report`.
core::Error stage_validate_world(WorldMap& world, std::uint64_t generation_time_us = 0) noexcept;

/// Stage 10: Bakes the world into a flat RGBA32 pixel buffer ready for a single texture upload.
core::Error stage_bake_map_buffer(
    const WorldMap& world,
    const MapRenderOptions& options,
    std::vector<std::uint32_t>& out_rgba32) noexcept;

/// Runs all 9 data generation stages sequentially using `params`.
core::Error generate_world(const GenerationParams& params, WorldMap& out_world) noexcept;

} // namespace engine::world

#endif // ENGINE_WORLD_WORLD_GENERATOR_HPP
