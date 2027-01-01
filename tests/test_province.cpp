#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "engine/ai/ai_manager.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/geo/scenario_save.hpp"
#include "engine/military/military_system.hpp"
#include "engine/province/iso_city_renderer.hpp"
#include "engine/province/province_manager.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/world/world_generator.hpp"
#include "tests/test_harness.hpp"

namespace engine::tests {

namespace {

struct ProvinceSandbox {
    world::WorldMap world;
    simulation::SimulationManager sim;
    economy::EconomySystem econ;
    military::MilitarySystem mil;
    ai::AIManager ai;
    province::ProvinceManager pm;

    bool init(std::int32_t start_year, std::uint64_t seed = 8443ULL, bool boost_res = true,
              std::function<void(world::WorldMap&)> mutate_world = nullptr) {
        world::GenerationParams gp;
        gp.seed = seed;
        gp.width = 640;
        gp.height = 304;
        if (!world::generate_world(gp, world).is_ok()) {
            return false;
        }
        if (mutate_world) {
            mutate_world(world);
        }
        simulation::SimulationConfig sc;
        sc.start_date = simulation::WorldDate{start_year, 1, 1, 0, 0, 0};
        sc.rng_seed = 19081914ULL ^ seed;
        sc.start_paused = false;
        sim.initialize(sc);

        economy::EconomyConfig ec;
        if (!econ.initialize(world, sim, ec).is_ok()) {
            return false;
        }
        if (boost_res) {
            const std::array<std::int64_t, economy::kResourceCount> grant = {
                50000, 50000, 50000, 50000, 50000, 50000, 50000, 500000};
            for (std::size_t n = 0; n < world.nations.size(); ++n) {
                econ.refund_resources(static_cast<std::uint8_t>(n), grant, sim.current_time());
            }
        }
        if (!mil.initialize(world, sim, econ, military::make_default_military_config(),
                            nullptr, nullptr, true).is_ok()) {
            return false;
        }
        ai::AIConfig ac;
        if (!ai.initialize(world, sim, econ, mil, ac, 0U).is_ok()) {
            return false;
        }
        province::ProvinceConfig pc;
        return pm.initialize(world, sim, econ, mil, &ai.diplomacy(), &ai.intelligence(), nullptr, pc).is_ok();
    }

    std::uint16_t find_owned_province(
        std::uint8_t nation_id,
        bool want_coastal,
        bool exclude_capital = true) const noexcept {
        for (std::uint16_t pid : world.nations[nation_id].provinces) {
            if (exclude_capital && pm.is_province_capital(pid)) continue;
            if (world.provinces[pid].is_coastal == want_coastal) {
                return pid;
            }
        }
        for (std::uint16_t pid : world.nations[nation_id].provinces) {
            if (world.provinces[pid].is_coastal == want_coastal) {
                return pid;
            }
        }
        return world::kNoProvince;
    }
};

} // namespace

void test_province_ten_categories_and_building_lifecycle(TestContext& ctx) {
    ProvinceSandbox sb;
    CHECK(ctx, sb.init(1914));
    CHECK(ctx, sb.world.nations.size() >= 2U);

    const std::uint8_t nation = 0U;
    const std::uint16_t cap_pid = sb.pm.nation_capital(nation);
    CHECK(ctx, cap_pid != world::kNoProvince);
    CHECK(ctx, sb.pm.is_province_capital(cap_pid));

    std::uint16_t coastal_pid = sb.find_owned_province(nation, true);
    std::uint16_t interior_pid = sb.find_owned_province(nation, false);
    if (interior_pid == world::kNoProvince) interior_pid = cap_pid;
    CHECK(ctx, coastal_pid != world::kNoProvince);

    // 1) Provincia vacía: parcela 0 ocupada (ayuntamiento), parcelas 1..7 vacías al inicio
    {
        const auto* st = sb.pm.province_state(interior_pid);
        CHECK(ctx, st != nullptr);
        CHECK(ctx, st->slots[0].occupied);
        CHECK_EQ(ctx, sb.pm.operational_building_count(interior_pid), 0);
        // Parcela 0 no se puede demoler
        CHECK(ctx, !sb.pm.demolish_building(nation, interior_pid, 0).is_ok());
    }

    // 2) Construcción inicial, cola FIFO, cancelación activa (75%) y cancelación en cola (100%)
    std::string reason;
    const auto* ne_before = sb.econ.nation_economy(nation);
    const std::int64_t money_before = ne_before->resources[static_cast<std::size_t>(economy::ResourceId::Money)].stock;
    const auto err_start = sb.pm.start_building(nation, interior_pid, 1U, province::BuildingType::RecruitingOffice, &reason);
    CHECK(ctx, err_start.is_ok());
    CHECK(ctx, sb.pm.has_active_construction(interior_pid));

    // Encolar obra en parcela 2 y parcela 3
    CHECK(ctx, sb.pm.start_building(nation, interior_pid, 2U, province::BuildingType::Barracks, &reason).is_ok());
    CHECK(ctx, sb.pm.start_building(nation, interior_pid, 3U, province::BuildingType::Factory, &reason).is_ok());
    CHECK_EQ(ctx, sb.pm.total_pending_constructions(interior_pid), std::size_t{3});

    // Cancelar la obra en cola (parcela 3) debe devolver 100% de su coste
    const std::int64_t money_after_queues =
        sb.econ.nation_economy(nation)->resources[static_cast<std::size_t>(economy::ResourceId::Money)].stock;
    const auto fac_cost = sb.pm.calculate_build_cost(province::BuildingType::Factory, 1U);
    const auto* st_q = sb.pm.province_state(interior_pid);
    CHECK(ctx, st_q->construction_queue.size() == 2U);
    const std::uint32_t qid3 = st_q->construction_queue[1].queue_id;
    CHECK(ctx, sb.pm.cancel_construction(nation, interior_pid, 3U, qid3).is_ok());
    const std::int64_t money_after_q_cancel =
        sb.econ.nation_economy(nation)->resources[static_cast<std::size_t>(economy::ResourceId::Money)].stock;
    CHECK_EQ(ctx, money_after_q_cancel - money_after_queues,
             fac_cost[static_cast<std::size_t>(economy::ResourceId::Money)]);

    // Cancelar obra activa (parcela 1) devuelve 75% y promueve automáticamente parcela 2 (Barracks)
    const auto rec_cost = sb.pm.calculate_build_cost(province::BuildingType::RecruitingOffice, 1U);
    CHECK(ctx, sb.pm.cancel_construction(nation, interior_pid, 1U, 0U).is_ok());
    const std::int64_t money_after_active_cancel =
        sb.econ.nation_economy(nation)->resources[static_cast<std::size_t>(economy::ResourceId::Money)].stock;
    CHECK_EQ(ctx, money_after_active_cancel - money_after_q_cancel,
             (rec_cost[static_cast<std::size_t>(economy::ResourceId::Money)] * 75LL) / 100LL);
    CHECK(ctx, sb.pm.find_parcel(interior_pid, 2U)->state == province::BuildingState::UnderConstruction);
    CHECK(ctx, money_before > 0);

    // Completar Barracks Nv 1 y mejorar a Nv 2
    sb.sim.advance_by_seconds(simulation::kSecondsPerDay * 2);
    CHECK_EQ(ctx, sb.pm.building_level(interior_pid, province::BuildingType::Barracks), std::uint8_t{1});
    CHECK(ctx, sb.pm.upgrade_building(nation, interior_pid, 2U).is_ok());
    sb.sim.advance_by_seconds(simulation::kSecondsPerDay * 2);
    CHECK_EQ(ctx, sb.pm.building_level(interior_pid, province::BuildingType::Barracks), std::uint8_t{2});

    // 3) Provincia industrial con Fábrica + Ferrocarril y efecto real sobre economía
    const auto* pe_before_ind = sb.econ.province_economy(interior_pid);
    const std::int32_t mod_before_ind = pe_before_ind->modifier_pct;
    CHECK(ctx, sb.pm.start_building(nation, interior_pid, 3U, province::BuildingType::Factory).is_ok());
    sb.sim.advance_by_seconds(simulation::kSecondsPerDay * 3);
    CHECK_EQ(ctx, sb.pm.building_level(interior_pid, province::BuildingType::Factory), std::uint8_t{1});
    CHECK(ctx, sb.pm.start_building(nation, interior_pid, 5U, province::BuildingType::Railroad).is_ok());
    sb.sim.advance_by_seconds(simulation::kSecondsPerDay * 4);
    CHECK_EQ(ctx, sb.pm.building_level(interior_pid, province::BuildingType::Railroad), std::uint8_t{1});
    CHECK(ctx, sb.mil.province_infrastructure(interior_pid)->has_railroad);
    CHECK(ctx, sb.econ.province_economy(interior_pid)->modifier_pct > mod_before_ind);

    // Demoler oficina de reclutamiento tras construirla y probar bloqueo por baja moral (<25%)
    CHECK(ctx, sb.pm.start_building(nation, interior_pid, 1U, province::BuildingType::RecruitingOffice).is_ok());
    sb.sim.advance_by_seconds(simulation::kSecondsPerDay);
    CHECK_EQ(ctx, sb.pm.building_level(interior_pid, province::BuildingType::RecruitingOffice), std::uint8_t{1});
    CHECK(ctx, sb.pm.set_province_morale_for_test(interior_pid, 20));
    CHECK(ctx, !sb.pm.demolish_building(nation, interior_pid, 1U).is_ok()); // Moral < 25% bloquea demolición
    CHECK(ctx, sb.pm.set_province_morale_for_test(interior_pid, 80));
    const std::int64_t m_pre_dem =
        sb.econ.nation_economy(nation)->resources[static_cast<std::size_t>(economy::ResourceId::Money)].stock;
    CHECK(ctx, sb.pm.demolish_building(nation, interior_pid, 1U).is_ok());
    const std::int64_t m_post_dem =
        sb.econ.nation_economy(nation)->resources[static_cast<std::size_t>(economy::ResourceId::Money)].stock;
    CHECK_EQ(ctx, m_post_dem - m_pre_dem,
             (rec_cost[static_cast<std::size_t>(economy::ResourceId::Money)] * 40LL) / 100LL);
    CHECK_EQ(ctx, sb.pm.building_level(interior_pid, province::BuildingType::RecruitingOffice), std::uint8_t{0});

    // 4) Puerto en provincia costera + sincronización bidireccional con MilitarySystem
    // Ferrocarril en provincia interior no acepta Puerto en parcela 6
    CHECK(ctx, !sb.pm.can_build_in_parcel(nation, coastal_pid, 5U, province::BuildingType::Harbor));
    // Provincia costera construye Puerto desde MilitarySystem y se refleja en parcela 6
    CHECK(ctx, sb.mil.order_harbor_construction(nation, coastal_pid).is_ok());
    sb.pm.sync_infrastructure_from_military(coastal_pid);
    CHECK(ctx, sb.pm.find_parcel(coastal_pid, 6U)->state == province::BuildingState::UnderConstruction);
    sb.sim.advance_by_seconds(simulation::kSecondsPerDay * 4);
    CHECK_EQ(ctx, sb.pm.building_level(coastal_pid, province::BuildingType::Harbor), std::uint8_t{1});

    // 5) Fortaleza + daño de batalla + reparación + reducción defensiva + ocultación en Inteligencia
    std::uint16_t fort_pid = coastal_pid;
    for (std::uint16_t cand : sb.world.nations[nation].provinces) {
        if (cand == interior_pid) continue;
        bool borders_n1 = false;
        for (const auto& nb : sb.world.provinces[cand].neighbors) {
            if (sb.world.provinces[nb.province_id].nation_id == 1U) { borders_n1 = true; break; }
        }
        if (borders_n1 && !sb.mil.armies_in_province(cand).empty()) {
            fort_pid = cand;
            break;
        }
    }
    sb.ai.diplomacy().set_relation_direct(0U, 1U, ai::DiplomaticState::Neutral, 0, 50);
    CHECK(ctx, sb.pm.start_building(nation, fort_pid, 4U, province::BuildingType::Fortress).is_ok());
    sb.sim.advance_by_seconds(simulation::kSecondsPerDay * 2);
    CHECK(ctx, sb.pm.upgrade_building(nation, fort_pid, 4U).is_ok());
    sb.sim.advance_by_seconds(simulation::kSecondsPerDay * 2);
    CHECK(ctx, sb.pm.building_level(fort_pid, province::BuildingType::Fortress) == std::uint8_t{2});
    CHECK(ctx, sb.pm.fortress_damage_reduction_pct(fort_pid) >= 75);
    CHECK_EQ(ctx, sb.pm.fortress_concealment_level(fort_pid), 2);
    sb.ai.diplomacy().set_relation_direct(0U, 1U, ai::DiplomaticState::Neutral, 0, 50);
    sb.ai.intelligence().refresh_nation_intel(1U, sb.sim.current_time());
    const auto* f_pi = sb.ai.intelligence().province_intel(1U, fort_pid);
    CHECK(ctx, f_pi != nullptr);
    CHECK_EQ(ctx, f_pi->estimated_units, 0);

    // Daño colateral sobre fortaleza reduce integridad y luego se repara al 100%
    sb.pm.on_province_battle_damage(fort_pid, 360, sb.sim.current_time());
    const auto* dmg_slot = sb.pm.find_parcel(fort_pid, 4U);
    CHECK(ctx, dmg_slot != nullptr && dmg_slot->integrity_pct < 100);
    CHECK(ctx, dmg_slot->state == province::BuildingState::Damaged);
    CHECK(ctx, sb.pm.repair_building(nation, fort_pid, 4U).is_ok());
    sb.sim.advance_by_seconds(simulation::kSecondsPerDay * 2);
    CHECK_EQ(ctx, sb.pm.find_parcel(fort_pid, 4U)->integrity_pct, 100);
    CHECK(ctx, sb.pm.find_parcel(fort_pid, 4U)->state == province::BuildingState::Operational);

    // 6) Categoría agrícola / reserva alimentaria y mantenimiento de Cuartel en Grano (Fábrica sin coste)
    const auto* ne_upkeep = sb.econ.nation_economy(nation);
    CHECK(ctx, ne_upkeep->building_upkeep[static_cast<std::size_t>(economy::ResourceId::Grain)] >= 4); // Cuartel Nv 2 = 4 Grano
    CHECK(ctx, ne_upkeep->building_upkeep[static_cast<std::size_t>(economy::ResourceId::Coal)] == 0);  // Fábrica Nv 1 sin coste
    CHECK(ctx, ne_upkeep->building_upkeep[static_cast<std::size_t>(economy::ResourceId::Gas)] == 0);   // Fábrica Nv 1 sin coste
}

void test_province_chronology_morale_capitals_iso_and_save(TestContext& ctx) {
    // A. Cronología histórica 1908 vs 1911 vs 1914
    {
        ProvinceSandbox sb1908;
        CHECK(ctx, sb1908.init(1908));
        const std::uint8_t n = 0U;
        const std::uint16_t pid = sb1908.pm.nation_capital(n);
        std::string reason;
        // En 1908 el Aeródromo (1911+) está bloqueado
        CHECK(ctx, !sb1908.pm.can_build_in_parcel(n, pid, 7U, province::BuildingType::Aerodrome, &reason));
        // En 1908 el Carro Blindado (1910+), Caza (1912+), Bombardero (1914+), Tanque (1916+), Acorazado (1909+) están bloqueados
        CHECK(ctx, !sb1908.mil.order_unit_production(n, pid, military::UnitType::ArmoredCar, 1).is_ok());
        CHECK(ctx, !sb1908.mil.order_unit_production(n, pid, military::UnitType::Fighter, 1).is_ok());
        CHECK(ctx, !sb1908.mil.order_unit_production(n, pid, military::UnitType::Tank, 1).is_ok());
        CHECK(ctx, !sb1908.mil.order_unit_production(n, pid, military::UnitType::Battleship, 1).is_ok());
        // La Infantería en 1908 sí está disponible; Oficina habilita ritmo base y Cuartel Nv 1 acelera +50%
        CHECK(ctx, sb1908.pm.start_building(n, pid, 1U, province::BuildingType::RecruitingOffice).is_ok());
        sb1908.sim.advance_by_seconds(simulation::kSecondsPerDay);
        std::int64_t eff_no_bar = 0;
        CHECK(ctx, sb1908.pm.can_recruit_unit_in_province(n, pid, military::UnitType::Infantry, 10000, eff_no_bar));
        CHECK(ctx, sb1908.pm.start_building(n, pid, 2U, province::BuildingType::Barracks).is_ok());
        sb1908.sim.advance_by_seconds(simulation::kSecondsPerDay * 2);
        std::int64_t eff_with_bar = 0;
        CHECK(ctx, sb1908.pm.can_recruit_unit_in_province(n, pid, military::UnitType::Infantry, 10000, eff_with_bar));
        CHECK(ctx, eff_with_bar < eff_no_bar);
    }

    {
        ProvinceSandbox sb1911;
        CHECK(ctx, sb1911.init(1911));
        const std::uint8_t n = 0U;
        const std::uint16_t pid = sb1911.pm.nation_capital(n);
        // En 1911 el Aeródromo SÍ se puede construir, pero el Caza (1912+) sigue bloqueado
        CHECK(ctx, sb1911.pm.start_building(n, pid, 7U, province::BuildingType::Aerodrome).is_ok());
        sb1911.sim.advance_by_seconds(simulation::kSecondsPerDay * 2);
        CHECK_EQ(ctx, sb1911.pm.building_level(pid, province::BuildingType::Aerodrome), std::uint8_t{1});
        CHECK(ctx, !sb1911.mil.order_unit_production(n, pid, military::UnitType::Fighter, 1).is_ok());
    }

    // B. 1914: Aeródromo + Fábrica Nv 3 desbloquean Cazas y Bombarderos, moral, capitales y guardado v2
    ProvinceSandbox sb;
    CHECK(ctx, sb.init(1914));
    const std::uint8_t nation = 0U;
    const std::uint16_t pid = sb.pm.nation_capital(nation);

    CHECK(ctx, sb.pm.start_building(nation, pid, 7U, province::BuildingType::Aerodrome).is_ok());
    CHECK(ctx, sb.pm.start_building(nation, pid, 3U, province::BuildingType::Factory).is_ok());
    sb.sim.advance_by_seconds(simulation::kSecondsPerDay * 3);
    CHECK(ctx, sb.pm.upgrade_building(nation, pid, 3U).is_ok());
    sb.sim.advance_by_seconds(simulation::kSecondsPerDay * 3);
    CHECK(ctx, sb.pm.upgrade_building(nation, pid, 3U).is_ok());
    sb.sim.advance_by_seconds(simulation::kSecondsPerDay * 3);
    CHECK_EQ(ctx, sb.pm.building_level(pid, province::BuildingType::Factory), std::uint8_t{3});
    CHECK(ctx, sb.mil.order_unit_production(nation, pid, military::UnitType::Fighter, 1).is_ok());
    CHECK(ctx, sb.mil.order_unit_production(nation, pid, military::UnitType::Bomber, 1).is_ok());

    // Traslado manual de capital ($150) y caída de capital con saqueo y reubicación
    const std::uint16_t alt_pid = sb.find_owned_province(nation, false, true);
    if (alt_pid != world::kNoProvince && alt_pid != pid) {
        CHECK(ctx, sb.pm.move_capital(nation, alt_pid).is_ok());
        CHECK_EQ(ctx, sb.pm.nation_capital(nation), alt_pid);
        CHECK(ctx, !sb.pm.is_province_capital(pid));
        CHECK(ctx, sb.pm.is_province_capital(alt_pid));
    }

    // Simular caída de capital de nación 1 -> nación 0
    if (sb.world.nations.size() >= 2U && sb.world.nations[1].provinces.size() >= 2U) {
        const std::uint16_t n1_cap = sb.pm.nation_capital(1U);
        const std::int64_t n1_money_pre =
            sb.econ.nation_economy(1U)->resources[static_cast<std::size_t>(economy::ResourceId::Money)].stock;
        const std::int64_t n0_money_pre =
            sb.econ.nation_economy(0U)->resources[static_cast<std::size_t>(economy::ResourceId::Money)].stock;
        // Actualizar pertenencia y notificar captura
        auto& n1_provs = sb.world.nations[1].provinces;
        n1_provs.erase(std::remove(n1_provs.begin(), n1_provs.end(), n1_cap), n1_provs.end());
        sb.world.provinces[n1_cap].nation_id = 0U;
        sb.world.nations[0].provinces.push_back(n1_cap);
        sb.pm.on_province_captured(n1_cap, 1U, 0U, sb.sim.current_time());

        const std::uint16_t new_n1_cap = sb.pm.nation_capital(1U);
        CHECK(ctx, new_n1_cap != n1_cap && new_n1_cap != world::kNoProvince);
        CHECK_EQ(ctx, sb.pm.province_state(n1_cap)->morale, sb.pm.config().initial_occupied_morale);
        const std::int64_t n1_money_post =
            sb.econ.nation_economy(1U)->resources[static_cast<std::size_t>(economy::ResourceId::Money)].stock;
        const std::int64_t n0_money_post =
            sb.econ.nation_economy(0U)->resources[static_cast<std::size_t>(economy::ResourceId::Money)].stock;
        CHECK(ctx, n1_money_post < n1_money_pre);
        CHECK(ctx, n0_money_post > n0_money_pre);
    }

    // Revuelta por moral < 33% sostenida varios días
    std::uint16_t border_pid = world::kNoProvince;
    for (std::uint16_t cand : sb.world.nations[0].provinces) {
        if (sb.pm.is_province_capital(cand)) continue;
        for (const auto& nb : sb.world.provinces[cand].neighbors) {
            if (sb.world.provinces[nb.province_id].nation_id != 0U) {
                border_pid = cand;
                break;
            }
        }
        if (border_pid != world::kNoProvince) break;
    }
    if (border_pid != world::kNoProvince) {
        // Quitar guarniciones propias de border_pid para que el riesgo de revuelta llegue a alto
        for (auto& a : sb.mil.armies()) {
            if (a.is_alive() && a.location_province == border_pid && a.owner_nation == 0U) {
                sb.mil.destroy_army(a.id);
            }
        }
        CHECK(ctx, sb.pm.set_province_morale_for_test(border_pid, 10));
        for (int d = 0; d < 12 && sb.pm.diagnostics().revolts_triggered == 0ULL; ++d) {
            sb.pm.set_province_morale_for_test(border_pid, 10);
            sb.pm.run_morale_cycle_now(sb.sim.current_time() + simulation::kSecondsPerDay * (d + 1));
        }
        CHECK(ctx, sb.pm.diagnostics().revolts_triggered >= 1ULL);
    }

    // C. IsoCityRenderer sin ventana: atlas VRAM, proyección 2:1, orden profundidad y picking alfa-máscara
    province::IsoCityRenderer iso;
    CHECK(ctx, iso.initialize(nullptr));
    CHECK_EQ(ctx, iso.atlas_vram_bytes(), std::size_t{512U * 512U * 4U});

    province::IsoCamera cam;
    int cx = 0, cy = 0;
    province::IsoCityRenderer::grid_to_screen(cam, 2, 2, cx, cy);
    int gx_out = -1, gy_out = -1;
    CHECK(ctx, province::IsoCityRenderer::screen_to_grid_diamond(cam, cx, cy, gx_out, gy_out));
    CHECK_EQ(ctx, gx_out, 2);
    CHECK_EQ(ctx, gy_out, 2);

    const auto* st_cap = sb.pm.province_state(pid);
    const auto items = iso.build_scene_items(*st_cap, sb.world.provinces[pid], 2, sb.sim.current_time());
    CHECK(ctx, !items.empty());
    for (std::size_t i = 1U; i < items.size(); ++i) {
        CHECK(ctx, items[i - 1U].depth <= items[i].depth);
    }
    // Picking sobre el edificio central (parcela 0, gx=2, gy=2 -> techo algo por encima de cy)
    const auto pick0 = iso.pick_parcel(cam, *st_cap, sb.world.provinces[pid], 2, sb.sim.current_time(), cx, cy - 10);
    CHECK(ctx, pick0.hit);
    CHECK_EQ(ctx, pick0.parcel_index, std::uint8_t{0});

    // Picking sobre una parcela vacía (parcela 1 en gx=1, gy=1, desplazado del pináculo frontal de parcela 0)
    int p1x = 0, p1y = 0;
    province::IsoCityRenderer::grid_to_screen(cam, 1, 1, p1x, p1y);
    const auto pick_overlap = iso.pick_parcel(cam, *st_cap, sb.world.provinces[pid], 2, sb.sim.current_time(), p1x, p1y);
    CHECK(ctx, pick_overlap.hit && pick_overlap.hit_building_sprite); // Pináculo frontal intercepta primero por máscara alfa
    const auto pick1 = iso.pick_parcel(cam, *st_cap, sb.world.provinces[pid], 2, sb.sim.current_time(), p1x - 16, p1y);
    CHECK(ctx, pick1.hit);
    CHECK_EQ(ctx, pick1.parcel_index, std::uint8_t{1});

    // D. Guardado y carga IFSAV001 v2 + compatibilidad hacia atrás v1
    // Encolar obra pendiente en pid parcela 1 y 2 para verificar preservación exacta de cola
    CHECK(ctx, sb.pm.start_building(nation, pid, 1U, province::BuildingType::RecruitingOffice).is_ok());
    CHECK(ctx, sb.pm.start_building(nation, pid, 2U, province::BuildingType::Barracks).is_ok());

    geo::ScenarioSaveData sd;
    sd.scenario_code = "1914";
    sd.scenario_year = 1914;
    sd.detail_level = geo::AdminDetailLevel::Admin1;
    sd.start_date = simulation::WorldDate{1914, 1, 1, 0, 0, 0};
    sd.current_world_time = sb.sim.current_time();
    sd.selected_nation = nation;
    sd.selected_province = pid;
    for (const auto& wp : sb.world.provinces) {
        geo::SavedProvinceRecord pr;
        pr.world_province_id = wp.id;
        pr.nation_id = wp.nation_id;
        sd.provinces.push_back(pr);
    }
    sb.pm.export_save_state(sd);

    const char* tmp_path = "/tmp/test_province_v2.ifsav";
    CHECK(ctx, geo::save_scenario_to_file(tmp_path, sd).is_ok());

    geo::ScenarioSaveData loaded;
    CHECK(ctx, geo::load_scenario_from_file(tmp_path, loaded).is_ok());
    std::remove(tmp_path);
    CHECK_EQ(ctx, loaded.version, geo::kScenarioSaveCurrentVersion);
    CHECK_EQ(ctx, loaded.province_details.size(), sb.world.provinces.size());

    ProvinceSandbox sb_restored;
    CHECK(ctx, sb_restored.init(1914));
    sb_restored.sim.advance_to(loaded.current_world_time);
    for (const auto& rec : loaded.provinces) {
        if (rec.world_province_id < sb_restored.world.provinces.size()) {
            sb_restored.world.provinces[rec.world_province_id].nation_id = rec.nation_id;
        }
    }
    CHECK(ctx, sb_restored.pm.import_save_state(loaded).is_ok());
    CHECK_EQ(ctx, sb_restored.pm.building_level(pid, province::BuildingType::Factory), std::uint8_t{3});
    CHECK_EQ(ctx, sb_restored.pm.building_level(pid, province::BuildingType::Aerodrome), std::uint8_t{1});
    CHECK_EQ(ctx, sb_restored.pm.total_pending_constructions(pid), std::size_t{2});
    CHECK(ctx, sb_restored.pm.find_parcel(pid, 1U)->state == province::BuildingState::UnderConstruction);

    // Compatibilidad v1 (sin province_details)
    geo::ScenarioSaveData v1 = loaded;
    v1.version = 1U;
    v1.province_details.clear();
    v1.nation_capitals.clear();
    CHECK(ctx, sb_restored.pm.import_save_state(v1).is_ok());
}

void test_province_operational_building_management(TestContext& ctx) {
    ProvinceSandbox sb;
    CHECK(ctx, sb.init(1914));

    const std::uint8_t nation = 0U;
    const std::uint16_t pid = sb.find_owned_province(nation, /*want_coastal=*/true, /*exclude_capital=*/false);
    CHECK(ctx, pid != world::kNoProvince);

    auto finish_all = [&]() {
        for (int i = 0; i < 60 && sb.pm.total_pending_constructions(pid) > 0U; ++i) {
            sb.sim.step_one_day();
        }
    };

    // Construir los 7 tipos de edificios en la misma provincia costera
    CHECK(ctx, sb.pm.start_building(nation, pid, 1U, province::BuildingType::RecruitingOffice).is_ok());
    CHECK(ctx, sb.pm.start_building(nation, pid, 2U, province::BuildingType::Barracks).is_ok());
    CHECK(ctx, sb.pm.start_building(nation, pid, 3U, province::BuildingType::Factory).is_ok());
    CHECK(ctx, sb.pm.start_building(nation, pid, 4U, province::BuildingType::Fortress).is_ok());
    CHECK(ctx, sb.pm.start_building(nation, pid, 5U, province::BuildingType::Railroad).is_ok());
    CHECK(ctx, sb.pm.start_building(nation, pid, 6U, province::BuildingType::Harbor).is_ok());
    CHECK(ctx, sb.pm.start_building(nation, pid, 7U, province::BuildingType::Aerodrome).is_ok());
    finish_all();

    CHECK_EQ(ctx, sb.pm.operational_building_count(pid), 7);
    CHECK_EQ(ctx, sb.pm.inactive_building_count(pid), 0);

    const auto mr_all_on = sb.pm.calculate_maintenance_savings(nation, pid);
    CHECK_EQ(ctx, mr_all_on.active_count, 7);
    CHECK_EQ(ctx, mr_all_on.disabled_count, 0);
    const std::size_t money_i = static_cast<std::size_t>(economy::ResourceId::Money);
    const std::size_t coal_i = static_cast<std::size_t>(economy::ResourceId::Coal);
    CHECK(ctx, mr_all_on.active_upkeep[money_i] > 0);
    CHECK_EQ(ctx, mr_all_on.saved_upkeep[money_i], std::int64_t{0});

    const std::int32_t prod_all_on = sb.pm.compute_province_production_modifier_pct(pid);
    const std::int32_t tax_all_on = sb.pm.compute_province_tax_modifier_pct(pid);
    const std::int32_t fort_red_on = sb.pm.fortress_damage_reduction_pct(pid);
    CHECK(ctx, fort_red_on > 0);
    CHECK(ctx, sb.mil.is_railroad_operational_for(pid, nation));
    const auto mil_upkeep_on = sb.mil.nation_upkeep(nation);

    // 1. Apagar cada edificio y comprobar 0 beneficios / 0 mantenimiento activo
    CHECK(ctx, sb.pm.set_building_enabled(nation, pid, 3U, false).is_ok()); // Factory
    CHECK(ctx, !sb.pm.is_building_active(pid, province::BuildingType::Factory));
    CHECK_EQ(ctx, sb.pm.building_level(pid, province::BuildingType::Factory), std::uint8_t{0});
    CHECK_EQ(ctx, sb.pm.installed_building_level(pid, province::BuildingType::Factory), std::uint8_t{1});
    CHECK(ctx, sb.pm.compute_province_production_modifier_pct(pid) < prod_all_on);
    CHECK(ctx, sb.pm.compute_province_tax_modifier_pct(pid) < tax_all_on);

    CHECK(ctx, sb.pm.set_building_enabled(nation, pid, 4U, false).is_ok()); // Fortress
    CHECK_EQ(ctx, sb.pm.fortress_damage_reduction_pct(pid), 0);

    CHECK(ctx, sb.pm.set_building_enabled(nation, pid, 5U, false).is_ok()); // Railroad
    CHECK(ctx, !sb.mil.is_railroad_operational_for(pid, nation));
    const auto mil_upkeep_no_rail = sb.mil.nation_upkeep(nation);
    CHECK(ctx, mil_upkeep_no_rail[coal_i] < mil_upkeep_on[coal_i]);

    CHECK(ctx, sb.pm.set_building_enabled(nation, pid, 6U, false).is_ok()); // Harbor
    CHECK(ctx, !sb.pm.is_building_active(pid, province::BuildingType::Harbor));

    // Ahorro real de mantenimiento calculado exactamente
    const auto mr_some_off = sb.pm.calculate_maintenance_savings(nation, pid);
    CHECK_EQ(ctx, mr_some_off.active_count, 3);
    CHECK_EQ(ctx, mr_some_off.disabled_count, 4);
    CHECK(ctx, mr_some_off.saved_upkeep[money_i] > 0);
    CHECK_EQ(ctx, mr_some_off.active_upkeep[money_i] + mr_some_off.saved_upkeep[money_i],
             mr_all_on.potential_full_upkeep[money_i]);

    // Vista isométrica refleja apagado y suprime humo de fábrica/ferrocarril
    province::IsoCityRenderer iso;
    CHECK(ctx, iso.initialize(nullptr));
    const auto items_off = iso.build_scene_items(
        *sb.pm.province_state(pid), sb.world.provinces[pid], 0, sb.sim.current_time());
    bool found_disabled_factory = false;
    bool found_disabled_rail = false;
    for (const auto& it : items_off) {
        if (it.parcel_index == 3U) {
            found_disabled_factory = it.disabled && !it.show_smoke;
        }
        if (it.parcel_index == 5U) {
            found_disabled_rail = it.disabled && !it.show_smoke;
        }
    }
    CHECK(ctx, found_disabled_factory);
    CHECK(ctx, found_disabled_rail);

    // 2. Reactivar los edificios apagados
    CHECK(ctx, sb.pm.set_building_enabled(nation, pid, 3U, true).is_ok());
    CHECK(ctx, sb.pm.set_building_enabled(nation, pid, 4U, true).is_ok());
    CHECK(ctx, sb.pm.set_building_enabled(nation, pid, 5U, true).is_ok());
    CHECK(ctx, sb.pm.set_building_enabled(nation, pid, 6U, true).is_ok());
    CHECK_EQ(ctx, sb.pm.operational_building_count(pid), 7);
    CHECK(ctx, sb.mil.is_railroad_operational_for(pid, nation));
    CHECK_EQ(ctx, sb.pm.compute_province_production_modifier_pct(pid), prod_all_on);

    // 3. Suspensión manual y reactivación condicionada a reservas
    CHECK(ctx, sb.pm.suspend_building(nation, pid, 7U, "Prueba de suspensión").is_ok()); // Aerodrome
    CHECK_EQ(ctx, sb.pm.find_parcel(pid, 7U)->state, province::BuildingState::Suspended);
    CHECK(ctx, !sb.pm.is_building_active(pid, province::BuildingType::Aerodrome));

    // Agotar reservas temporalmente -> no debe poder reactivarse
    std::array<std::int64_t, economy::kResourceCount> drain = {};
    const auto* ne = sb.econ.nation_economy(nation);
    CHECK(ctx, ne != nullptr);
    for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
        drain[r] = std::max<std::int64_t>(0, ne->resources[r].stock);
    }
    CHECK(ctx, sb.econ.spend_resources(nation, drain, sb.sim.current_time(),
                                       simulation::kInvalidEventId, economy::TransactionKind::Construction));
    CHECK_EQ(ctx, sb.pm.reactivate_suspended_buildings(nation), 0);
    CHECK(ctx, sb.pm.has_unnecessary_building_warning(nation, pid, 5U, province::BuildingType::Railroad));

    // Avanzar 1 día con reservas agotadas para registrar déficit real y suspender no esenciales
    sb.sim.step_one_day();
    std::int32_t auto_susp = sb.pm.suspend_unaffordable_buildings(nation);
    if (auto_susp == 0) {
        for (std::size_t s = 1U; s < province::kMaxProvinceParcels; ++s) {
            if (sb.pm.find_parcel(pid, static_cast<std::uint8_t>(s))->auto_suspended) {
                ++auto_susp;
            }
        }
    }
    CHECK(ctx, auto_susp >= 1);

    // Reponer reservas -> reactivación automática/manual funciona
    const std::array<std::int64_t, economy::kResourceCount> refill = {
        50000, 50000, 50000, 50000, 50000, 50000, 50000, 500000};
    sb.econ.refund_resources(nation, refill, sb.sim.current_time());
    CHECK(ctx, sb.pm.reactivate_suspended_buildings(nation) >= 1);
    CHECK_EQ(ctx, sb.pm.find_parcel(pid, 7U)->state, province::BuildingState::Operational);

    // 4. Sabotaje persistente priorizando Fábrica y actualización inmediata
    const std::int32_t prod_before_sab = sb.pm.compute_province_production_modifier_pct(pid);
    CHECK(ctx, sb.pm.on_province_sabotage(pid, 1U, nation, sb.sim.current_time()));
    const auto* fac = sb.pm.find_parcel(pid, 3U);
    CHECK(ctx, fac != nullptr);
    CHECK(ctx, fac->sabotage_events >= 1U);
    CHECK(ctx, fac->integrity_pct < 100);
    CHECK(ctx, sb.pm.incident_log_count() >= 1U);
    CHECK(ctx, sb.pm.compute_province_production_modifier_pct(pid) <= prod_before_sab);

    // 5. Daño bélico hasta destrucción (0%) en Fortaleza y bloqueo de duplicado
    for (int volley = 0; volley < 4; ++volley) {
        sb.pm.on_province_battle_damage(pid, 500, sb.sim.current_time());
    }
    const auto* fort = sb.pm.find_parcel(pid, 4U);
    CHECK(ctx, fort != nullptr);
    CHECK_EQ(ctx, fort->state, province::BuildingState::Destroyed);
    CHECK_EQ(ctx, fort->level, std::uint8_t{0});
    CHECK(ctx, fort->times_destroyed >= 1U);
    CHECK_EQ(ctx, sb.pm.fortress_damage_reduction_pct(pid), 0);

    // Apagar Fábrica y probar que PRV1 v2 persiste estados apagado/destruido/incidentes
    CHECK(ctx, sb.pm.set_building_enabled(nation, pid, 3U, false).is_ok());
    CHECK(ctx, sb.pm.suspend_building(nation, pid, 2U, "Ahorro cuartel").is_ok());

    std::vector<std::uint8_t> bin;
    CHECK(ctx, sb.pm.export_binary(bin));

    ProvinceSandbox sb_loaded;
    CHECK(ctx, sb_loaded.init(1914));
    CHECK(ctx, sb_loaded.pm.import_binary(bin.data(), bin.size()));
    const auto* fac_l = sb_loaded.pm.find_parcel(pid, 3U);
    const auto* bar_l = sb_loaded.pm.find_parcel(pid, 2U);
    const auto* fort_l = sb_loaded.pm.find_parcel(pid, 4U);
    CHECK(ctx, fac_l != nullptr && fac_l->state == province::BuildingState::Disabled && fac_l->sabotage_events >= 1U);
    CHECK(ctx, bar_l != nullptr && bar_l->state == province::BuildingState::Suspended);
    CHECK(ctx, fort_l != nullptr && fort_l->state == province::BuildingState::Destroyed && fort_l->times_destroyed >= 1U);
    CHECK_EQ(ctx, sb_loaded.pm.incident_log_count(), sb.pm.incident_log_count());
    CHECK_EQ(ctx, sb_loaded.pm.diagnostics().buildings_destroyed, sb.pm.diagnostics().buildings_destroyed);
    CHECK_EQ(ctx, sb_loaded.pm.diagnostics().buildings_sabotaged, sb.pm.diagnostics().buildings_sabotaged);

    // 6. Reconstruir fortaleza destruida y probar limpieza de escombros en otra copia
    CHECK(ctx, sb.pm.rebuild_destroyed_building(nation, pid, 4U).is_ok());
    CHECK_EQ(ctx, sb.pm.find_parcel(pid, 4U)->state, province::BuildingState::UnderConstruction);
    finish_all();
    CHECK_EQ(ctx, sb.pm.find_parcel(pid, 4U)->state, province::BuildingState::Operational);
    CHECK(ctx, sb.pm.fortress_damage_reduction_pct(pid) > 0);
    CHECK(ctx, sb.pm.find_parcel(pid, 4U)->times_destroyed >= 1U); // Historial preservado

    CHECK(ctx, sb_loaded.pm.demolish_building(nation, pid, 4U).is_ok());
    CHECK_EQ(ctx, sb_loaded.pm.find_parcel(pid, 4U)->state, province::BuildingState::Empty);
    CHECK(ctx, !sb_loaded.pm.find_parcel(pid, 4U)->occupied);
}

void test_province_harbor_disabled_isolated_basins(TestContext& ctx) {
    // Puertos inhabilitados en provincias costeras con cuenca marítima aislada
    // (Báltico/Atlántico/Mediterráneo/Mar Negro/Canal de Suez = cuenca 1).
    // Las 3 provincias detectadas en el análisis del escenario Europa 1908:
    //   id 53  -> cuenca 6 (mar cerrado)
    //   id 72  -> cuenca 31
    //   id 143 -> cuenca 32
    // Ver docs/navegacion_maritima.md, sección "Provincias con puertos inhabilitados".

    // Las 3 provincias aisladas deben estar inhabilitadas.
    CHECK(ctx, province::harbor_disabled_for_province(53U));
    CHECK(ctx, province::harbor_disabled_for_province(72U));
    CHECK(ctx, province::harbor_disabled_for_province(143U));

    // Las provincias costeras con acceso a la cuenca principal NO deben estar
    // inhabilitadas: ids arbitrarias fuera de la lista.
    CHECK(ctx, !province::harbor_disabled_for_province(0U));
    CHECK(ctx, !province::harbor_disabled_for_province(1U));
    CHECK(ctx, !province::harbor_disabled_for_province(10U));
    CHECK(ctx, !province::harbor_disabled_for_province(100U));
    CHECK(ctx, !province::harbor_disabled_for_province(200U));
    CHECK(ctx, !province::harbor_disabled_for_province(300U));
    CHECK(ctx, !province::harbor_disabled_for_province(500U));

    // La lista de datos debe contener exactamente las 3 provincias aisladas.
    CHECK_EQ(ctx, province::kHarborDisabledProvinces.size(), std::size_t{3U});
    CHECK(ctx, std::find(province::kHarborDisabledProvinces.begin(),
                         province::kHarborDisabledProvinces.end(), 53U) != province::kHarborDisabledProvinces.end());
    CHECK(ctx, std::find(province::kHarborDisabledProvinces.begin(),
                         province::kHarborDisabledProvinces.end(), 72U) != province::kHarborDisabledProvinces.end());
    CHECK(ctx, std::find(province::kHarborDisabledProvinces.begin(),
                         province::kHarborDisabledProvinces.end(), 143U) != province::kHarborDisabledProvinces.end());

    // El bloqueo también debe aplicarse en la validación de construcción
    // (can_build_in_parcel) usando un sandbox: inyectamos provincias
    // ficticias hasta tener id 53, costera y de nación 0, para identificar
    // el caso. El único rechazo posible para Harbor/buques es la cuenca aislada.
    ProvinceSandbox sb;
    auto inject_province_53 = [](world::WorldMap& w) {
        while (w.provinces.size() <= 53U) {
            const std::size_t n = w.provinces.size();
            world::Province p;
            p.id = static_cast<std::uint16_t>(n);
            p.name = "Provincia inyectada " + std::to_string(n);
            p.nation_id = 0U;
            p.landmass_id = 1U;
            p.center_x = 100.0f + static_cast<float>(n);
            p.center_y = 100.0f;
            p.is_coastal = true;
            w.provinces.push_back(p);
            if (!w.nations.empty()) {
                w.nations[0].provinces.push_back(p.id);
            }
        }
    };
    CHECK(ctx, sb.init(1914, 8443ULL, true, inject_province_53));
    if (sb.world.provinces.size() > 53U) {
        const std::uint8_t nation = sb.world.provinces[53U].nation_id;
        std::string reason;
        const bool ok = sb.pm.can_build_in_parcel(
            nation, 53U, 6U, province::BuildingType::Harbor, &reason);
        CHECK(ctx, !ok);
        CHECK(ctx, reason.find("aislada") != std::string::npos);
        // Y el camino directo de MilitarySystem también debe rechazar.
        CHECK(ctx, !sb.mil.order_harbor_construction(nation, 53U).is_ok());

        // INHALITACIÓN DE BUQUES: producción y spawn de unidades navales
        // (Transport, Submarine, Cruiser, Battleship) también rechazados.
        for (military::UnitType ut : {
                 military::UnitType::Transport,
                 military::UnitType::Submarine,
                 military::UnitType::Cruiser,
                 military::UnitType::Battleship}) {
            CHECK(ctx, province::is_naval_unit_type(ut));
            CHECK(ctx, !sb.mil.order_unit_production(nation, 53U, ut, 1).is_ok());
            std::int64_t eff_time = 0;
            const char* recruit_reason = nullptr;
            CHECK(ctx, !sb.pm.can_recruit_unit_in_province(
                nation, 53U, ut, 60, eff_time, &recruit_reason));
            CHECK(ctx, recruit_reason != nullptr);
            CHECK(ctx, std::string(recruit_reason).find("aislada") != std::string::npos);
            // Spawn directo también bloqueado.
            std::uint32_t army_id = 0U;
            CHECK(ctx, !sb.mil.spawn_units_direct(nation, 53U, ut, 1, &army_id).is_ok());
        }
        // Unidades terrestres NO se bloquean.
        CHECK(ctx, !province::is_naval_unit_type(military::UnitType::Infantry));
        CHECK(ctx, !province::is_naval_unit_type(military::UnitType::Cavalry));
        CHECK(ctx, !province::is_naval_unit_type(military::UnitType::Artillery));
        CHECK(ctx, !province::is_naval_unit_type(military::UnitType::Tank));
        CHECK(ctx, !province::is_naval_unit_type(military::UnitType::Fighter));
    }
}

} // namespace engine::tests

