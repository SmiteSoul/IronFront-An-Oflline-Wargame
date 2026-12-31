#include "tests/test_harness.hpp"

#include <vector>

#include "engine/platform/platform.hpp"
#include "engine/world/world_generator.hpp"

namespace engine::tests {

void test_world_generation_stages_and_determinism(TestContext& ctx) {
    CHECK(ctx, platform::initialize());

    world::GenerationParams params = {};
    params.seed = 4217ULL;
    params.width = 280;   // Half-resolution for fast unit testing
    params.height = 140;
    params.target_provinces = 40;
    params.min_island_pixels = 80;
    params.min_lake_pixels = 70;
    params.border_warp_strength = 8.0f;
    params.border_warp_frequency = 0.06f;

    // 1. Test individual pipeline stages independently.
    world::WorldMap staged;
    CHECK(ctx, world::stage_generate_continent(params, staged).is_ok());
    CHECK(ctx, world::stage_refine_coastlines(params, staged).is_ok());

    world::WarpField warp;
    CHECK(ctx, world::build_border_warp_field(params, staged, warp).is_ok());

    std::vector<world::ProvinceSeed> seeds;
    CHECK(ctx, world::stage_place_seeds(params, staged, seeds).is_ok());
    CHECK_EQ(ctx, static_cast<int>(seeds.size()), 40);

    CHECK(ctx, world::stage_build_regions(params, warp, seeds, staged).is_ok());
    CHECK(ctx, world::stage_relax_and_repair_regions(params, warp, seeds, staged).is_ok());
    CHECK(ctx, world::stage_compute_adjacency(params, staged).is_ok());
    CHECK(ctx, world::stage_assign_nations(params, staged).is_ok());
    CHECK(ctx, world::stage_refine_national_borders(staged).is_ok());
    CHECK(ctx, world::stage_validate_world(staged).is_ok());

    CHECK(ctx, staged.report.valid);
    CHECK_EQ(ctx, staged.report.nation_count, 6);
    CHECK_EQ(ctx, staged.report.disconnected_provinces, 0);
    CHECK_EQ(ctx, staged.report.disconnected_nations, 0);
    CHECK_EQ(ctx, staged.report.empty_provinces, 0);
    CHECK_EQ(ctx, staged.report.empty_nations, 0);

    // 2. Verify full pipeline determinism (same seed -> identical map & provinces).
    world::WorldMap run_a;
    world::WorldMap run_b;
    CHECK(ctx, world::generate_world(params, run_a).is_ok());
    CHECK(ctx, world::generate_world(params, run_b).is_ok());
    CHECK_EQ(ctx, run_a.province_map.size(), run_b.province_map.size());
    CHECK(ctx, run_a.province_map == run_b.province_map);
    CHECK_EQ(ctx, run_a.provinces.size(), run_b.provinces.size());
    CHECK_STREQ(ctx, run_a.provinces[0].name.c_str(), run_b.provinces[0].name.c_str());

    // 3. Verify different seeds produce distinct worlds.
    world::GenerationParams other_params = params;
    other_params.seed = 9103ULL;
    world::WorldMap run_c;
    CHECK(ctx, world::generate_world(other_params, run_c).is_ok());
    CHECK(ctx, run_c.report.valid);
    CHECK(ctx, run_a.province_map != run_c.province_map);

    // 4. Verify adjacency symmetry (if A borders B, B borders A with equal length).
    bool symmetric = true;
    for (const world::Province& p : run_a.provinces) {
        for (const world::ProvinceNeighbor& n : p.neighbors) {
            bool found = false;
            for (const world::ProvinceNeighbor& back : run_a.provinces[n.province_id].neighbors) {
                if (back.province_id == p.id && back.border_length == n.border_length) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                symmetric = false;
                break;
            }
        }
    }
    CHECK(ctx, symmetric);

    // 5. Verify Stage 10 map baker outputs exact expected RGBA32 pixel count.
    std::vector<std::uint32_t> rgba;
    world::MapRenderOptions render_opts = {};
    render_opts.selected_province = 0;
    CHECK(ctx, world::stage_bake_map_buffer(run_a, render_opts, rgba).is_ok());
    CHECK_EQ(ctx, rgba.size(), static_cast<std::size_t>(params.width * params.height));

    platform::shutdown();
}

} // namespace engine::tests
