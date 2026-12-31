#include "tests/test_harness.hpp"

#include "engine/economy/economy_system.hpp"
#include "engine/platform/platform.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/world/world_generator.hpp"

#include <vector>

namespace engine::tests {

namespace {

world::WorldMap make_test_world(std::uint64_t seed = 1001ULL) {
    world::GenerationParams wparams = {};
    wparams.seed = seed;
    wparams.width = 280;
    wparams.height = 140;
    wparams.target_provinces = 40;
    wparams.min_island_pixels = 80;
    wparams.min_lake_pixels = 70;
    wparams.border_warp_strength = 8.0f;
    wparams.border_warp_frequency = 0.06f;

    world::WorldMap map;
    (void)world::generate_world(wparams, map);
    return map;
}

} // namespace

void test_economy_production_integrity_and_determinism(TestContext& ctx) {
    using namespace engine::economy;
    using namespace engine::simulation;

    CHECK(ctx, platform::initialize());

    const world::WorldMap map = make_test_world(1001ULL);
    CHECK(ctx, !map.provinces.empty());

    // Verificar rechazo de mundo vacío.
    world::WorldMap empty_map;
    SimulationManager sim_empty;
    EconomySystem econ_empty;
    CHECK(ctx, !econ_empty.initialize(empty_map, sim_empty).is_ok());
    CHECK_EQ(ctx, econ_empty.diagnostics().validation_errors, static_cast<std::uint64_t>(1));

    // Inicializar simulación y sistema económico.
    SimulationManager sim;
    SimulationConfig scfg = {};
    scfg.rng_seed = 19001918ULL;
    scfg.start_paused = true;
    scfg.enable_calendar_markers = false;
    sim.initialize(scfg);

    EconomyConfig ecfg = {};
    ecfg.max_stock_cap = 50000; // Tope bajo para probar también prevención de desbordamiento
    EconomySystem econ;
    CHECK(ctx, econ.initialize(map, sim, ecfg).is_ok());
    CHECK_EQ(ctx, econ.nation_count(), static_cast<std::size_t>(6));
    CHECK_EQ(ctx, econ.diagnostics().cycles_processed, static_cast<std::uint64_t>(0));

    // 1. Verificar que la producción nacional coincide exactamente con la suma provincial.
    for (std::size_t n = 0; n < econ.nation_count(); ++n) {
        const NationalEconomy* ne = econ.nation_economy(static_cast<std::uint8_t>(n));
        CHECK(ctx, ne != nullptr);
        std::int64_t sum_prod[kResourceCount] = {};
        std::int64_t sum_tax = 0;
        std::uint16_t prov_count = 0;

        for (std::size_t p = 0; p < map.provinces.size(); ++p) {
            const ProvinceEconomy* pe = econ.province_economy(static_cast<std::uint16_t>(p));
            CHECK(ctx, pe != nullptr);
            if (pe->nation_id == static_cast<std::uint8_t>(n)) {
                ++prov_count;
                sum_tax += pe->tax_income;
                if (pe->primary_resource != ResourceId::Money) {
                    sum_prod[static_cast<std::size_t>(pe->primary_resource)] += pe->effective_production;
                }
            }
        }

        CHECK_EQ(ctx, ne->province_count, prov_count);
        CHECK_EQ(ctx, ne->budget.gross_income, sum_tax);
        CHECK_EQ(ctx, ne->income, ne->budget.gross_income - ne->budget.corruption_loss);
        CHECK_EQ(ctx, ne->expenses, ecfg.base_admin_expense_per_province * static_cast<std::int64_t>(prov_count));
        CHECK_EQ(ctx, ne->balance, ne->income - ne->expenses);
        for (std::size_t r = 0; r < static_cast<std::size_t>(ResourceId::Money); ++r) {
            CHECK_EQ(ctx, ne->resources[r].production, sum_prod[r]);
            CHECK_EQ(ctx, ne->resources[r].consumption,
                     ecfg.base_consumption_per_province[r] * static_cast<std::int64_t>(prov_count));
        }
    }

    // 2. Verificar integración con pausa del reloj: no aplica ciclos en pausa.
    const std::uint64_t chk_initial = econ.compute_checksum();
    CHECK_EQ(ctx, sim.update(5.0), static_cast<std::uint64_t>(0));
    CHECK_EQ(ctx, econ.diagnostics().cycles_processed, static_cast<std::uint64_t>(0));
    CHECK_EQ(ctx, econ.compute_checksum(), chk_initial);

    // 3. Avanzar exactamente 1 día y comprobar reservas, ingresos, gastos e historial.
    const std::size_t grain_idx = static_cast<std::size_t>(ResourceId::Grain);
    const std::size_t fish_idx = static_cast<std::size_t>(ResourceId::Fish);
    const std::size_t money_idx = static_cast<std::size_t>(ResourceId::Money);
    const NationalEconomy nat0_before = *econ.nation_economy(0);
    sim.step_one_day();
    CHECK_EQ(ctx, econ.diagnostics().cycles_processed, static_cast<std::uint64_t>(1));

    const NationalEconomy* nat0_after = econ.nation_economy(0);
    CHECK(ctx, nat0_after != nullptr);
    const std::int64_t expected_grain = std::max<std::int64_t>(
        0, nat0_before.resources[grain_idx].stock +
               nat0_before.resources[grain_idx].production -
               nat0_before.resources[grain_idx].consumption);
    const std::int64_t expected_fish = std::max<std::int64_t>(
        0, nat0_before.resources[fish_idx].stock +
               nat0_before.resources[fish_idx].production -
               nat0_before.resources[fish_idx].consumption);
    const std::int64_t expected_money = std::max<std::int64_t>(
        0, nat0_before.resources[money_idx].stock + nat0_before.income - nat0_before.expenses);
    CHECK_EQ(ctx, nat0_after->resources[grain_idx].stock, expected_grain);
    CHECK_EQ(ctx, nat0_after->resources[fish_idx].stock, expected_fish);
    CHECK_EQ(ctx, nat0_after->resources[money_idx].stock, expected_money);
    CHECK_EQ(ctx, nat0_after->history_count, static_cast<std::size_t>(1));
    CHECK(ctx, econ.transaction_log_count() > 0U);

    // 4. Antiduplicación estricta: reinyectar un evento con el ciclo ya aplicado no altera reservas.
    const std::uint64_t chk_before_dup = econ.compute_checksum();
    SimulationEvent dup_ev = {};
    dup_ev.id = 9999ULL;
    dup_ev.trigger_time = sim.current_time();
    dup_ev.type = kEconomyCycleEventType;
    dup_ev.subsystem_id = kEconomySubsystemId;
    dup_ev.payload_a = 1ULL; // Ciclo 1 ya fue ejecutado
    SimulationTick dup_tick = {};
    dup_tick.world_time = sim.current_time();
    dup_tick.rng = &sim.rng();
    econ.on_simulation_event(dup_ev, dup_tick);
    CHECK_EQ(ctx, econ.diagnostics().duplicates_blocked, static_cast<std::uint64_t>(1));
    CHECK_EQ(ctx, econ.diagnostics().cycles_processed, static_cast<std::uint64_t>(1));
    CHECK_EQ(ctx, econ.compute_checksum(), chk_before_dup);

    // 5. Detección real de escasez (sin reservas negativas).
    CHECK(ctx, econ.set_nation_stock_safe(0, ResourceId::Oil, 0));
    const std::int64_t oil_prod = econ.nation_economy(0)->resources[static_cast<std::size_t>(ResourceId::Oil)].production;
    const std::int64_t oil_cons = econ.nation_economy(0)->resources[static_cast<std::size_t>(ResourceId::Oil)].consumption;
    if (oil_prod < oil_cons) {
        const std::uint64_t shortages_before = econ.diagnostics().shortage_events;
        sim.step_one_day();
        const NationalEconomy* ne0 = econ.nation_economy(0);
        CHECK_EQ(ctx, ne0->resources[static_cast<std::size_t>(ResourceId::Oil)].stock, static_cast<std::int64_t>(0));
        CHECK(ctx, ne0->any_shortage);
        CHECK(ctx, econ.diagnostics().shortage_events > shortages_before);
        CHECK(ctx, econ.shortage_log_count() > 0U);
    }

    // 6. Prevención de desbordamiento numérico (tope seguro max_stock_cap).
    ResourceId ovf_res = ResourceId::Grain;
    const NationalEconomy* ne1_chk = econ.nation_economy(1);
    for (std::size_t r = 0; r < kResourceCount; ++r) {
        if (ne1_chk->resources[r].net_variation > 0) {
            ovf_res = static_cast<ResourceId>(r);
            break;
        }
    }
    const std::size_t ovf_idx = static_cast<std::size_t>(ovf_res);
    CHECK(ctx, econ.set_nation_stock_safe(1, ovf_res, ecfg.max_stock_cap));
    const std::uint64_t ovf_before = econ.diagnostics().overflows_blocked;
    sim.step_one_day();
    CHECK(ctx, econ.nation_economy(1)->resources[ovf_idx].stock <= ecfg.max_stock_cap);
    CHECK(ctx, econ.diagnostics().overflows_blocked > ovf_before);

    // 7. Modificador provincial recalcula correctamente la producción efectiva nacional.
    const ProvinceEconomy* pe0 = econ.province_economy(0);
    const std::int64_t old_eff = pe0->effective_production;
    CHECK(ctx, econ.set_province_modifier_pct(0, 200));
    CHECK(ctx, econ.province_economy(0)->effective_production >= old_eff);

    // 8. Determinismo económico: dos ejecuciones idénticas producen checksum idéntico.
    auto run_det = [&](std::uint64_t& out_chk, std::uint64_t& out_cycles) {
        SimulationManager s;
        s.initialize(scfg);
        EconomySystem e;
        e.initialize(map, s, EconomyConfig{});
        s.advance_by_seconds(kSecondsPerDay * 10, TickReason::OfflineCatchUp);
        out_chk = e.compute_checksum();
        out_cycles = e.diagnostics().cycles_processed;
    };
    std::uint64_t chk_a = 0, chk_b = 0, cyc_a = 0, cyc_b = 0;
    run_det(chk_a, cyc_a);
    run_det(chk_b, cyc_b);
    CHECK_EQ(ctx, cyc_a, static_cast<std::uint64_t>(10));
    CHECK_EQ(ctx, cyc_b, static_cast<std::uint64_t>(10));
    CHECK_EQ(ctx, chk_a, chk_b);

    // 9. Comprobar metadatos y localización en español para los 8 recursos.
    CHECK_EQ(ctx, kResourceCount, static_cast<std::size_t>(8));
    CHECK_STREQ(ctx, resource_name_es(ResourceId::Grain), "Grano");
    CHECK_STREQ(ctx, resource_name_es(ResourceId::Fish), "Pesca");
    CHECK_STREQ(ctx, resource_name_es(ResourceId::Oil), "Petróleo");
    CHECK_STREQ(ctx, resource_name_es(ResourceId::Gas), "Gas");
    CHECK_STREQ(ctx, resource_name_es(ResourceId::Money), "Dinero");

    platform::shutdown();
}

void test_economy_budget_sliders_shortage_and_recovery(TestContext& ctx) {
    using namespace engine::economy;
    using namespace engine::simulation;

    CHECK(ctx, platform::initialize());

    const world::WorldMap map = make_test_world(2025ULL);
    CHECK(ctx, !map.provinces.empty());

    constexpr std::size_t kGrain = static_cast<std::size_t>(ResourceId::Grain);
    constexpr std::size_t kFish  = static_cast<std::size_t>(ResourceId::Fish);
    constexpr std::size_t kCoal  = static_cast<std::size_t>(ResourceId::Coal);
    constexpr std::size_t kOil   = static_cast<std::size_t>(ResourceId::Oil);
    constexpr std::size_t kGas   = static_cast<std::size_t>(ResourceId::Gas);
    constexpr std::size_t kMoney = static_cast<std::size_t>(ResourceId::Money);

    auto make_env = [&](EconomyConfig cfg, SimulationManager& sim, EconomySystem& econ) {
        SimulationConfig scfg = {};
        scfg.rng_seed = 424242ULL;
        scfg.start_paused = true;
        scfg.enable_calendar_markers = false;
        sim.initialize(scfg);
        CHECK(ctx, econ.initialize(map, sim, cfg).is_ok());
    };

    // 1. Separación real de Grano, Pesca y Gas (independientes en producción/consumo/reservas).
    {
        SimulationManager sim;
        EconomySystem econ;
        EconomyConfig cfg = {};
        cfg.overexpansion_free_provinces = 50U; // Aislar de corrupción en esta subprueba
        make_env(cfg, sim, econ);

        CHECK(ctx, econ.set_nation_stock_safe(0, ResourceId::Grain, 100));
        CHECK(ctx, econ.set_nation_stock_safe(0, ResourceId::Fish, 500));
        CHECK(ctx, econ.set_nation_stock_safe(0, ResourceId::Gas, 333));
        const NationalEconomy* ne = econ.nation_economy(0);
        CHECK_EQ(ctx, ne->resources[kGrain].stock, static_cast<std::int64_t>(100));
        CHECK_EQ(ctx, ne->resources[kFish].stock, static_cast<std::int64_t>(500));
        CHECK_EQ(ctx, ne->resources[kGas].stock, static_cast<std::int64_t>(333));

        // Modificar Gas no altera Oil ni Coal.
        CHECK(ctx, econ.set_nation_stock_safe(0, ResourceId::Oil, 77));
        CHECK(ctx, econ.set_nation_stock_safe(0, ResourceId::Coal, 88));
        CHECK_EQ(ctx, econ.nation_economy(0)->resources[kOil].stock, static_cast<std::int64_t>(77));
        CHECK_EQ(ctx, econ.nation_economy(0)->resources[kCoal].stock, static_cast<std::int64_t>(88));
    }

    // 2. Superávit fiscal, previsión creciente y riesgo Sano.
    {
        SimulationManager sim;
        EconomySystem econ;
        EconomyConfig cfg = {};
        cfg.overexpansion_free_provinces = 50U;
        cfg.base_tax_per_province = 40;
        cfg.base_admin_expense_per_province = 10;
        make_env(cfg, sim, econ);

        for (std::size_t r = 0; r < kResourceCount; ++r) {
            CHECK(ctx, econ.set_nation_stock_safe(0, static_cast<ResourceId>(r), 5000));
        }
        const NationalEconomy* ne = econ.nation_economy(0);
        CHECK(ctx, ne->balance > 0);
        CHECK(ctx, ne->forecast.forecast_7d_balance == ne->balance * 7);
        CHECK(ctx, ne->forecast.forecast_30d_balance == ne->balance * 30);
        CHECK(ctx, ne->forecast.days_until_depletion[kMoney] == -1);
        CHECK(ctx, ne->forecast.insolvency_risk == InsolvencyRisk::Healthy);
        CHECK_EQ(ctx, ne->forecast.insolvency_risk_score, 0);
        CHECK_EQ(ctx, ne->economic_health_pct, 100);
        const std::int64_t start_money = ne->resources[kMoney].stock;
        sim.advance_by_seconds(kSecondsPerDay * 3);
        CHECK(ctx, econ.nation_economy(0)->resources[kMoney].stock == start_money + ne->balance * 3);
    }

    // 3. Déficit fiscal, previsión exacta de agotamiento e insolvencia.
    {
        SimulationManager sim;
        EconomySystem econ;
        EconomyConfig cfg = {};
        cfg.overexpansion_free_provinces = 50U;
        cfg.base_tax_per_province = 5;
        cfg.base_admin_expense_per_province = 25;
        make_env(cfg, sim, econ);

        CHECK(ctx, econ.set_tax_rate_pct(0, 60)); // Recortar ingresos para asegurar déficit claro
        CHECK(ctx, econ.set_nation_stock_safe(0, ResourceId::Money, 100));
        const NationalEconomy* ne = econ.nation_economy(0);
        CHECK(ctx, ne->balance < 0);
        CHECK(ctx, ne->forecast.forecast_7d_balance < 0);
        CHECK(ctx, ne->forecast.days_until_depletion[kMoney] >= 0);
        CHECK(ctx, ne->forecast.insolvency_risk != InsolvencyRisk::Healthy);

        // Avanzar hasta agotar la tesorería -> Insolvente, stock nunca negativo.
        sim.advance_by_seconds(kSecondsPerDay * 10);
        ne = econ.nation_economy(0);
        CHECK_EQ(ctx, ne->resources[kMoney].stock, static_cast<std::int64_t>(0));
        CHECK(ctx, ne->money_deficit_streak >= 1);
        CHECK(ctx, ne->forecast.insolvency_risk == InsolvencyRisk::Insolvent);
        CHECK_EQ(ctx, ne->forecast.insolvency_risk_score, 100);
    }

    // 4. Sliders reales de alimentos y energía: conservación exacta e impacto en reservas.
    {
        SimulationManager sim;
        EconomySystem econ;
        EconomyConfig cfg = {};
        cfg.overexpansion_free_provinces = 50U;
        cfg.base_consumption_per_province[kGrain] = 5;
        cfg.base_consumption_per_province[kFish]  = 5;
        cfg.base_consumption_per_province[kCoal]  = 4;
        cfg.base_consumption_per_province[kOil]   = 4;
        cfg.base_consumption_per_province[kGas]   = 2;
        make_env(cfg, sim, econ);

        const std::int64_t pcnt = static_cast<std::int64_t>(econ.nation_economy(0)->province_count);
        const std::int64_t food_pool = 10 * pcnt;
        const std::int64_t energy_pool = 10 * pcnt;

        // Probar 100% Grano / 0% Pesca
        CHECK(ctx, econ.set_food_consumption_slider(0, 100));
        const NationalEconomy* ne1 = econ.nation_economy(0);
        CHECK_EQ(ctx, ne1->resources[kGrain].consumption + ne1->resources[kFish].consumption, food_pool);
        CHECK_EQ(ctx, ne1->resources[kGrain].consumption, food_pool);
        CHECK_EQ(ctx, ne1->resources[kFish].consumption, static_cast<std::int64_t>(0));

        // Probar 20% Grano / 80% Pesca
        CHECK(ctx, econ.set_food_consumption_slider(0, 20));
        const NationalEconomy* ne2 = econ.nation_economy(0);
        CHECK_EQ(ctx, ne2->resources[kGrain].consumption + ne2->resources[kFish].consumption, food_pool);
        CHECK(ctx, ne2->resources[kFish].consumption > ne2->resources[kGrain].consumption);

        // Probar energía: 20% Carbón, 30% Petróleo, 50% Gas (suma exacta del pool)
        CHECK(ctx, econ.set_energy_consumption_sliders(0, 20, 30));
        const NationalEconomy* ne3 = econ.nation_economy(0);
        CHECK_EQ(ctx, ne3->sliders.coal_share_pct + ne3->sliders.oil_share_pct + ne3->sliders.gas_share_pct(), 100);
        CHECK_EQ(ctx, ne3->sliders.gas_share_pct(), 50);
        CHECK_EQ(ctx, ne3->resources[kCoal].consumption + ne3->resources[kOil].consumption + ne3->resources[kGas].consumption, energy_pool);
        CHECK(ctx, ne3->resources[kGas].consumption > ne3->resources[kCoal].consumption);

        // Comparar reservas reales tras 2 días con slider 100% Grano vs 0% Grano
        SimulationManager sim_a, sim_b;
        EconomySystem econ_a, econ_b;
        make_env(cfg, sim_a, econ_a);
        make_env(cfg, sim_b, econ_b);
        CHECK(ctx, econ_a.set_nation_stock_safe(0, ResourceId::Grain, 1000));
        CHECK(ctx, econ_a.set_nation_stock_safe(0, ResourceId::Fish, 1000));
        CHECK(ctx, econ_b.set_nation_stock_safe(0, ResourceId::Grain, 1000));
        CHECK(ctx, econ_b.set_nation_stock_safe(0, ResourceId::Fish, 1000));
        CHECK(ctx, econ_a.set_food_consumption_slider(0, 100));
        CHECK(ctx, econ_b.set_food_consumption_slider(0, 0));
        sim_a.advance_by_seconds(kSecondsPerDay * 2);
        sim_b.advance_by_seconds(kSecondsPerDay * 2);
        CHECK(ctx, econ_b.nation_economy(0)->resources[kGrain].stock > econ_a.nation_economy(0)->resources[kGrain].stock);
        CHECK(ctx, econ_a.nation_economy(0)->resources[kFish].stock > econ_b.nation_economy(0)->resources[kFish].stock);
    }

    // 5. Sliders de impuestos y racionamiento modifican ingresos, consumo, moral y eficiencia.
    {
        SimulationManager sim;
        EconomySystem econ;
        EconomyConfig cfg = {};
        cfg.overexpansion_free_provinces = 50U;
        make_env(cfg, sim, econ);

        const std::int64_t tax_100 = econ.nation_economy(0)->budget.tax_revenue;
        const std::int64_t grain_100 = econ.nation_economy(0)->resources[kGrain].consumption;

        CHECK(ctx, econ.set_tax_rate_pct(0, 140));
        CHECK(ctx, econ.nation_economy(0)->budget.tax_revenue > tax_100);
        CHECK(ctx, econ.nation_economy(0)->tax_morale_delta_day < 0);

        CHECK(ctx, econ.set_tax_rate_pct(0, 70));
        CHECK(ctx, econ.nation_economy(0)->budget.tax_revenue < tax_100);
        CHECK(ctx, econ.nation_economy(0)->tax_morale_delta_day > 0);

        CHECK(ctx, econ.set_rationing_pct(0, 60));
        CHECK(ctx, econ.nation_economy(0)->resources[kGrain].consumption < grain_100);
        CHECK(ctx, econ.nation_economy(0)->rationing_prod_penalty_pct > 0);
        CHECK(ctx, econ.nation_economy(0)->rationing_morale_delta_day < 0);
        CHECK(ctx, econ.nation_economy(0)->total_prod_efficiency_pct < 100);
    }

    // 6. Corrupción por sobreexpansión configurable y deducción registrada.
    {
        SimulationManager sim;
        EconomySystem econ;
        EconomyConfig cfg = {};
        cfg.overexpansion_free_provinces = 2U;
        cfg.corruption_per_extra_province_pct = 5;
        cfg.corruption_max_pct = 40;
        make_env(cfg, sim, econ);

        const NationalEconomy* ne = econ.nation_economy(0);
        CHECK(ctx, ne->province_count > 2U);
        CHECK(ctx, ne->budget.corruption_pct > 0);
        CHECK(ctx, ne->budget.corruption_loss > 0);
        CHECK_EQ(ctx, ne->income, ne->budget.gross_income - ne->budget.corruption_loss);
        CHECK(ctx, ne->corruption_prod_penalty_pct > 0);

        // Corrupción adicional externa se suma correctamente y se acota a max.
        const std::int32_t base_corr = ne->budget.corruption_pct;
        CHECK(ctx, econ.set_nation_extra_corruption_pct(0, 10));
        CHECK(ctx, econ.nation_economy(0)->budget.corruption_pct >= base_corr);
        sim.step_one_day();
        bool found_corr_tx = false;
        for (std::size_t i = 0; i < econ.transaction_log_count(); ++i) {
            if (const auto* tx = econ.recent_transaction(i)) {
                if (tx->kind == TransactionKind::Corruption && tx->nation_id == 0U && tx->delta < 0) {
                    found_corr_tx = true;
                    break;
                }
            }
        }
        CHECK(ctx, found_corr_tx);
    }

    // 7. Escasez prolongada -> penalizaciones crecientes -> recuperación económica.
    {
        SimulationManager sim;
        EconomySystem econ;
        EconomyConfig cfg = {};
        cfg.overexpansion_free_provinces = 50U;
        cfg.base_tax_per_province = 35;
        cfg.base_admin_expense_per_province = 10;
        cfg.base_consumption_per_province[kGas] = 10;
        make_env(cfg, sim, econ);

        CHECK(ctx, econ.set_energy_consumption_sliders(0, 0, 0)); // 100% Gas
        CHECK(ctx, econ.set_nation_stock_safe(0, ResourceId::Gas, 0));
        for (std::size_t r = 0; r < kResourceCount; ++r) {
            if (r != kGas) CHECK(ctx, econ.set_nation_stock_safe(0, static_cast<ResourceId>(r), 50000));
        }

        // 4 días de escasez sostenida de Gas
        sim.advance_by_seconds(kSecondsPerDay * 4);
        const NationalEconomy* ne_short = econ.nation_economy(0);
        CHECK(ctx, ne_short->resources[kGas].consecutive_shortages >= 3);
        CHECK(ctx, ne_short->shortage_prod_penalty_pct > 0);
        CHECK(ctx, ne_short->shortage_morale_penalty_day < 0);
        CHECK(ctx, ne_short->shortage_combat_penalty_pct > 0);
        CHECK(ctx, ne_short->total_prod_efficiency_pct < 100);
        CHECK(ctx, ne_short->economic_health_pct < 100);
        const std::int64_t eff_during_shortage = ne_short->resources[kGrain].production;

        // Recuperación: reabastecer Gas y cambiar consumo fuera de Gas
        CHECK(ctx, econ.set_energy_consumption_sliders(0, 50, 50));
        CHECK(ctx, econ.set_nation_stock_safe(0, ResourceId::Gas, 5000));
        sim.step_one_day();
        const NationalEconomy* ne_rec = econ.nation_economy(0);
        CHECK_EQ(ctx, ne_rec->resources[kGas].consecutive_shortages, 0);
        CHECK_EQ(ctx, ne_rec->shortage_prod_penalty_pct, 0);
        CHECK_EQ(ctx, ne_rec->shortage_morale_penalty_day, 0);
        CHECK_EQ(ctx, ne_rec->shortage_combat_penalty_pct, 0);
        CHECK(ctx, ne_rec->recovery_cycles >= 1ULL);
        CHECK_EQ(ctx, ne_rec->total_prod_efficiency_pct, 100);
        CHECK(ctx, ne_rec->resources[kGrain].production >= eff_during_shortage);
    }

    // 8. Serialización binaria ECO1 v2 (incluye sliders, presupuesto, corrupción y rachas).
    {
        SimulationManager sim;
        EconomySystem econ;
        EconomyConfig cfg = {};
        cfg.overexpansion_free_provinces = 3U;
        make_env(cfg, sim, econ);

        CHECK(ctx, econ.set_food_consumption_slider(0, 35));
        CHECK(ctx, econ.set_energy_consumption_sliders(0, 40, 20));
        CHECK(ctx, econ.set_tax_rate_pct(0, 125));
        CHECK(ctx, econ.set_rationing_pct(0, 85));
        CHECK(ctx, econ.set_nation_extra_corruption_pct(0, 7));

        std::array<std::int64_t, kResourceCount> build_cost = {};
        build_cost[kMoney] = 50;
        std::array<std::int64_t, kResourceCount> unit_cost = {};
        unit_cost[kMoney] = 30;
        CHECK(ctx, econ.spend_resources(0, build_cost, sim.current_time(), 101ULL, TransactionKind::Construction));
        CHECK(ctx, econ.spend_resources(0, unit_cost, sim.current_time(), 102ULL, TransactionKind::UnitProduction));
        CHECK_EQ(ctx, econ.nation_economy(0)->budget.construction_spent_cycle, static_cast<std::int64_t>(50));
        CHECK_EQ(ctx, econ.nation_economy(0)->budget.production_spent_cycle, static_cast<std::int64_t>(30));

        sim.advance_by_seconds(kSecondsPerDay * 2);
        const std::uint64_t chk_before = econ.compute_checksum();

        std::vector<std::uint8_t> blob;
        CHECK(ctx, econ.export_binary(blob));
        CHECK(ctx, blob.size() > 64U);

        SimulationManager sim2;
        EconomySystem econ2;
        make_env(cfg, sim2, econ2);
        CHECK(ctx, econ2.import_binary(blob.data(), blob.size()));
        CHECK_EQ(ctx, econ2.compute_checksum(), chk_before);
        CHECK_EQ(ctx, econ2.nation_economy(0)->sliders.grain_share_pct, 35);
        CHECK_EQ(ctx, econ2.nation_economy(0)->sliders.coal_share_pct, 40);
        CHECK_EQ(ctx, econ2.nation_economy(0)->sliders.gas_share_pct(), 40);
        CHECK_EQ(ctx, econ2.nation_economy(0)->sliders.tax_rate_pct, 125);
        CHECK_EQ(ctx, econ2.nation_economy(0)->sliders.rationing_pct, 85);
        CHECK_EQ(ctx, econ2.nation_economy(0)->extra_corruption_pct, 7);
    }

    platform::shutdown();
}

void test_economy_darkest_hour_ic_reserves_and_crisis(TestContext& ctx) {
    using namespace engine::economy;
    using namespace engine::simulation;

    CHECK(ctx, platform::initialize());

    const world::WorldMap map = make_test_world(1908ULL);
    CHECK(ctx, !map.provinces.empty());

    constexpr std::size_t kWood  = static_cast<std::size_t>(ResourceId::Wood);
    constexpr std::size_t kIron  = static_cast<std::size_t>(ResourceId::Iron);
    constexpr std::size_t kCoal  = static_cast<std::size_t>(ResourceId::Coal);
    constexpr std::size_t kGas   = static_cast<std::size_t>(ResourceId::Gas);
    constexpr std::size_t kMoney = static_cast<std::size_t>(ResourceId::Money);

    auto make_dh_config = []() {
        EconomyConfig cfg = {};
        cfg.overexpansion_free_provinces = 50U;
        cfg.ic_consume_raw_materials = true;
        cfg.cg_generates_money = true;
        cfg.enable_emergency_debt = true;
        cfg.base_ic_per_province = 2;
        cfg.ic_per_factory_level = 4;
        cfg.ic_coal_per_10 = 10;
        cfg.ic_iron_per_10 = 5;
        cfg.ic_wood_per_10 = 3;
        cfg.ic_oil_per_10 = 0;
        cfg.ic_gas_per_10 = 2;
        cfg.cg_money_per_ic = 5;
        cfg.supplies_per_ic = 8;
        cfg.initial_supplies_stock = 200;
        cfg.cg_peace_demand_pct = 26;
        cfg.cg_war_demand_pct = 14;
        cfg.min_reserve_days = 3;
        cfg.desired_reserve_days = 10;
        cfg.max_reserve_days = 30;
        cfg.war_reserve_bonus_pct = 50;
        cfg.debt_daily_interest_pct = 2;
        cfg.max_debt_income_days = 10;
        return cfg;
    };

    auto make_env = [&](const EconomyConfig& cfg, SimulationManager& sim, EconomySystem& econ) {
        SimulationConfig scfg = {};
        scfg.rng_seed = 19081914ULL;
        scfg.start_paused = true;
        scfg.enable_calendar_markers = false;
        sim.initialize(scfg);
        CHECK(ctx, econ.initialize(map, sim, cfg).is_ok());
    };

    // 1. Capacidad Industrial, sliders que suman exactamente 100%, candados y efectos reales.
    {
        SimulationManager sim;
        EconomySystem econ;
        EconomyConfig cfg = make_dh_config();
        make_env(cfg, sim, econ);
        for (std::size_t r = 0; r < kResourceCount; ++r) {
            CHECK(ctx, econ.set_nation_stock_safe(0, static_cast<ResourceId>(r), 50000));
        }
        CHECK(ctx, econ.set_nation_industrial_base(0, 5, 3, 400));
        CHECK(ctx, econ.set_nation_military_load(0, 2, 120, 3, false));

        const NationalEconomy* ne = econ.nation_economy(0);
        const std::int32_t expected_base_ic = static_cast<std::int32_t>(ne->province_count) * 2 + 5 * 4;
        CHECK_EQ(ctx, ne->ic.base_ic, expected_base_ic);
        CHECK_EQ(ctx, ne->ic.raw_material_throttle_pct, 100);
        CHECK_EQ(ctx, ne->ic.effective_ic, expected_base_ic);
        CHECK(ctx, ne->ic.needed_ic[static_cast<std::size_t>(IcCategory::Production)] == 3 * 4 + 2 * 3);
        CHECK(ctx, ne->ic.needed_ic[static_cast<std::size_t>(IcCategory::Reinforcements)] > 0);
        CHECK(ctx, ne->ic.needed_ic[static_cast<std::size_t>(IcCategory::Upgrades)] > 0);

        // Exceso de reservas detectado frente al umbral máximo dinámico.
        CHECK(ctx, ne->forecast.reserve_status[kCoal] == ReserveStatus::Excess);
        CHECK(ctx, ne->forecast.critical_reserve[kCoal] < ne->forecast.desired_reserve[kCoal]);
        CHECK(ctx, ne->forecast.desired_reserve[kCoal] < ne->forecast.max_reserve[kCoal]);
        CHECK_EQ(ctx, ne->forecast.minimum_reserve_target[kCoal], ne->forecast.critical_reserve[kCoal]);

        // Candado + slider manual: suma exacta 100% y sin alterar la categoría bloqueada.
        CHECK(ctx, econ.set_ic_slider(0, IcCategory::ConsumerGoods, 50));
        CHECK(ctx, econ.set_ic_slider_locked(0, IcCategory::ConsumerGoods, true));
        CHECK(ctx, econ.set_ic_slider(0, IcCategory::Production, 40));
        ne = econ.nation_economy(0);
        CHECK_EQ(ctx, ne->ic_sliders.share_pct[static_cast<std::size_t>(IcCategory::ConsumerGoods)], 50);
        std::int32_t sum_pct = 0;
        std::int32_t sum_alloc = 0;
        for (std::size_t c = 0; c < kIcCategoryCount; ++c) {
            sum_pct += ne->ic_sliders.share_pct[c];
            sum_alloc += ne->ic.allocated_ic[c];
        }
        CHECK_EQ(ctx, sum_pct, 100);
        CHECK_EQ(ctx, sum_alloc, ne->ic.effective_ic);

        const std::int64_t cg_rev_high = ne->budget.consumer_goods_revenue;
        CHECK(ctx, econ.set_ic_slider_locked(0, IcCategory::ConsumerGoods, false));
        CHECK(ctx, econ.set_ic_slider(0, IcCategory::ConsumerGoods, 5));
        ne = econ.nation_economy(0);
        CHECK(ctx, ne->budget.consumer_goods_revenue < cg_rev_high);
        CHECK(ctx, ne->ic.dissent_delta_day > 0);
        sim.step_one_day();
        CHECK(ctx, econ.nation_economy(0)->ic.dissent_pct > 0);

        // Subir Bienes de consumo por encima de demanda baja el disenso.
        CHECK(ctx, econ.set_ic_slider(0, IcCategory::ConsumerGoods, 80));
        CHECK(ctx, econ.nation_economy(0)->ic.dissent_delta_day < 0);
    }

    // 2. Escasez de Carbón e Hierro: estrangula CI real (sin producción gratuita).
    {
        SimulationManager sim;
        EconomySystem econ;
        EconomyConfig cfg = make_dh_config();
        make_env(cfg, sim, econ);
        for (std::size_t r = 0; r < kResourceCount; ++r) {
            CHECK(ctx, econ.set_nation_stock_safe(0, static_cast<ResourceId>(r), 50000));
        }
        CHECK(ctx, econ.set_nation_industrial_base(0, 10, 2, 200));
        const std::int32_t full_ic = econ.nation_economy(0)->ic.effective_ic;
        CHECK(ctx, full_ic > 30);

        // Escasez de Carbón.
        CHECK(ctx, econ.set_nation_stock_safe(0, ResourceId::Coal, 0));
        CHECK(ctx, econ.set_province_modifier_pct(0, 100));
        const NationalEconomy* ne_coal = econ.nation_economy(0);
        if (ne_coal->resources[kCoal].production <
            ne_coal->resources[kCoal].base_consumption + ne_coal->ic.raw_input_demand[kCoal]) {
            CHECK(ctx, ne_coal->ic.raw_material_throttle_pct < 100);
            CHECK(ctx, ne_coal->ic.limiting_resource == ResourceId::Coal);
            CHECK(ctx, ne_coal->ic.effective_ic < full_ic);
        }

        // Restablecer Carbón y provocar escasez de Hierro.
        CHECK(ctx, econ.set_nation_stock_safe(0, ResourceId::Coal, 50000));
        CHECK(ctx, econ.set_nation_stock_safe(0, ResourceId::Iron, 0));
        const NationalEconomy* ne_iron = econ.nation_economy(0);
        if (ne_iron->resources[kIron].production <
            ne_iron->resources[kIron].base_consumption + ne_iron->ic.raw_input_demand[kIron]) {
            CHECK(ctx, ne_iron->ic.raw_material_throttle_pct < 100);
            CHECK(ctx, ne_iron->ic.limiting_resource == ResourceId::Iron);
            CHECK(ctx, ne_iron->ic.effective_ic < full_ic);
        }
    }

    // 3. Situación de guerra: reduce demanda civil de Bienes de consumo y amplía reservas objetivo.
    {
        SimulationManager sim;
        EconomySystem econ;
        EconomyConfig cfg = make_dh_config();
        make_env(cfg, sim, econ);
        for (std::size_t r = 0; r < kResourceCount; ++r) {
            CHECK(ctx, econ.set_nation_stock_safe(0, static_cast<ResourceId>(r), 5000));
        }
        CHECK(ctx, econ.set_nation_industrial_base(0, 8, 1, 100));
        CHECK(ctx, econ.set_nation_military_load(0, 0, 0, 0, false));
        const std::int64_t peace_crit = econ.nation_economy(0)->forecast.critical_reserve[kCoal];
        const std::int32_t peace_cg = econ.nation_economy(0)->ic.needed_ic[static_cast<std::size_t>(IcCategory::ConsumerGoods)];

        CHECK(ctx, econ.set_nation_military_load(0, 0, 0, 0, true));
        const std::int64_t war_crit = econ.nation_economy(0)->forecast.critical_reserve[kCoal];
        const std::int32_t war_cg = econ.nation_economy(0)->ic.needed_ic[static_cast<std::size_t>(IcCategory::ConsumerGoods)];
        CHECK(ctx, war_crit > peace_crit);
        CHECK(ctx, war_cg < peace_cg);
    }

    // 4. Déficit monetario, deuda de emergencia acotada con interés real, crisis progresiva y recuperación.
    {
        SimulationManager sim;
        EconomySystem econ;
        EconomyConfig cfg = make_dh_config();
        cfg.base_tax_per_province = 16;
        cfg.base_admin_expense_per_province = 10;
        cfg.cg_money_per_ic = 2; // Déficit real con gasto militar alto, recuperable al recortar gasto
        make_env(cfg, sim, econ);
        for (std::size_t r = 0; r < kResourceCount; ++r) {
            CHECK(ctx, econ.set_nation_stock_safe(0, static_cast<ResourceId>(r), 10000));
        }
        CHECK(ctx, econ.set_nation_stock_safe(0, ResourceId::Money, 20));
        std::array<std::int64_t, kResourceCount> big_mil = {};
        big_mil[kMoney] = 150;
        CHECK(ctx, econ.set_military_upkeep(0, big_mil));

        // Avanzar varios días para caer en deuda con interés real y escalar etapas de crisis.
        sim.advance_by_seconds(kSecondsPerDay * 4);
        const NationalEconomy* ne_debt = econ.nation_economy(0);
        CHECK_EQ(ctx, ne_debt->resources[kMoney].stock, static_cast<std::int64_t>(0));
        CHECK(ctx, ne_debt->crisis.debt_balance > 0);
        CHECK(ctx, ne_debt->crisis.debt_balance <= ne_debt->crisis.max_debt_limit);
        CHECK(ctx, ne_debt->budget.debt_interest_expense > 0);
        CHECK(ctx, ne_debt->crisis.stage >= CrisisStage::SuspendOptionalExpenses);

        const std::int64_t debt_before_recovery = ne_debt->crisis.debt_balance;
        // Recuperación fiscal: reducir gasto militar excesivo y subir impuestos -> el superávit amortiza la deuda.
        std::array<std::int64_t, kResourceCount> low_mil = {};
        low_mil[kMoney] = 5;
        CHECK(ctx, econ.set_military_upkeep(0, low_mil));
        CHECK(ctx, econ.set_tax_rate_pct(0, 150));
        CHECK(ctx, econ.set_ic_slider(0, IcCategory::ConsumerGoods, 90));
        sim.advance_by_seconds(kSecondsPerDay * 5);
        const NationalEconomy* ne_rec = econ.nation_economy(0);
        CHECK(ctx, ne_rec->crisis.debt_balance < debt_before_recovery);
        CHECK(ctx, ne_rec->balance > 0);
    }

    // 5. Serialización ECO1 v3 preserva sliders CI, disenso, suministros, política de reservas y deuda.
    {
        SimulationManager sim;
        EconomySystem econ;
        EconomyConfig cfg = make_dh_config();
        make_env(cfg, sim, econ);
        CHECK(ctx, econ.set_nation_industrial_base(0, 6, 2, 250));
        CHECK(ctx, econ.set_nation_military_load(0, 1, 80, 2, true));
        CHECK(ctx, econ.set_nation_reserve_days(0, 5, 14, 40));
        CHECK(ctx, econ.set_ic_slider(0, IcCategory::Supplies, 35));
        CHECK(ctx, econ.set_ic_slider_locked(0, IcCategory::Supplies, true));
        sim.advance_by_seconds(kSecondsPerDay * 2);

        const std::uint64_t chk = econ.compute_checksum();
        std::vector<std::uint8_t> blob;
        CHECK(ctx, econ.export_binary(blob));

        SimulationManager sim2;
        EconomySystem econ2;
        make_env(cfg, sim2, econ2);
        CHECK(ctx, econ2.import_binary(blob.data(), blob.size()));
        CHECK_EQ(ctx, econ2.compute_checksum(), chk);
        CHECK_EQ(ctx, econ2.nation_economy(0)->ic.factory_levels, 6);
        CHECK_EQ(ctx, econ2.nation_economy(0)->ic.at_war, true);
        CHECK_EQ(ctx, econ2.nation_economy(0)->reserve_policy.desired_days, 14);
        CHECK_EQ(ctx, econ2.nation_economy(0)->ic_sliders.locked[static_cast<std::size_t>(IcCategory::Supplies)], true);
        CHECK_EQ(ctx, econ2.nation_economy(0)->ic_sliders.share_pct[static_cast<std::size_t>(IcCategory::Supplies)], 35);
    }

    (void)kWood;
    (void)kGas;
    platform::shutdown();
}

} // namespace engine::tests
