#include <cstdio>

#include "tests/test_harness.hpp"

namespace engine::tests {

void test_error_helpers(TestContext& ctx);
void test_engine_lifecycle_init_and_shutdown(TestContext& ctx);
void test_platform_detection_and_primitives(TestContext& ctx);
void test_memory_tracking_and_budget(TestContext& ctx);
void test_logging_levels_and_file_output(TestContext& ctx);
void test_configuration_defaults_validation_and_roundtrip(TestContext& ctx);
void test_clock_and_application_loop(TestContext& ctx);
void test_graphics_camera_spritesheet_and_packing(TestContext& ctx);
void test_world_generation_stages_and_determinism(TestContext& ctx);
void test_simulation_clock_events_and_determinism(TestContext& ctx);
void test_economy_production_integrity_and_determinism(TestContext& ctx);
void test_economy_budget_sliders_shortage_and_recovery(TestContext& ctx);
void test_economy_darkest_hour_ic_reserves_and_crisis(TestContext& ctx);
void test_market_bilateral_barter_and_agreements(TestContext& ctx);
void test_market_shortage_atomicity_and_critical_reserves(TestContext& ctx);
void test_market_efficiency_restrictions_and_lifecycle(TestContext& ctx);
void test_market_outmap_and_multi_simultaneous(TestContext& ctx);
void test_market_persistence_v7_and_v6_migration(TestContext& ctx);
void test_market_evaluation_and_no_auto_accept(TestContext& ctx);
void test_market_prompt3_twelve_autonomous_scenarios(TestContext& ctx);
void test_market_darkest_hour_daily_flow_contract_rules(TestContext& ctx);
void test_geo_system_and_integrity(TestContext& ctx);
void test_military_system_all_requirements(TestContext& ctx);
void test_amphibious_transport_and_landing(TestContext& ctx);
void test_naval_navigation_strict_maritime(TestContext& ctx);
void test_movement_supremacy_anti_p2w(TestContext& ctx);
void test_military_orders_capabilities_prompt15(TestContext& ctx);
void test_military_disembark_flows(TestContext& ctx);
void test_military_ranged_x3_naval_edges_and_cruiser_balance(TestContext& ctx);
void test_military_no_long_range_join_battle(TestContext& ctx);
void test_nation_elimination_spoils_and_systems(TestContext& ctx);
void test_military_passive_army_blocked_by_enemy(TestContext& ctx);
void test_ai_doctrine_diplomacy_and_fog_of_war(TestContext& ctx);
void test_ai_twelve_strategic_scenarios(TestContext& ctx);
void test_ai_random_personalities(TestContext& ctx);
void test_ai_island_invasion_without_transports(TestContext& ctx);
void test_ai_island_invasion_full_simulation(TestContext& ctx);
void test_diplomacy_advanced_prompt13(TestContext& ctx);
void test_province_ten_categories_and_building_lifecycle(TestContext& ctx);
void test_province_chronology_morale_capitals_iso_and_save(TestContext& ctx);
void test_province_operational_building_management(TestContext& ctx);
void test_persistence_full_v3_roundtrip_and_determinism(TestContext& ctx);
void test_persistence_migrations_validation_and_unknown_chunks(TestContext& ctx);
void test_historical_politics_prompt14(TestContext& ctx);
void test_espionage_network_prompt16(TestContext& ctx);
void test_coalitions_and_victory_prompt17(TestContext& ctx);
void test_newspaper_daily_alerts_prompt18(TestContext& ctx);
void test_lasso_selection_polygon_and_fill(TestContext& ctx);
void test_lod_rendering_levels_clustering_and_culling(TestContext& ctx);
void test_autonomous_national_ai_prompt20(TestContext& ctx);
void test_resource_fiscal_assistant_crisis_recovery(TestContext& ctx);
void test_prompt3_europa1908_30day_benchmark(TestContext& ctx);
void test_unified_scale_haversine_and_zoom_invariance(TestContext& ctx);
void test_unified_scale_movement_ranges_visibility_stealth(TestContext& ctx);
void test_unified_scale_province_capital_morale_and_revolt(TestContext& ctx);
void test_unified_scale_hourly_economy_and_cross_subsystems(TestContext& ctx);

} // namespace engine::tests

int main() {
    const engine::tests::TestEntry suite[] = {
        {"core.error_helpers", engine::tests::test_error_helpers},
        {"core.lifecycle_init_and_shutdown", engine::tests::test_engine_lifecycle_init_and_shutdown},
        {"platform.detection_and_primitives", engine::tests::test_platform_detection_and_primitives},
        {"memory.tracking_and_budget", engine::tests::test_memory_tracking_and_budget},
        {"logging.levels_and_file_output", engine::tests::test_logging_levels_and_file_output},
        {"configuration.defaults_validation_and_roundtrip", engine::tests::test_configuration_defaults_validation_and_roundtrip},
        {"time_and_loop.clock_and_application_loop", engine::tests::test_clock_and_application_loop},
        {"graphics.camera_spritesheet_and_packing", engine::tests::test_graphics_camera_spritesheet_and_packing},
        {"world.generation_stages_and_determinism", engine::tests::test_world_generation_stages_and_determinism},
        {"simulation.clock_events_and_determinism", engine::tests::test_simulation_clock_events_and_determinism},
        {"economy.production_integrity_and_determinism", engine::tests::test_economy_production_integrity_and_determinism},
        {"economy.budget_sliders_shortage_and_recovery", engine::tests::test_economy_budget_sliders_shortage_and_recovery},
        {"economy.darkest_hour_ic_reserves_and_crisis", engine::tests::test_economy_darkest_hour_ic_reserves_and_crisis},
        {"market.bilateral_barter_and_agreements", engine::tests::test_market_bilateral_barter_and_agreements},
        {"market.shortage_atomicity_and_critical_reserves", engine::tests::test_market_shortage_atomicity_and_critical_reserves},
        {"market.efficiency_restrictions_and_lifecycle", engine::tests::test_market_efficiency_restrictions_and_lifecycle},
        {"market.outmap_and_multi_simultaneous", engine::tests::test_market_outmap_and_multi_simultaneous},
        {"market.persistence_v7_and_v6_migration", engine::tests::test_market_persistence_v7_and_v6_migration},
        {"market.evaluation_and_no_auto_accept", engine::tests::test_market_evaluation_and_no_auto_accept},
        {"market.prompt3_twelve_autonomous_scenarios", engine::tests::test_market_prompt3_twelve_autonomous_scenarios},
        {"market.darkest_hour_daily_flow_contract_rules", engine::tests::test_market_darkest_hour_daily_flow_contract_rules},
        {"geo.real_world_integrity_and_projection", engine::tests::test_geo_system_and_integrity},
        {"military.units_movement_combat_and_determinism", engine::tests::test_military_system_all_requirements},
        {"military.amphibious_transport_and_landing", engine::tests::test_amphibious_transport_and_landing},
        {"military.naval_navigation_strict_maritime", engine::tests::test_naval_navigation_strict_maritime},
        {"military.movement_supremacy_anti_p2w", engine::tests::test_movement_supremacy_anti_p2w},
        {"military.orders_and_capabilities_prompt15", engine::tests::test_military_orders_capabilities_prompt15},
        {"military.disembark_flows", engine::tests::test_military_disembark_flows},
        {"military.ranged_x3_naval_edges_cruiser_balance", engine::tests::test_military_ranged_x3_naval_edges_and_cruiser_balance},
        {"military.no_long_range_join_battle", engine::tests::test_military_no_long_range_join_battle},
        {"military.nation_elimination_spoils_and_systems", engine::tests::test_nation_elimination_spoils_and_systems},
        {"military.passive_army_blocked_by_enemy", engine::tests::test_military_passive_army_blocked_by_enemy},
        {"ai.doctrine_diplomacy_and_fog_of_war", engine::tests::test_ai_doctrine_diplomacy_and_fog_of_war},
        {"ai.twelve_strategic_scenarios", engine::tests::test_ai_twelve_strategic_scenarios},
        {"ai.random_personalities", engine::tests::test_ai_random_personalities},
        {"ai.island_invasion_without_transports", engine::tests::test_ai_island_invasion_without_transports},
        {"ai.island_invasion_full_simulation", engine::tests::test_ai_island_invasion_full_simulation},
        {"ai.diplomacy_advanced_prompt13", engine::tests::test_diplomacy_advanced_prompt13},
        {"province.ten_categories_and_building_lifecycle", engine::tests::test_province_ten_categories_and_building_lifecycle},
        {"province.chronology_morale_capitals_iso_save", engine::tests::test_province_chronology_morale_capitals_iso_and_save},
        {"province.operational_building_management", engine::tests::test_province_operational_building_management},
        {"persistence.full_v3_roundtrip_and_determinism", engine::tests::test_persistence_full_v3_roundtrip_and_determinism},
        {"persistence.migrations_validation_and_unknown_chunks", engine::tests::test_persistence_migrations_validation_and_unknown_chunks},
        {"politics.historical_events_1908_1914_prompt14", engine::tests::test_historical_politics_prompt14},
        {"ai.espionage_network_prompt16", engine::tests::test_espionage_network_prompt16},
        {"victory.coalitions_and_victory_prompt17", engine::tests::test_coalitions_and_victory_prompt17},
        {"newspaper.daily_alerts_and_archive_prompt18", engine::tests::test_newspaper_daily_alerts_prompt18},
        {"runtime.lasso_selection_polygon_and_fill", engine::tests::test_lasso_selection_polygon_and_fill},
        {"runtime.lod_levels_clustering_and_culling", engine::tests::test_lod_rendering_levels_clustering_and_culling},
        {"ai.autonomous_national_ai_prompt20", engine::tests::test_autonomous_national_ai_prompt20},
        {"ai.resource_fiscal_assistant_crisis_recovery", engine::tests::test_resource_fiscal_assistant_crisis_recovery},
        {"ai.prompt3_europa1908_30day_benchmark", engine::tests::test_prompt3_europa1908_30day_benchmark},
        {"unified_scale_time.haversine_and_zoom_invariance", engine::tests::test_unified_scale_haversine_and_zoom_invariance},
        {"unified_scale_time.movement_ranges_visibility_stealth", engine::tests::test_unified_scale_movement_ranges_visibility_stealth},
        {"unified_scale_time.province_capital_morale_and_revolt", engine::tests::test_unified_scale_province_capital_morale_and_revolt},
        {"unified_scale_time.hourly_economy_and_cross_subsystems", engine::tests::test_unified_scale_hourly_economy_and_cross_subsystems},
    };

    int total_checks = 0;
    int total_failures = 0;
    int passed_tests = 0;
    constexpr int total_tests = static_cast<int>(sizeof(suite) / sizeof(suite[0]));

    std::printf("Running %d engine foundation tests...\n", total_tests);

    for (const engine::tests::TestEntry& entry : suite) {
        engine::tests::TestContext ctx = {};
        ctx.current_test = entry.name;
        entry.fn(ctx);

        total_checks += ctx.checks_run;
        total_failures += ctx.checks_failed;

        if (ctx.checks_failed == 0) {
            ++passed_tests;
            std::printf("  [PASS] %s (%d checks)\n", entry.name, ctx.checks_run);
        } else {
            std::printf("  [FAIL] %s (%d/%d checks failed)\n",
                        entry.name, ctx.checks_failed, ctx.checks_run);
        }
    }

    std::printf("Summary: %d/%d tests passed, %d checks run, %d failed.\n",
                passed_tests, total_tests, total_checks, total_failures);
    return (total_failures == 0) ? 0 : 1;
}
