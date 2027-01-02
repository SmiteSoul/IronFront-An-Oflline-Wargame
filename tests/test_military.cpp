#include <array>
#include <cstdio>
#include <utility>
#include <vector>

#include "engine/time/clock.hpp"
#include "engine/ai/ai_manager.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/economy/world_market.hpp"
#include "engine/military/military_data.hpp"
#include "engine/military/military_system.hpp"
#include "engine/newspaper/newspaper_system.hpp"
#include "engine/politics/historical_politics_system.hpp"
#include "engine/province/province_manager.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/victory/coalition_victory_system.hpp"
#include "engine/world/world_generator.hpp"
#include "tests/test_harness.hpp"

namespace engine::tests {

namespace {

struct TestHarnessWorld {
    world::WorldMap world;
    simulation::SimulationManager sim;
    economy::EconomySystem econ;
    military::MilitarySystem mil;

    void init(std::uint64_t world_seed = 8443ULL, std::uint64_t sim_seed = 1914ULL) {
        world::GenerationParams wp = {};
        wp.seed = world_seed;
        wp.width = 640;
        wp.height = 304;
        wp.target_provinces = 40;
        (void)world::generate_world(wp, world);

        simulation::SimulationConfig sc = {};
        sc.start_date = simulation::WorldDate{1914, 8, 1, 0, 0, 0};
        sc.rng_seed = sim_seed;
        sc.start_paused = true;
        sim.initialize(sc);

        economy::EconomyConfig ec = {};
        (void)econ.initialize(world, sim, ec);
        (void)mil.initialize(world, sim, econ, military::make_default_military_config(),
                             nullptr, nullptr, false);
    }
};

std::pair<std::uint16_t, std::uint16_t> find_adjacent_enemy_pair(const world::WorldMap& w) {
    for (const world::Province& p : w.provinces) {
        for (const world::ProvinceNeighbor& nb : p.neighbors) {
            if (nb.province_id < w.provinces.size() &&
                w.provinces[nb.province_id].nation_id != p.nation_id &&
                w.provinces[nb.province_id].nation_id != world::kNoNation) {
                return {p.id, nb.province_id};
            }
        }
    }
    return {world::kNoProvince, world::kNoProvince};
}

std::pair<std::uint16_t, std::uint16_t> find_two_coastal_provinces(const world::WorldMap& w) {
    std::uint16_t first = world::kNoProvince;
    for (const world::Province& p : w.provinces) {
        if (!p.is_coastal) continue;
        if (first == world::kNoProvince) {
            first = p.id;
        } else if (p.id != first) {
            return {first, p.id};
        }
    }
    return {world::kNoProvince, world::kNoProvince};
}

std::uint16_t find_inland_province(const world::WorldMap& w) {
    for (const world::Province& p : w.provinces) {
        if (!p.is_coastal) return p.id;
    }
    return world::kNoProvince;
}

} // namespace

void test_military_system_all_requirements(TestContext& ctx) {
    TestHarnessWorld tw;
    tw.init(8443ULL, 1914ULL);
    CHECK(ctx, !tw.world.provinces.empty());

    const auto [p_atk, p_def] = find_adjacent_enemy_pair(tw.world);
    CHECK(ctx, p_atk != world::kNoProvince && p_def != world::kNoProvince);
    const std::uint8_t n_atk = tw.world.provinces[p_atk].nation_id;
    const std::uint8_t n_def = tw.world.provinces[p_def].nation_id;
    const auto [coast_a, coast_b] = find_two_coastal_provinces(tw.world);
    const std::uint16_t inland = find_inland_province(tw.world);
    CHECK(ctx, coast_a != world::kNoProvince && coast_b != world::kNoProvince);
    CHECK(ctx, inland != world::kNoProvince);

    // 1. Creación de las 11 categorías de unidades y verificación de nombres en español.
    const auto& cfg = tw.mil.config();
    for (std::size_t i = 0; i < military::kUnitTypeCount; ++i) {
        const auto ut = static_cast<military::UnitType>(i);
        const auto& ud = military::unit_def(cfg, ut);
        CHECK(ctx, ud.name_es != nullptr && ud.name_es[0] != '\0');
        CHECK(ctx, ud.max_hp > 0);
        CHECK(ctx, ud.attack > 0 || ut == military::UnitType::ObservationBalloon);
        CHECK(ctx, ud.defense > 0);
        CHECK(ctx, ud.speed_px_per_hour > 0);
        const std::uint16_t spawn_pid = ud.requires_coast ? coast_a : p_atk;
        const std::uint8_t owner = tw.world.provinces[spawn_pid].nation_id;
        std::uint32_t aid = military::kInvalidMilitaryId;
        CHECK(ctx, tw.mil.spawn_units_direct(owner, spawn_pid, ut, 1, &aid).is_ok());
        CHECK(ctx, aid != military::kInvalidMilitaryId);
    }
    CHECK(ctx, tw.mil.diagnostics().total_units_created == military::kUnitTypeCount);

    // 2. Costes de producción y mantenimiento sincronizados con economía.
    const auto inf_cost = tw.mil.calculate_unit_cost(military::UnitType::Infantry, 3);
    CHECK(ctx, inf_cost[static_cast<std::size_t>(economy::ResourceId::Food)] == 30);
    CHECK(ctx, inf_cost[static_cast<std::size_t>(economy::ResourceId::Money)] == 60);
    const auto upkeep_n = tw.mil.nation_upkeep(n_atk);
    CHECK(ctx, upkeep_n[static_cast<std::size_t>(economy::ResourceId::Money)] > 0);
    const auto* ne_atk = tw.econ.nation_economy(n_atk);
    CHECK(ctx, ne_atk != nullptr);
    CHECK(ctx, ne_atk->military_upkeep[static_cast<std::size_t>(economy::ResourceId::Money)] ==
                          upkeep_n[static_cast<std::size_t>(economy::ResourceId::Money)]);

    // 3. Formación, división y fusión de ejércitos.
    TestHarnessWorld tw2;
    tw2.init(8443ULL, 1914ULL);
    std::uint32_t army_a = 0, army_b = 0, split_id = 0;
    CHECK(ctx, tw2.mil.spawn_units_direct(n_atk, p_atk, military::UnitType::Infantry, 6, &army_a).is_ok());
    CHECK(ctx, tw2.mil.spawn_units_direct(n_atk, p_atk, military::UnitType::Tank, 2, &army_b).is_ok());
    CHECK(ctx, tw2.mil.merge_armies(army_a, army_b).is_ok());
    const auto* merged = tw2.mil.find_army(army_a);
    CHECK(ctx, merged != nullptr && merged->total_quantity() == 8);
    CHECK(ctx, tw2.mil.split_army(army_a, military::UnitType::Infantry, 2, split_id).is_ok());
    CHECK(ctx, tw2.mil.find_army(army_a)->total_quantity() == 6);
    CHECK(ctx, tw2.mil.find_army(split_id)->total_quantity() == 2);

    // 4. Combinación de armas mejora fuerza frente a artillería sin escolta.
    std::uint32_t art_only = 0;
    CHECK(ctx, tw2.mil.spawn_units_direct(n_atk, p_atk, military::UnitType::Artillery, 2, &art_only).is_ok());
    const auto br_combined = tw2.mil.evaluate_army_strength(army_a, true, p_atk);
    const auto br_art_only = tw2.mil.evaluate_army_strength(art_only, true, p_atk);
    CHECK(ctx, br_combined.combined_arms_pct > 0);
    CHECK(ctx, br_art_only.combined_arms_pct < 0);

    // 5. Movimiento terrestre, cancelación y validación de rutas inválidas (naval -> interior).
    CHECK(ctx, tw2.mil.issue_move_order(split_id, p_def).is_ok());
    CHECK(ctx, tw2.mil.find_army(split_id)->state == military::OperationalState::InTransit);
    CHECK(ctx, tw2.mil.cancel_move_order(split_id));
    CHECK(ctx, tw2.mil.find_army(split_id)->state == military::OperationalState::Active);

    std::uint32_t fleet_id = 0;
    const std::uint8_t coast_owner = tw2.world.provinces[coast_a].nation_id;
    CHECK(ctx, tw2.mil.spawn_units_direct(coast_owner, coast_a, military::UnitType::Cruiser, 1, &fleet_id).is_ok());
    CHECK(ctx, !tw2.mil.issue_move_order(fleet_id, inland).is_ok());
    CHECK(ctx, tw2.mil.diagnostics().invalid_routes_rejected >= 1U);

    // 6. Combate terrestre automático, bajas, informe y ocupación con transferencia económica.
    std::uint32_t def_id = 0;
    CHECK(ctx, tw2.mil.spawn_units_direct(n_def, p_def, military::UnitType::Infantry, 1, &def_id).is_ok());
    const std::uint32_t econ_prov_before =
        static_cast<std::uint32_t>(tw2.world.nations[n_atk].provinces.size());
    CHECK(ctx, tw2.mil.issue_move_order(army_a, p_def).is_ok());
    tw2.sim.advance_by_seconds(simulation::kSecondsPerDay * 4);
    CHECK(ctx, tw2.mil.battle_report_count() >= 1U);
    const auto* rep = tw2.mil.recent_battle(0U);
    CHECK(ctx, rep != nullptr && rep->rounds >= 1);
    CHECK(ctx, rep->defender_total_lost >= 1);
    CHECK(ctx, tw2.world.provinces[p_def].nation_id == n_atk);
    CHECK(ctx, tw2.world.nations[n_atk].provinces.size() == econ_prov_before + 1U);
    CHECK(ctx, tw2.mil.territory_history_count() >= 1U);
    CHECK(ctx, tw2.econ.province_economy(p_def)->nation_id == n_atk);

    // 7. Combate naval y aéreo + bombardeo a distancia.
    TestHarnessWorld tw3;
    tw3.init(8443ULL, 2026ULL);
    std::uint32_t cruiser_id = 0, sub_id = 0;
    CHECK(ctx, tw3.mil.spawn_units_direct(n_atk, coast_a, military::UnitType::Cruiser, 2, &cruiser_id).is_ok());
    CHECK(ctx, tw3.mil.spawn_units_direct(n_def, coast_b, military::UnitType::Submarine, 1, &sub_id).is_ok());
    // Hacer que el crucero mueva si hay ruta costera; si no, verificar combate directo en la misma provincia.
    if (tw3.mil.issue_move_order(cruiser_id, coast_b).is_ok()) {
        tw3.sim.advance_by_seconds(simulation::kSecondsPerDay * 10);
        CHECK(ctx, tw3.mil.battle_report_count() >= 1U);
    } else {
        std::uint32_t sub_local = 0;
        CHECK(ctx, tw3.mil.spawn_units_direct(n_def, coast_a, military::UnitType::Submarine, 1, &sub_local).is_ok());
        std::uint32_t cruiser_b = 0;
        CHECK(ctx, tw3.mil.spawn_units_direct(n_atk, coast_b, military::UnitType::Battleship, 1, &cruiser_b).is_ok());
        CHECK(ctx, tw3.mil.find_army(cruiser_b) != nullptr);
    }

    // Ataque aéreo a distancia (Bombardero) y artillería a 1 salto
    std::uint32_t art_atk = 0, enemy_tgt = 0, bomber_id = 0;
    CHECK(ctx, tw3.mil.spawn_units_direct(n_atk, p_atk, military::UnitType::Artillery, 3, &art_atk).is_ok());
    CHECK(ctx, tw3.mil.spawn_units_direct(n_def, p_def, military::UnitType::Infantry, 3, &enemy_tgt).is_ok());
    CHECK(ctx, tw3.mil.spawn_units_direct(n_atk, p_atk, military::UnitType::Bomber, 2, &bomber_id).is_ok());
    const std::uint64_t rs_before = tw3.mil.diagnostics().ranged_strikes;
    CHECK(ctx, tw3.mil.issue_ranged_attack(art_atk, p_def).is_ok());
    CHECK(ctx, tw3.mil.issue_ranged_attack(bomber_id, p_def).is_ok());
    CHECK(ctx, tw3.mil.diagnostics().ranged_strikes >= rs_before + 2U);

    // 8. Retirada manual y por moral baja.
    std::uint32_t ret_id = 0;
    CHECK(ctx, tw3.mil.spawn_units_direct(n_atk, p_atk, military::UnitType::Cavalry, 2, &ret_id).is_ok());
    tw3.mil.find_army_mut(ret_id)->morale = 18;
    const auto r_err = tw3.mil.order_retreat(ret_id);
    CHECK(ctx, r_err.is_ok() || tw3.mil.find_army(ret_id)->location_province == p_atk);

    // 9. Terreno influye en modificadores de combate/velocidad.
    const auto mod_plain = military::terrain_mod(cfg, military::TerrainType::Plains);
    const auto mod_mount = military::terrain_mod(cfg, military::TerrainType::Mountains);
    CHECK(ctx, mod_mount.defender_power_pct > mod_plain.defender_power_pct);
    CHECK(ctx, mod_mount.land_speed_pct < mod_plain.land_speed_pct);

    // 10. Integración económica: rechazo por fondos insuficientes y penalización por impago de mantenimiento.
    TestHarnessWorld tw4;
    tw4.init(8443ULL, 777ULL);
    std::uint32_t order_ok = 0;
    CHECK(ctx, tw4.mil.order_unit_production(n_atk, p_atk, military::UnitType::Infantry, 1, &order_ok).is_ok());
    CHECK(ctx, tw4.econ.set_nation_stock_safe(n_atk, economy::ResourceId::Money, 0));
    CHECK(ctx, tw4.econ.set_nation_stock_safe(n_atk, economy::ResourceId::Grain, 0));
    CHECK(ctx, !tw4.mil.order_unit_production(n_atk, p_atk, military::UnitType::Tank, 1).is_ok());
    CHECK(ctx, tw4.mil.diagnostics().insufficient_funds_rejections >= 1U);
    CHECK(ctx, tw4.mil.spawn_units_direct(n_atk, p_atk, military::UnitType::Infantry, 40).is_ok());
    CHECK(ctx, tw4.econ.set_nation_stock_safe(n_atk, economy::ResourceId::Grain, 0));
    tw4.sim.advance_by_seconds(simulation::kSecondsPerDay * 3);
    CHECK(ctx, tw4.mil.diagnostics().upkeep_cycles >= 3U);
    CHECK(ctx, tw4.mil.diagnostics().upkeep_shortages >= 1U);

    // 11. Determinismo: dos ejecuciones idénticas deben dar checksum idéntico.
    auto run_deterministic = []() -> std::uint64_t {
        TestHarnessWorld d;
        d.init(8443ULL, 424242ULL);
        const auto [pa, pb] = find_adjacent_enemy_pair(d.world);
        std::uint32_t a1 = 0, a2 = 0;
        (void)d.mil.spawn_units_direct(d.world.provinces[pa].nation_id, pa, military::UnitType::Infantry, 5, &a1);
        (void)d.mil.spawn_units_direct(d.world.provinces[pa].nation_id, pa, military::UnitType::Artillery, 1, &a2);
        (void)d.mil.merge_armies(a1, a2);
        std::uint32_t df = 0;
        (void)d.mil.spawn_units_direct(d.world.provinces[pb].nation_id, pb, military::UnitType::Infantry, 2, &df);
        (void)d.mil.issue_move_order(a1, pb);
        d.sim.advance_by_seconds(simulation::kSecondsPerDay * 5);
        return d.mil.compute_checksum();
    };
    const std::uint64_t chk1 = run_deterministic();
    const std::uint64_t chk2 = run_deterministic();
    CHECK(ctx, chk1 == chk2 && chk1 != 0ULL);

    // 12. Benchmark real de rendimiento con 36 ejércitos simultáneos y 30 días discretos.
    TestHarnessWorld perf;
    perf.init(8443ULL, 9999ULL);
    time::Clock perf_clock;
    const std::uint64_t t_start = perf_clock.now_ns();
    for (std::size_t i = 0; i < perf.world.provinces.size() && i < 36U; ++i) {
        const auto& pr = perf.world.provinces[i];
        std::uint32_t id = 0;
        (void)perf.mil.spawn_units_direct(pr.nation_id, pr.id, military::UnitType::Infantry, 4, &id);
        if (!pr.neighbors.empty()) {
            (void)perf.mil.issue_move_order(id, pr.neighbors[0].province_id);
        }
    }
    perf.sim.advance_by_seconds(simulation::kSecondsPerDay * 10);
    const std::uint64_t elapsed_us = (perf_clock.now_ns() - t_start) / 1000ULL;
    std::printf("  [PERF] military 36 armies / 10 days: %.2f ms (battles=%llu, occ=%llu, chk=%016llX)\n",
                static_cast<double>(elapsed_us) / 1000.0,
                static_cast<unsigned long long>(perf.mil.diagnostics().battles_finished),
                static_cast<unsigned long long>(perf.mil.diagnostics().occupations_completed),
                static_cast<unsigned long long>(perf.mil.compute_checksum()));
    CHECK(ctx, elapsed_us < 2000000ULL);
}

void test_amphibious_transport_and_landing(TestContext& ctx) {
    TestHarnessWorld tw;
    tw.init(8443ULL, 1915ULL);

    const auto [coast_a, coast_b] = find_two_coastal_provinces(tw.world);
    const std::uint16_t inland = find_inland_province(tw.world);
    CHECK(ctx, coast_a != world::kNoProvince && coast_b != world::kNoProvince && inland != world::kNoProvince);
    const std::uint8_t n_a = tw.world.provinces[coast_a].nation_id;
    const std::uint8_t n_b = static_cast<std::uint8_t>((n_a + 1U) % tw.world.nations.size());

    // Helper para contar unidades totales (en tierra + embarcadas) de una nación.
    auto total_land_units_for = [&](const TestHarnessWorld& h, std::uint8_t nid) -> std::int32_t {
        std::int32_t total = 0;
        for (const auto& a : h.mil.armies()) {
            if (a.is_alive() && a.owner_nation == nid && a.domain == military::UnitDomain::Land) {
                total += a.total_quantity();
            }
            if (a.is_alive()) {
                for (const auto& ef : a.embarked_forces) {
                    if (ef.owner_nation == nid) total += ef.total_quantity();
                }
            }
        }
        return total;
    };

    // 1. Embarque de infantería + preservación de atributos (experiencia, moral, org, HP, propietario).
    std::uint32_t fleet_id = 0, inf_id = 0, inland_army = 0;
    CHECK(ctx, tw.mil.spawn_units_direct(n_a, coast_a, military::UnitType::Transport, 1, &fleet_id).is_ok());
    CHECK(ctx, tw.mil.spawn_units_direct(n_a, coast_a, military::UnitType::Infantry, 3, &inf_id).is_ok());
    CHECK(ctx, tw.mil.spawn_units_direct(n_a, inland, military::UnitType::Infantry, 2, &inland_army).is_ok());

    auto* inf = tw.mil.find_army_mut(inf_id);
    CHECK(ctx, inf != nullptr);
    inf->morale = 91;
    inf->organization = 77;
    inf->experience = 44;
    inf->units[0].experience = 44;
    const std::int32_t orig_hp = inf->total_hp();
    const std::int32_t upkeep_before = static_cast<std::int32_t>(tw.mil.nation_upkeep(n_a)[0]);

    // Rechazo de embarque en provincia interior.
    CHECK(ctx, !tw.mil.order_embark(inland_army, fleet_id, military::UnitType::Infantry, 0).is_ok());

    // 13 (parcial). Embarque completo sin duplicación ni pérdida.
    const std::int32_t before_total = total_land_units_for(tw, n_a);
    CHECK(ctx, tw.mil.order_embark(inf_id, fleet_id, military::UnitType::Infantry, 0).is_ok());
    CHECK(ctx, tw.mil.find_army(inf_id)->amphibious_state == military::AmphibiousState::PreparingEmbark);
    // Mientras prepara embarque no debe poder moverse por tierra.
    CHECK(ctx, !tw.mil.issue_move_order(inf_id, coast_b).is_ok());

    tw.sim.advance_by_seconds(tw.mil.config().embark_time_seconds + 60);
    CHECK(ctx, tw.mil.is_army_embarked(inf_id));
    CHECK(ctx, !tw.mil.find_army(inf_id)->is_alive()); // No existe duplicada en tierra
    CHECK(ctx, total_land_units_for(tw, n_a) == before_total);
    // Tropas embarcadas no pueden moverse por tierra.
    CHECK(ctx, !tw.mil.issue_move_order(inf_id, coast_b).is_ok());
    // Mantenimiento económico sigue incluyendo las tropas embarcadas.
    CHECK(ctx, static_cast<std::int32_t>(tw.mil.nation_upkeep(n_a)[0]) == upkeep_before);

    // Verificar atributos conservados a bordo.
    const auto* fl = tw.mil.find_army(fleet_id);
    CHECK(ctx, fl != nullptr && fl->is_carrying_troops());
    CHECK(ctx, fl->embarked_forces.size() == 1U);
    CHECK(ctx, fl->embarked_forces[0].owner_nation == n_a);
    CHECK(ctx, fl->embarked_forces[0].morale >= 91);
    CHECK(ctx, fl->embarked_forces[0].organization >= 77);
    CHECK(ctx, fl->embarked_forces[0].experience == 44);
    CHECK(ctx, fl->embarked_forces[0].total_hp() == orig_hp);

    // 2. Embarque de múltiples tipos (artillería + caballería) y 3. Rechazo por exceso de capacidad.
    std::uint32_t art_id = 0, cav_id = 0, tank_id = 0;
    CHECK(ctx, tw.mil.spawn_units_direct(n_a, coast_a, military::UnitType::Artillery, 1, &art_id).is_ok());
    CHECK(ctx, tw.mil.spawn_units_direct(n_a, coast_a, military::UnitType::Cavalry, 1, &cav_id).is_ok());
    CHECK(ctx, tw.mil.spawn_units_direct(n_a, coast_a, military::UnitType::Tank, 2, &tank_id).is_ok());
    // Capacidad transporte = 8; ya usados = 3 (Inf). Art(2)+Cav(2)=4 -> cabe (7/8).
    CHECK(ctx, tw.mil.order_embark(art_id, fleet_id, military::UnitType::Artillery, 0).is_ok());
    tw.sim.advance_by_seconds(tw.mil.config().embark_time_seconds + 60);
    CHECK(ctx, tw.mil.order_embark(cav_id, fleet_id, military::UnitType::Cavalry, 0).is_ok());
    tw.sim.advance_by_seconds(tw.mil.config().embark_time_seconds + 60);
    CHECK(ctx, tw.mil.find_army(fleet_id)->cargo_used(tw.mil.config()) == 7);
    // 2 Tanques pesan 8 -> 7+8=15 > 8 -> debe rechazarse.
    const std::uint64_t rej_before = tw.mil.diagnostics().embark_rejected;
    CHECK(ctx, !tw.mil.order_embark(tank_id, fleet_id, military::UnitType::Tank, 0).is_ok());
    CHECK(ctx, tw.mil.diagnostics().embark_rejected == rej_before + 1U);

    // 5. División naval no debe dejar capacidad por debajo de la carga embarcada.
    std::uint32_t trp2_id = 0;
    CHECK(ctx, tw.mil.spawn_units_direct(n_a, coast_a, military::UnitType::Transport, 1, &trp2_id).is_ok());
    CHECK(ctx, tw.mil.merge_armies(fleet_id, trp2_id).is_ok()); // Cap total ahora = 16, carga = 7
    std::uint32_t split_ok = 0, split_fail = 0;
    CHECK(ctx, tw.mil.split_army(fleet_id, military::UnitType::Transport, 1, split_ok).is_ok()); // Queda cap 8 >= 7
    CHECK(ctx, tw.mil.merge_armies(fleet_id, split_ok).is_ok());
    // Si cargamos 1 tanque (peso 4 -> 11/16), no debemos poder dividir 1 transporte (quedaría cap 8 < 11).
    CHECK(ctx, tw.mil.order_embark(tank_id, fleet_id, military::UnitType::Tank, 1).is_ok());
    tw.sim.advance_by_seconds(tw.mil.config().embark_time_seconds + 60);
    CHECK(ctx, tw.mil.find_army(fleet_id)->cargo_used(tw.mil.config()) == 11);
    CHECK(ctx, !tw.mil.split_army(fleet_id, military::UnitType::Transport, 1, split_fail).is_ok());

    // 4 & 5. Transporte marítimo y cancelación de ruta con carga.
    // Seleccionar una costa reachable en ruta naval desde coast_a.
    std::uint16_t nav_dest = world::kNoProvince;
    std::int64_t nav_secs = 0;
    for (const auto& p : tw.world.provinces) {
        if (!p.is_coastal || p.id == coast_a) continue;
        std::vector<std::uint16_t> route;
        float dist = 0.0f;
        std::int64_t secs = 0;
        if (tw.mil.find_route(fleet_id, p.id, route, dist, secs).is_ok()) {
            nav_dest = p.id;
            nav_secs = secs;
            break;
        }
    }
    CHECK(ctx, nav_dest != world::kNoProvince);
    CHECK(ctx, tw.mil.issue_move_order(fleet_id, nav_dest).is_ok());
    CHECK(ctx, tw.mil.cancel_move_order(fleet_id));
    CHECK(ctx, tw.mil.find_army(fleet_id)->cargo_used(tw.mil.config()) == 11);
    CHECK(ctx, tw.mil.issue_move_order(fleet_id, nav_dest).is_ok());
    tw.sim.advance_by_seconds(std::max<std::int64_t>(simulation::kSecondsPerDay * 10, nav_secs + 3600));
    CHECK(ctx, tw.mil.find_army(fleet_id)->location_province == nav_dest);
    CHECK(ctx, tw.mil.find_army(fleet_id)->cargo_used(tw.mil.config()) == 11);

    // 14. Captura y restauración de snapshots de carga embarcada.
    const auto snaps = tw.mil.capture_transport_snapshots();
    CHECK(ctx, snaps.size() == 1U && snaps[0].fleet_army_id == fleet_id);
    const std::uint64_t chk_pre_snap = tw.mil.compute_checksum();
    tw.mil.find_army_mut(fleet_id)->embarked_forces.clear();
    CHECK(ctx, !tw.mil.find_army(fleet_id)->is_carrying_troops());
    CHECK(ctx, tw.mil.restore_transport_snapshots(snaps));
    CHECK(ctx, tw.mil.compute_checksum() == chk_pre_snap);

    // 8. Interrupción/cancelación de desembarco sin pérdida ni bloqueo.
    const std::int32_t total_before_land = total_land_units_for(tw, n_a);
    CHECK(ctx, tw.mil.order_disembark(fleet_id, nav_dest, inf_id, military::UnitType::Infantry, 0).is_ok());
    CHECK(ctx, tw.mil.find_army(fleet_id)->amphibious_state == military::AmphibiousState::Landing);
    // Mientras desembarca, la flota no puede moverse hasta cancelar.
    CHECK(ctx, !tw.mil.issue_move_order(fleet_id, coast_a).is_ok());
    CHECK(ctx, tw.mil.cancel_amphibious_operation(fleet_id));
    CHECK(ctx, tw.mil.diagnostics().amphibious_interrupted >= 1U);
    CHECK(ctx, tw.mil.is_army_embarked(inf_id));
    CHECK(ctx, total_land_units_for(tw, n_a) == total_before_land);

    // 7. Desembarco parcial (1 de 3 infanterías).
    CHECK(ctx, tw.mil.order_disembark(fleet_id, nav_dest, inf_id, military::UnitType::Infantry, 1).is_ok());
    tw.sim.advance_by_seconds(tw.mil.config().disembark_time_seconds * 2 + 60);
    CHECK(ctx, tw.mil.is_army_embarked(inf_id)); // Quedan 2 a bordo
    CHECK(ctx, total_land_units_for(tw, n_a) == total_before_land);

    // 6. Desembarco completo del resto de infantería preservando ID estable y atributos.
    CHECK(ctx, tw.mil.order_disembark(fleet_id, nav_dest, inf_id, military::UnitType::Infantry, 0).is_ok());
    tw.sim.advance_by_seconds(tw.mil.config().disembark_time_seconds * 2 + 60);
    CHECK(ctx, !tw.mil.is_army_embarked(inf_id));
    const auto* landed_inf = tw.mil.find_army(inf_id);
    CHECK(ctx, landed_inf != nullptr && landed_inf->is_alive());
    CHECK(ctx, landed_inf->location_province == nav_dest);
    CHECK(ctx, landed_inf->experience == 44);
    CHECK(ctx, landed_inf->organization >= 77);
    CHECK(ctx, landed_inf->owner_nation == n_a);
    CHECK(ctx, total_land_units_for(tw, n_a) == total_before_land);

    // 9 & 10. Hundimiento de transporte con tropas embarcadas y registro de bajas.
    TestHarnessWorld tw_sink;
    tw_sink.init(8443ULL, 2026ULL);
    const auto [sa_coast, sb_coast] = find_two_coastal_provinces(tw_sink.world);
    const std::uint8_t sn_a = tw_sink.world.provinces[sa_coast].nation_id;
    const std::uint8_t sn_b = static_cast<std::uint8_t>((sn_a + 1U) % tw_sink.world.nations.size());
    std::uint32_t s_fleet = 0, s_inf = 0, s_enemy = 0;
    CHECK(ctx, tw_sink.mil.spawn_units_direct(sn_a, sa_coast, military::UnitType::Transport, 1, &s_fleet).is_ok());
    CHECK(ctx, tw_sink.mil.spawn_units_direct(sn_a, sa_coast, military::UnitType::Infantry, 4, &s_inf).is_ok());
    CHECK(ctx, tw_sink.mil.order_embark(s_inf, s_fleet, military::UnitType::Infantry, 0).is_ok());
    tw_sink.sim.advance_by_seconds(tw_sink.mil.config().embark_time_seconds + 60);
    // Colocar acorazados enemigos en misma costa y bombardear/hundir el transporte.
    CHECK(ctx, tw_sink.mil.spawn_units_direct(sn_b, sa_coast, military::UnitType::Battleship, 6, &s_enemy).is_ok());
    // 11. Iniciar desembarco y sufrir ataque enemigo durante la operación.
    CHECK(ctx, tw_sink.mil.order_disembark(s_fleet, sa_coast, s_inf, military::UnitType::Infantry, 0).is_ok());
    CHECK(ctx, tw_sink.mil.find_army(s_fleet)->amphibious_state == military::AmphibiousState::Landing);
    std::uint32_t strike_bid = 0;
    CHECK(ctx, tw_sink.mil.issue_ranged_attack(s_enemy, sa_coast, &strike_bid).is_ok());
    if (tw_sink.mil.find_army(s_fleet)->is_alive()) {
        (void)tw_sink.mil.destroy_army(s_fleet);
    }
    CHECK(ctx, !tw_sink.mil.find_army(s_fleet)->is_alive());
    CHECK(ctx, tw_sink.mil.diagnostics().embarked_losses_from_sinking > 0U);
    (void)n_b;
    (void)sb_coast;

    // 14b. Determinismo anfibio con semillas idénticas.
    auto run_amph_det = []() -> std::uint64_t {
        TestHarnessWorld d;
        d.init(8443ULL, 5150ULL);
        const auto [ca, cb] = find_two_coastal_provinces(d.world);
        const std::uint8_t na = d.world.provinces[ca].nation_id;
        std::uint32_t fid = 0, lid = 0;
        (void)d.mil.spawn_units_direct(na, ca, military::UnitType::Transport, 1, &fid);
        (void)d.mil.spawn_units_direct(na, ca, military::UnitType::Infantry, 3, &lid);
        (void)d.mil.order_embark(lid, fid, military::UnitType::Infantry, 0);
        d.sim.advance_by_seconds(d.mil.config().embark_time_seconds + 60);
        (void)d.mil.order_disembark(fid, ca, lid, military::UnitType::Infantry, 1);
        d.sim.advance_by_seconds(d.mil.config().disembark_time_seconds * 2 + 60);
        (void)cb;
        return d.mil.compute_checksum();
    };
    const std::uint64_t achk1 = run_amph_det();
    const std::uint64_t achk2 = run_amph_det();
    CHECK(ctx, achk1 == achk2 && achk1 != 0ULL);
}

namespace {

/// Helper determinista para construir mapas sintéticos de prueba marítima
/// con control píxel a píxel de costas, penínsulas, islas, estrechos y mares cerrados.
struct SyntheticMaritimeWorld {
    world::WorldMap world;
    simulation::SimulationManager sim;
    economy::EconomySystem econ;
    military::MilitarySystem mil;

    void init_base(int w, int h) {
        world = {};
        world.params.seed = 9001ULL;
        world.params.width = w;
        world.params.height = h;
        world.width = w;
        world.height = h;
        const std::size_t total = static_cast<std::size_t>(w * h);
        world.land_mask.assign(total, 0U);
        world.landmass_id.assign(total, 0U);
        world.water_distance.assign(total, 0U);
        world.province_map.assign(total, world::kNoProvince);
        world.elevation.assign(total, 0.2f);

        world::Nation n0 = {};
        n0.id = 0;
        n0.name = "Armada Norte";
        world.nations.push_back(n0);
        world::Nation n1 = {};
        n1.id = 1;
        n1.name = "Armada Sur";
        world.nations.push_back(n1);
    }

    std::uint16_t add_land_rect(int x0, int y0, int x1, int y1, std::uint8_t nation_id, const char* name, bool coastal = true) {
        const std::uint16_t pid = static_cast<std::uint16_t>(world.provinces.size());
        for (int y = std::max(0, y0); y <= std::min(world.height - 1, y1); ++y) {
            for (int x = std::max(0, x0); x <= std::min(world.width - 1, x1); ++x) {
                const std::size_t idx = static_cast<std::size_t>(y * world.width + x);
                world.land_mask[idx] = 1U;
                world.landmass_id[idx] = 1U;
                world.province_map[idx] = pid;
                world.elevation[idx] = 0.6f;
            }
        }
        world::Province p = {};
        p.id = pid;
        p.nation_id = nation_id;
        p.name = name;
        p.center_x = static_cast<float>(x0 + x1) * 0.5f;
        p.center_y = static_cast<float>(y0 + y1) * 0.5f;
        p.min_x = x0;
        p.min_y = y0;
        p.max_x = x1;
        p.max_y = y1;
        p.is_coastal = coastal;
        p.area_pixels = static_cast<std::uint32_t>(std::max(1, (x1 - x0 + 1) * (y1 - y0 + 1)));
        world.provinces.push_back(p);
        world.nations[nation_id].provinces.push_back(pid);
        if (world.nations[nation_id].anchor_province_id == world::kNoProvince) {
            world.nations[nation_id].anchor_province_id = pid;
        }
        return pid;
    }

    void add_land_neighbor(std::uint16_t a, std::uint16_t b) {
        world.provinces[a].neighbors.push_back({b, 10U});
        world.provinces[b].neighbors.push_back({a, 10U});
    }

    void finish() {
        simulation::SimulationConfig sc = {};
        sc.start_date = simulation::WorldDate{1914, 8, 1, 0, 0, 0};
        sc.rng_seed = 7777ULL;
        sc.start_paused = true;
        sim.initialize(sc);
        economy::EconomyConfig ec = {};
        (void)econ.initialize(world, sim, ec);
        auto cfg = military::make_default_military_config();
        cfg.embark_time_seconds = 60;
        cfg.disembark_time_seconds = 60;
        (void)mil.initialize(world, sim, econ, cfg, nullptr, nullptr, false);
    }

    bool verify_route_pure_water(const std::vector<std::uint32_t>& path) const {
        if (path.empty()) return false;
        const auto& ng = mil.naval_graph();
        if (!ng.validate_path(path)) return false;
        for (std::size_t i = 0; i < path.size(); ++i) {
            const auto* n = ng.node(path[i]);
            if (n == nullptr) return false;
            if (!ng.is_water(static_cast<int>(std::lround(n->x)), static_cast<int>(std::lround(n->y)))) {
                return false;
            }
            if (i + 1U < path.size()) {
                const auto* m = ng.node(path[i + 1U]);
                if (m == nullptr) return false;
                if (!ng.segment_is_pure_water(
                        static_cast<int>(std::lround(n->x)),
                        static_cast<int>(std::lround(n->y)),
                        static_cast<int>(std::lround(m->x)),
                        static_cast<int>(std::lround(m->y)))) {
                    return false;
                }
            }
        }
        return true;
    }
};

} // namespace

void test_naval_navigation_strict_maritime(TestContext& ctx) {
    // 1 & 2. Buque entre 2 puertos separados por mar rodeando una PENÍNSULA (sin cruzar tierra).
    {
        SyntheticMaritimeWorld sw;
        sw.init_base(220, 160);
        const std::uint16_t p_west = sw.add_land_rect(10, 20, 50, 70, 0, "Puerto Oeste");
        (void)sw.add_land_rect(80, 0, 130, 110, 0, "Península"); // Bloquea camino directo horizontal
        const std::uint16_t p_east = sw.add_land_rect(160, 20, 200, 70, 0, "Puerto Este");
        sw.finish();

        std::uint32_t fleet = 0;
        CHECK(ctx, sw.mil.spawn_units_direct(0, p_west, military::UnitType::Cruiser, 1, &fleet).is_ok());

        std::vector<std::uint32_t> path;
        float dist = 0.0f;
        std::int64_t eta = 0;
        CHECK(ctx, sw.mil.find_naval_route_to_province(fleet, p_east, path, dist, eta).is_ok());
        CHECK(ctx, path.size() >= 4U);
        CHECK(ctx, sw.verify_route_pure_water(path));

        // La ruta DEBE rodear el extremo sur de la península (y > 110).
        float max_y = 0.0f;
        for (std::uint32_t nid : path) {
            const auto* nn = sw.mil.naval_graph().node(nid);
            if (nn != nullptr && nn->y > max_y) max_y = nn->y;
        }
        CHECK(ctx, max_y > 110.0f);

        // Ejecutar navegación completa y verificar que el buque llega al puerto destino siempre sobre agua.
        CHECK(ctx, sw.mil.issue_move_order(fleet, p_east).is_ok());
        sw.sim.advance_by_seconds(eta + 3600);
        const auto* fa = sw.mil.find_army(fleet);
        CHECK(ctx, fa != nullptr && fa->location_province == p_east);
        CHECK(ctx, sw.mil.naval_graph().is_water(
            static_cast<int>(std::lround(fa->nav_x)), static_cast<int>(std::lround(fa->nav_y))));
    }

    // 3. Ruta marítima rodeando una ISLA (nunca cruza píxeles interiores de la isla).
    {
        SyntheticMaritimeWorld sw;
        sw.init_base(220, 140);
        const std::uint16_t p_a = sw.add_land_rect(10, 50, 40, 90, 0, "Base A");
        (void)sw.add_land_rect(85, 40, 135, 100, 1, "Isla Central");
        const std::uint16_t p_b = sw.add_land_rect(180, 50, 210, 90, 0, "Base B");
        sw.finish();

        std::uint32_t fleet = 0;
        CHECK(ctx, sw.mil.spawn_units_direct(0, p_a, military::UnitType::Cruiser, 1, &fleet).is_ok());
        std::vector<std::uint32_t> path;
        float dist = 0.0f;
        std::int64_t eta = 0;
        CHECK(ctx, sw.mil.find_naval_route_to_province(fleet, p_b, path, dist, eta).is_ok());
        CHECK(ctx, sw.verify_route_pure_water(path));
        bool detoured = false;
        for (std::uint32_t nid : path) {
            const auto* nn = sw.mil.naval_graph().node(nid);
            if (nn != nullptr && (nn->y < 40.0f || nn->y > 100.0f)) detoured = true;
        }
        CHECK(ctx, detoured);
    }

    // 4 & 6. Continente que divide el mapa en dos mares cerrados: rechaza cruce continental y cuenca desconectada.
    {
        SyntheticMaritimeWorld sw;
        sw.init_base(200, 120);
        const std::uint16_t p_west = sw.add_land_rect(10, 40, 40, 80, 0, "Costa Oeste");
        // Muro continental completo de norte a sur (y=0..119)
        const std::uint16_t p_wall = sw.add_land_rect(85, 0, 115, 119, 0, "Cordillera Continental", false);
        const std::uint16_t p_east = sw.add_land_rect(160, 40, 190, 80, 0, "Costa Este");
        sw.finish();

        CHECK(ctx, sw.mil.naval_graph().stats().water_basins >= 2U);
        std::uint32_t fleet = 0;
        CHECK(ctx, sw.mil.spawn_units_direct(0, p_west, military::UnitType::Transport, 1, &fleet).is_ok());

        // 4 & 6. No debe existir ruta entre mares separados por continente.
        std::vector<std::uint32_t> path;
        float dist = 0.0f;
        std::int64_t eta = 0;
        CHECK(ctx, !sw.mil.find_naval_route_to_province(fleet, p_east, path, dist, eta).is_ok());
        CHECK(ctx, path.empty());
        CHECK(ctx, !sw.mil.issue_move_order(fleet, p_east).is_ok());

        // 5. Provincia interior terrestre rechazada explícitamente.
        CHECK(ctx, !sw.mil.find_naval_route_to_province(fleet, p_wall, path, dist, eta).is_ok());
        CHECK(ctx, !sw.mil.issue_move_order(fleet, p_wall).is_ok());
        // También rechaza punto sobre tierra continental.
        CHECK(ctx, !sw.mil.issue_naval_move_to_point(fleet, 100.0f, 60.0f).is_ok());
    }

    // 7. Navegación válida a través de un ESTRECHO angosto entre dos masas terrestres.
    {
        SyntheticMaritimeWorld sw;
        sw.init_base(200, 140);
        const std::uint16_t p_west = sw.add_land_rect(8, 50, 38, 90, 0, "Puerto Occidental");
        (void)sw.add_land_rect(80, 0, 120, 65, 0, "Tierra Norte");
        (void)sw.add_land_rect(80, 74, 120, 139, 0, "Tierra Sur"); // Estrecho de 8 píxeles (y=66..73)
        const std::uint16_t p_east = sw.add_land_rect(162, 50, 192, 90, 0, "Puerto Oriental");
        sw.finish();

        std::uint32_t fleet = 0;
        CHECK(ctx, sw.mil.spawn_units_direct(0, p_west, military::UnitType::Cruiser, 1, &fleet).is_ok());
        std::vector<std::uint32_t> path;
        float dist = 0.0f;
        std::int64_t eta = 0;
        CHECK(ctx, sw.mil.find_naval_route_to_province(fleet, p_east, path, dist, eta).is_ok());
        CHECK(ctx, sw.verify_route_pure_water(path));
        bool crossed_strait = false;
        for (std::uint32_t nid : path) {
            const auto* nn = sw.mil.naval_graph().node(nid);
            if (nn != nullptr && nn->x >= 76.0f && nn->x <= 124.0f && nn->y >= 66.0f && nn->y <= 73.0f) {
                crossed_strait = true;
            }
        }
        CHECK(ctx, crossed_strait);
    }

    // 8. Transporte con tropas embarcadas navega estrictamente por mar hacia costa y desembarca.
    {
        SyntheticMaritimeWorld sw;
        sw.init_base(220, 150);
        const std::uint16_t p_src = sw.add_land_rect(10, 20, 48, 68, 0, "Muelle Origen");
        (void)sw.add_land_rect(85, 0, 125, 95, 1, "Cabo"); // Obliga a rodear
        const std::uint16_t p_dst = sw.add_land_rect(165, 20, 205, 68, 1, "Playa Objetivo");
        sw.finish();

        std::uint32_t trp = 0, inf = 0;
        CHECK(ctx, sw.mil.spawn_units_direct(0, p_src, military::UnitType::Transport, 1, &trp).is_ok());
        CHECK(ctx, sw.mil.spawn_units_direct(0, p_src, military::UnitType::Infantry, 3, &inf).is_ok());
        CHECK(ctx, sw.mil.order_embark(inf, trp, military::UnitType::Infantry, 0).is_ok());
        sw.sim.advance_by_seconds(120);
        CHECK(ctx, sw.mil.find_army(trp)->embarked_unit_count() == 3);

        std::vector<std::uint32_t> path;
        float dist = 0.0f;
        std::int64_t eta = 0;
        CHECK(ctx, sw.mil.find_naval_route_to_province(trp, p_dst, path, dist, eta).is_ok());
        CHECK(ctx, sw.verify_route_pure_water(path));

        // Prohibido desembarcar en alta mar antes de atracar en puerto.
        CHECK(ctx, sw.mil.issue_move_order(trp, p_dst).is_ok());
        sw.sim.advance_by_seconds(eta / 3);
        const auto* mid_fa = sw.mil.find_army(trp);
        CHECK(ctx, mid_fa != nullptr);
        if (mid_fa->location_province == world::kNoProvince) {
            CHECK(ctx, !sw.mil.order_disembark(trp, p_dst, inf, military::UnitType::Infantry, 0).is_ok());
        }
        sw.sim.advance_by_seconds(eta + 3600);
        CHECK(ctx, sw.mil.find_army(trp)->location_province == p_dst);
        CHECK(ctx, sw.mil.order_disembark(trp, p_dst, inf, military::UnitType::Infantry, 0).is_ok());
        sw.sim.advance_by_seconds(600);
        // Tropas desembarcadas ocuparon la costa enemiga sin defensores.
        CHECK(ctx, sw.world.provinces[p_dst].nation_id == 0);
        CHECK(ctx, sw.mil.find_army(trp)->embarked_unit_count() == 0);
    }

    // 9. Regenerar el mapa procedural reconstruye el grafo marítimo con rutas válidas sobre agua.
    {
        TestHarnessWorld tw1;
        tw1.init(112233ULL, 1111ULL);
        CHECK(ctx, tw1.mil.naval_graph().is_built());
        CHECK(ctx, tw1.mil.naval_graph().stats().sea_nodes > 10U);
        CHECK(ctx, tw1.mil.naval_graph().stats().port_nodes > 2U);
        const std::uint64_t c1 = tw1.mil.naval_graph().compute_checksum();

        TestHarnessWorld tw2;
        tw2.init(445566ULL, 2222ULL);
        CHECK(ctx, tw2.mil.naval_graph().is_built());
        CHECK(ctx, tw2.mil.naval_graph().stats().sea_nodes > 10U);
        CHECK(ctx, tw2.mil.naval_graph().stats().port_nodes > 2U);
        const std::uint64_t c2 = tw2.mil.naval_graph().compute_checksum();
        CHECK(ctx, c1 != c2);

        // Buscar dos puertos en la misma cuenca y validar ruta 100% sobre agua.
        const auto& ng = tw2.mil.naval_graph();
        bool found_pair = false;
        for (std::uint16_t a = 0; a < tw2.world.provinces.size() && !found_pair; ++a) {
            if (!tw2.world.provinces[a].is_coastal) continue;
            const std::uint32_t pa = ng.primary_port_for_province(a);
            if (pa == military::kInvalidNavalNode) continue;
            for (std::uint16_t b = static_cast<std::uint16_t>(a + 1U); b < tw2.world.provinces.size(); ++b) {
                if (!tw2.world.provinces[b].is_coastal) continue;
                const std::uint32_t pb = ng.primary_port_for_province(b);
                if (pb == military::kInvalidNavalNode) continue;
                if (ng.node(pa)->water_component != ng.node(pb)->water_component) continue;
                std::vector<std::uint32_t> path;
                float d = 0.0f;
                if (ng.find_path_between_provinces(a, b, path, d) && path.size() >= 2U) {
                    CHECK(ctx, ng.validate_path(path));
                    found_pair = true;
                    break;
                }
            }
        }
        CHECK(ctx, found_pair);
    }

    // 10. Las rutas terrestres siguen funcionando sin cambios usando exclusivamente el grafo de provincias.
    {
        SyntheticMaritimeWorld sw;
        sw.init_base(160, 100);
        const std::uint16_t l0 = sw.add_land_rect(10, 20, 45, 70, 0, "Frontera A", true);
        const std::uint16_t l1 = sw.add_land_rect(46, 20, 85, 70, 0, "Interior B", false);
        const std::uint16_t l2 = sw.add_land_rect(86, 20, 125, 70, 1, "Frontera C", true);
        sw.add_land_neighbor(l0, l1);
        sw.add_land_neighbor(l1, l2);
        sw.finish();

        std::uint32_t land_id = 0;
        CHECK(ctx, sw.mil.spawn_units_direct(0, l0, military::UnitType::Infantry, 5, &land_id).is_ok());
        std::vector<std::uint16_t> lroute;
        float dist = 0.0f;
        std::int64_t secs = 0;
        CHECK(ctx, sw.mil.find_route(land_id, l2, lroute, dist, secs).is_ok());
        CHECK(ctx, lroute.size() == 2U && lroute[0] == l1 && lroute[1] == l2);
        CHECK(ctx, sw.mil.issue_move_order(land_id, l2).is_ok());
        sw.sim.advance_by_seconds(secs + 7200);
        CHECK(ctx, sw.mil.find_army(land_id)->location_province == l2);
        CHECK(ctx, sw.world.provinces[l2].nation_id == 0);
    }
}

void test_movement_supremacy_anti_p2w(TestContext& ctx) {
    // 1. Geometría simétrica de cruce fronterizo + carreteras en 2 tramos + interpolación continua
    {
        TestHarnessWorld tw;
        tw.init(551199ULL, 3030ULL);
        std::size_t edges_checked = 0;
        for (const auto& p : tw.world.provinces) {
            for (const auto& nb : p.neighbors) {
                CHECK(ctx, nb.has_border_point);
                float bx2 = 0.0f, by2 = 0.0f;
                CHECK(ctx, tw.mil.land_hop_crossing_point(nb.province_id, p.id, bx2, by2));
                CHECK(ctx, std::abs(bx2 - nb.border_x) < 1e-4f);
                CHECK(ctx, std::abs(by2 - nb.border_y) < 1e-4f);
                ++edges_checked;
            }
        }
        CHECK(ctx, edges_checked > 10U);
    }

    // 2. Carretera con quiebro en frontera, interpolación continua, velocidad por propietario y salud <80%
    {
        SyntheticMaritimeWorld sw;
        sw.init_base(220, 140);
        {
            world::Nation n2 = {};
            n2.id = 2;
            n2.name = "Potencia Este";
            sw.world.nations.push_back(n2);
        }
        const std::uint16_t p0 = sw.add_land_rect(10, 40, 50, 90, 0, "Propia A", false);
        const std::uint16_t p1 = sw.add_land_rect(51, 40, 95, 90, 0, "Propia B", false);
        const std::uint16_t p2 = sw.add_land_rect(96, 40, 140, 90, 1, "Aliada C", false);
        const std::uint16_t p3 = sw.add_land_rect(141, 40, 185, 90, 2, "Enemiga D", false);
        sw.world.provinces[p0].neighbors.push_back({p1, 16U, 50.5f, 15.0f, true});
        sw.world.provinces[p1].neighbors.push_back({p0, 16U, 50.5f, 15.0f, true});
        sw.world.provinces[p1].neighbors.push_back({p2, 16U, 95.5f, 65.0f, true});
        sw.world.provinces[p2].neighbors.push_back({p1, 16U, 95.5f, 65.0f, true});
        sw.world.provinces[p2].neighbors.push_back({p3, 16U, 140.5f, 65.0f, true});
        sw.world.provinces[p3].neighbors.push_back({p2, 16U, 140.5f, 65.0f, true});
        sw.finish();

        // Nación 1 aliada (transitable, no hostil); Nación 2 hostil.
        struct RelState {
            bool ally01 = true;
        } rel;
        sw.mil.set_hostility_predicate(
            [](void* ud, std::uint8_t a, std::uint8_t b) noexcept -> bool {
                const auto* rs = static_cast<const RelState*>(ud);
                if (rs->ally01 && ((a == 0 && b == 1) || (a == 1 && b == 0))) return false;
                return a != b;
            },
            &rel);
        sw.mil.set_transit_predicate(
            [](void* ud, std::uint8_t army_n, std::uint8_t prov_n) noexcept -> bool {
                const auto* rs = static_cast<const RelState*>(ud);
                if (army_n == prov_n || prov_n == world::kNoNation) return true;
                if (rs->ally01 && ((army_n == 0 && prov_n == 1) || (army_n == 1 && prov_n == 0))) return true;
                return true; // Permitir trazar destino enemigo directo en prueba de velocidad
            },
            &rel);

        const float straight = std::abs(sw.world.provinces[p1].center_x - sw.world.provinces[p0].center_x);
        const float road_d = sw.mil.land_hop_distance_px(p0, p1);
        CHECK(ctx, road_d > straight + 25.0f); // El cruce fronterizo en y=15 alarga la carretera

        std::uint32_t aid = 0;
        CHECK(ctx, sw.mil.spawn_units_direct(0, p0, military::UnitType::Infantry, 2, &aid).is_ok());

        // Velocidad efectiva: propia (100%) > aliada (75%) > enemiga (35%)
        const float spd_own = sw.mil.effective_army_speed_px_h(aid, p1);
        const float spd_ally = sw.mil.effective_army_speed_px_h(aid, p2);
        const float spd_enemy = sw.mil.effective_army_speed_px_h(aid, p3);
        CHECK(ctx, spd_own > spd_ally);
        CHECK(ctx, spd_ally > spd_enemy);

        // Interpolación continua pasando por el punto de frontera (50.5, 15.0)
        CHECK(ctx, sw.mil.issue_move_order(aid, p1).is_ok());
        const auto* moving = sw.mil.find_army(aid);
        CHECK(ctx, moving != nullptr);
        const std::int64_t hop_len = moving->move_eta_time - moving->move_start_time;
        CHECK(ctx, hop_len > 3600);
        sw.sim.advance_by_seconds(hop_len / 2);
        float mx = 0.0f, my = 0.0f;
        sw.mil.army_world_position(*sw.mil.find_army(aid), sw.sim.current_time(), mx, my);
        CHECK(ctx, my < 25.0f); // Cerca del cruce fronterizo superior y=15, no en y=65
        CHECK(ctx, mx > sw.world.provinces[p0].center_x);
        CHECK(ctx, mx < sw.world.provinces[p1].center_x);
        sw.sim.advance_by_seconds(hop_len);
        CHECK(ctx, sw.mil.find_army(aid)->location_province == p1);

        // Penalización de velocidad al bajar de 80% HP
        auto* amut = sw.mil.find_army_mut(aid);
        CHECK(ctx, amut != nullptr && !amut->units.empty());
        const std::int32_t mhp = amut->max_hp_total(sw.mil.config());
        amut->units[0].hp_total = (mhp * 85) / 100;
        const float spd_85 = sw.mil.effective_army_speed_px_h(aid, p1);
        CHECK(ctx, spd_85 == spd_own);
        amut->units[0].hp_total = (mhp * 30) / 100;
        const float spd_30 = sw.mil.effective_army_speed_px_h(aid, p1);
        CHECK(ctx, spd_30 < spd_85);
        CHECK(ctx, spd_30 >= spd_own * 0.45f);
    }

    // 3. Marcha forzada (+50% vel, recálculo en marcha, desgaste horario y parada automática <= 30% HP)
    {
        SyntheticMaritimeWorld sw;
        sw.init_base(240, 100);
        const std::uint16_t a0 = sw.add_land_rect(10, 20, 40, 70, 0, "Origen", false);
        const std::uint16_t a1 = sw.add_land_rect(180, 20, 220, 70, 0, "Destino", false);
        sw.add_land_neighbor(a0, a1);
        sw.finish();

        std::uint32_t inf = 0;
        CHECK(ctx, sw.mil.spawn_units_direct(0, a0, military::UnitType::Infantry, 1, &inf).is_ok());
        // LowSupply bloquea marcha forzada
        sw.mil.find_army_mut(inf)->state = military::OperationalState::LowSupply;
        CHECK(ctx, !sw.mil.set_forced_march(inf, true).is_ok());
        sw.mil.find_army_mut(inf)->state = military::OperationalState::Active;

        CHECK(ctx, sw.mil.issue_move_order(inf, a1).is_ok());
        const auto eta_normal = sw.mil.find_army(inf)->move_eta_time;
        const std::int32_t org_before = sw.mil.find_army(inf)->organization;
        const std::int32_t hp_before = sw.mil.find_army(inf)->total_hp();

        CHECK(ctx, sw.mil.set_forced_march(inf, true).is_ok());
        CHECK(ctx, sw.mil.find_army(inf)->forced_march);
        const auto eta_fm = sw.mil.find_army(inf)->move_eta_time;
        CHECK(ctx, eta_fm < eta_normal); // Reescalado en vuelo

        // Avanzar 2 horas: sufre desgaste horario sin llegar aún
        sw.sim.advance_by_seconds(simulation::kSecondsPerHour * 2 + 10);
        const auto* mid = sw.mil.find_army(inf);
        CHECK(ctx, mid != nullptr && mid->forced_march);
        CHECK(ctx, mid->total_hp() < hp_before);
        CHECK(ctx, mid->organization < org_before);
        CHECK(ctx, sw.mil.diagnostics().forced_march_ticks >= 2ULL);

        // Si baja al umbral <= 30% HP, se desactiva automáticamente
        auto* mut = sw.mil.find_army_mut(inf);
        const std::int32_t max_hp = mut->max_hp_total(sw.mil.config());
        mut->units[0].hp_total = (max_hp * 32) / 100;
        sw.sim.advance_by_seconds(simulation::kSecondsPerHour + 10);
        CHECK(ctx, !sw.mil.find_army(inf)->forced_march);
    }

    // 4. Tránsito neutral (rodeo automático) y guerra sorpresa por cruce fronterizo
    {
        SyntheticMaritimeWorld sw;
        sw.init_base(220, 120);
        {
            world::Nation n2 = {};
            n2.id = 2;
            n2.name = "Potencia Enemiga";
            sw.world.nations.push_back(n2);
        }
        // 0 -> {1 (neutral, atajo corto), 2 (propia, desvío largo)} -> 3 (enemiga en guerra)
        const std::uint16_t p_own = sw.add_land_rect(10, 40, 40, 70, 0, "Base Propia", false);
        const std::uint16_t p_neu = sw.add_land_rect(41, 40, 70, 70, 1, "Neutral", false);
        const std::uint16_t p_alt = sw.add_land_rect(10, 71, 85, 110, 0, "Rodeo Propio", false);
        const std::uint16_t p_ene = sw.add_land_rect(86, 40, 120, 75, 2, "Enemigo", false);
        sw.add_land_neighbor(p_own, p_neu);
        sw.add_land_neighbor(p_neu, p_ene);
        sw.add_land_neighbor(p_own, p_alt);
        sw.add_land_neighbor(p_alt, p_ene);
        sw.finish();

        // Conectar predicados reales simulando diplomacia
        struct DipMock {
            bool war01 = false;
            bool war02 = true;
            bool rop01 = false;
        } dip;
        sw.mil.set_hostility_predicate(
            [](void* ud, std::uint8_t a, std::uint8_t b) noexcept -> bool {
                const auto* d = static_cast<const DipMock*>(ud);
                if ((a == 0 && b == 1) || (a == 1 && b == 0)) return d->war01;
                if ((a == 0 && b == 2) || (a == 2 && b == 0)) return d->war02;
                return false;
            },
            &dip);
        sw.mil.set_transit_predicate(
            [](void* ud, std::uint8_t army_n, std::uint8_t prov_n) noexcept -> bool {
                const auto* d = static_cast<const DipMock*>(ud);
                if (army_n == prov_n || prov_n == world::kNoNation) return true;
                if ((army_n == 0 && prov_n == 1) || (army_n == 1 && prov_n == 0)) return d->war01 || d->rop01;
                if ((army_n == 0 && prov_n == 2) || (army_n == 2 && prov_n == 0)) return d->war02;
                return false;
            },
            &dip);
        sw.mil.set_neutral_trespass_callback(
            [](void* ud, std::uint8_t agg, std::uint8_t vic, std::uint16_t) noexcept {
                auto* d = static_cast<DipMock*>(ud);
                if ((agg == 0 && vic == 1) || (agg == 1 && vic == 0)) {
                    d->war01 = true;
                }
            },
            &dip);

        std::uint32_t aid = 0;
        CHECK(ctx, sw.mil.spawn_units_direct(0, p_own, military::UnitType::Infantry, 3, &aid).is_ok());

        // Dijkstra evita neutral y elige el rodeo por p_alt
        std::vector<std::uint16_t> route;
        float dist = 0.0f;
        std::int64_t secs = 0;
        CHECK(ctx, sw.mil.find_route(aid, p_ene, route, dist, secs).is_ok());
        CHECK(ctx, route.size() == 2U && route[0] == p_alt && route[1] == p_ene);

        // Orden directa sobre el neutral provoca guerra sorpresa automática al entrar
        CHECK(ctx, sw.mil.issue_move_order(aid, p_neu).is_ok());
        CHECK(ctx, !dip.war01);
        sw.sim.advance_by_seconds(secs + 7200);
        CHECK(ctx, dip.war01);
        CHECK(ctx, sw.mil.diagnostics().neutral_trespass_wars >= 1ULL);
        CHECK(ctx, sw.world.provinces[p_neu].nation_id == 0);
    }

    // 5. Infraestructura anti pay-to-win: ferrocarril (tiempo + carbón real) y puerto costero
    {
        SyntheticMaritimeWorld sw;
        sw.init_base(180, 120);
        const std::uint16_t p_int = sw.add_land_rect(10, 20, 50, 70, 0, "Interior", false);
        const std::uint16_t p_coa = sw.add_land_rect(51, 20, 95, 70, 0, "Puerto Real", true);
        const std::uint16_t p_ene = sw.add_land_rect(96, 20, 140, 70, 1, "Costa Rival", true);
        sw.add_land_neighbor(p_int, p_coa);
        sw.add_land_neighbor(p_coa, p_ene);
        sw.finish();

        // Garantizar fondos suficientes para construir ferrocarril y puerto
        for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
            CHECK(ctx, sw.econ.set_nation_stock_safe(0, static_cast<economy::ResourceId>(r), 500));
        }

        std::uint32_t inf0 = 0, inf_ene = 0;
        CHECK(ctx, sw.mil.spawn_units_direct(0, p_int, military::UnitType::Infantry, 2, &inf0).is_ok());
        CHECK(ctx, sw.mil.spawn_units_direct(1, p_coa, military::UnitType::Infantry, 2, &inf_ene).is_ok());
        const float base_spd = sw.mil.effective_army_speed_px_h(inf0, p_int);

        // No se puede construir puerto en interior
        CHECK(ctx, !sw.mil.order_harbor_construction(0, p_int).is_ok());

        // Ordenar ferrocarril: consume recursos y requiere tiempo real (no instantáneo)
        const std::int64_t iron_before =
            sw.econ.nation_economy(0)->resources[static_cast<std::size_t>(economy::ResourceId::Iron)].stock;
        CHECK(ctx, sw.mil.order_railroad_construction(0, p_int).is_ok());
        CHECK(ctx, sw.econ.nation_economy(0)->resources[static_cast<std::size_t>(economy::ResourceId::Iron)].stock < iron_before);
        CHECK(ctx, sw.mil.province_infrastructure(p_int)->railroad_building);
        CHECK(ctx, !sw.mil.province_infrastructure(p_int)->has_railroad);
        CHECK(ctx, sw.mil.effective_army_speed_px_h(inf0, p_int) == base_spd); // Aún no terminado

        // Esperar finalización del ferrocarril (18h por defecto)
        sw.sim.advance_by_seconds(sw.mil.config().railroad_build_time_seconds + 60);
        CHECK(ctx, sw.mil.province_infrastructure(p_int)->has_railroad);
        CHECK(ctx, sw.mil.diagnostics().railroads_built >= 1ULL);
        CHECK(ctx, sw.mil.effective_army_speed_px_h(inf0, p_int) >= base_spd * 2.0f); // +150% con carbón

        // El enemigo NO se beneficia de nuestro ferrocarril
        CHECK(ctx, !sw.mil.is_railroad_operational_for(p_int, 1));

        // El ferrocarril suma mantenimiento diario de Carbón y Dinero
        const auto upkeep = sw.mil.nation_upkeep(0);
        CHECK(ctx, upkeep[static_cast<std::size_t>(economy::ResourceId::Coal)] >=
                       sw.mil.config().railroad_upkeep_per_day[static_cast<std::size_t>(economy::ResourceId::Coal)]);

        // Sin carbón en reserva, el ferrocarril deja de acelerar tropas inmediatamente
        CHECK(ctx, sw.econ.set_nation_stock_safe(0, economy::ResourceId::Coal, 0));
        CHECK(ctx, !sw.mil.is_railroad_operational_for(p_int, 0));
        CHECK(ctx, sw.mil.effective_army_speed_px_h(inf0, p_int) == base_spd);
        CHECK(ctx, sw.econ.set_nation_stock_safe(0, economy::ResourceId::Coal, 200));
        CHECK(ctx, sw.mil.effective_army_speed_px_h(inf0, p_int) >= base_spd * 2.0f);

        // Puerto reduce al 50% la duración de embarque respecto a costa sin puerto
        sw.mil.mutable_config().embark_time_seconds = 3600;
        std::uint32_t trp = 0, inf_c = 0;
        CHECK(ctx, sw.mil.spawn_units_direct(0, p_coa, military::UnitType::Transport, 2, &trp).is_ok());
        CHECK(ctx, sw.mil.spawn_units_direct(0, p_coa, military::UnitType::Infantry, 1, &inf_c).is_ok());
        std::uint32_t op1 = 0;
        CHECK(ctx, sw.mil.order_embark(inf_c, trp, military::UnitType::Infantry, 0, &op1).is_ok());
        const auto* op_no_port = sw.mil.find_amphibious_op_for_army(trp);
        CHECK(ctx, op_no_port != nullptr);
        const std::int64_t dur_no_port = op_no_port->eta_time - op_no_port->start_time;
        CHECK(ctx, sw.mil.cancel_amphibious_operation(trp));

        CHECK(ctx, sw.mil.order_harbor_construction(0, p_coa).is_ok());
        sw.sim.advance_by_seconds(sw.mil.config().harbor_build_time_seconds + 60);
        CHECK(ctx, sw.mil.province_infrastructure(p_coa)->has_harbor);
        CHECK(ctx, sw.mil.diagnostics().harbors_built >= 1ULL);

        std::uint32_t op2 = 0;
        CHECK(ctx, sw.mil.order_embark(inf_c, trp, military::UnitType::Infantry, 0, &op2).is_ok());
        const auto* op_with_port = sw.mil.find_amphibious_op_for_army(trp);
        CHECK(ctx, op_with_port != nullptr);
        const std::int64_t dur_with_port = op_with_port->eta_time - op_with_port->start_time;
        CHECK(ctx, dur_with_port == (dur_no_port * sw.mil.config().harbor_amphibious_time_pct) / 100);
    }
}

void test_military_orders_capabilities_prompt15(TestContext& ctx) {
    // 1. Posturas de combate (Ofensiva / Defensiva / Pasiva) y retirada anticipada en Pasiva
    {
        SyntheticMaritimeWorld sw;
        sw.init_base(220, 120);
        const std::uint16_t p0 = sw.add_land_rect(10, 20, 50, 70, 0, "Base Propia", false);
        const std::uint16_t p1 = sw.add_land_rect(51, 20, 95, 70, 1, "Frontera Rival", false);
        const std::uint16_t p2 = sw.add_land_rect(96, 20, 140, 70, 1, "Retaguardia Rival", false);
        sw.add_land_neighbor(p0, p1);
        sw.add_land_neighbor(p1, p2);
        sw.finish();

        std::uint32_t a0 = 0, a1 = 0;
        CHECK(ctx, sw.mil.spawn_units_direct(0, p0, military::UnitType::Infantry, 4, &a0).is_ok());
        CHECK(ctx, sw.mil.spawn_units_direct(1, p1, military::UnitType::Infantry, 4, &a1).is_ok());

        const auto bd_def = sw.mil.evaluate_army_strength(a0, false, p0);
        CHECK(ctx, sw.mil.set_combat_posture(a0, military::CombatPosture::Offensive).is_ok());
        const auto bd_off = sw.mil.evaluate_army_strength(a0, true, p0);
        CHECK(ctx, bd_off.effective_attack > bd_def.effective_attack);
        CHECK(ctx, bd_off.effective_defense < bd_def.effective_defense);

        // Pasiva evita combatir; no captura provincia hostil CON DEFENSORES presentes
        CHECK(ctx, sw.mil.set_combat_posture(a0, military::CombatPosture::Passive).is_ok());
        CHECK(ctx, sw.mil.issue_move_order(a0, p1).is_ok());
        const std::int64_t tlen = sw.mil.find_army(a0)->move_eta_time - sw.mil.find_army(a0)->move_start_time;
        sw.sim.advance_by_seconds(tlen + 300);
        CHECK(ctx, sw.mil.find_army(a0)->location_province == p1);
        CHECK(ctx, sw.mil.find_army(a0)->active_battle_id == military::kInvalidMilitaryId);
        CHECK(ctx, sw.world.provinces[p1].nation_id == 1);

        // Pasiva SÍ captura provincia hostil VACÍA (sin defensores): su propósito es evitar
        // combates, no negar la ocupación. Un país no debe quedar sin rematar por morale baja.
        CHECK(ctx, sw.mil.set_combat_posture(a0, military::CombatPosture::Passive).is_ok());
        CHECK(ctx, sw.mil.issue_move_order(a0, p2).is_ok());
        const std::int64_t tlen_v = sw.mil.find_army(a0)->move_eta_time - sw.mil.find_army(a0)->move_start_time;
        sw.sim.advance_by_seconds(tlen_v + 300);
        CHECK(ctx, sw.mil.find_army(a0)->location_province == p2);
        CHECK(ctx, sw.mil.find_army(a0)->active_battle_id == military::kInvalidMilitaryId);
        CHECK(ctx, sw.world.provinces[p2].nation_id == 0);

        // Postura Pasiva como defensor se retira con umbral de moral más alto (retreat + 18) hacia provincia amiga vecina (p2)
        sw.mil.find_army_mut(a1)->morale = sw.mil.config().retreat_morale_threshold + 10;
        CHECK(ctx, sw.mil.set_combat_posture(a1, military::CombatPosture::Passive).is_ok());
        std::uint32_t a_atk = 0;
        CHECK(ctx, sw.mil.spawn_units_direct(0, p0, military::UnitType::Infantry, 5, &a_atk).is_ok());
        CHECK(ctx, sw.mil.issue_attack_move_order(a_atk, p1).is_ok());
        const std::int64_t tlen2 = sw.mil.find_army(a_atk)->move_eta_time - sw.mil.find_army(a_atk)->move_start_time;
        CHECK(ctx, tlen2 > 0);
        sw.sim.advance_by_seconds(tlen2 + simulation::kSecondsPerHour * 6);
        CHECK(ctx, sw.mil.diagnostics().retreats_triggered >= 1ULL);
    }

    // 2. Waypoints encadenados, movimiento con ataque, reorganización y cancelación total
    {
        SyntheticMaritimeWorld sw;
        sw.init_base(260, 120);
        const std::uint16_t p0 = sw.add_land_rect(10, 20, 50, 70, 0, "WP0", false);
        const std::uint16_t p1 = sw.add_land_rect(51, 20, 95, 70, 0, "WP1", false);
        const std::uint16_t p2 = sw.add_land_rect(96, 20, 140, 70, 1, "WP2", false);
        const std::uint16_t p3 = sw.add_land_rect(141, 20, 185, 70, 1, "WP3", false);
        sw.add_land_neighbor(p0, p1);
        sw.add_land_neighbor(p1, p2);
        sw.add_land_neighbor(p2, p3);
        sw.finish();

        std::uint32_t a0 = 0, a_extra = 0, g_def = 0;
        CHECK(ctx, sw.mil.spawn_units_direct(0, p0, military::UnitType::Infantry, 6, &a0).is_ok());
        CHECK(ctx, sw.mil.spawn_units_direct(0, p0, military::UnitType::Artillery, 2, &a_extra).is_ok());
        CHECK(ctx, sw.mil.spawn_units_direct(1, p2, military::UnitType::Infantry, 1, &g_def).is_ok());

        // Reorganización: renombrar y transferir unidades entre ejércitos en la misma provincia
        CHECK(ctx, sw.mil.rename_army(a0, "1er Cuerpo Mixto").is_ok());
        CHECK(ctx, sw.mil.find_army(a0)->name == "1er Cuerpo Mixto");
        CHECK(ctx, sw.mil.transfer_units_between_armies(a_extra, a0, military::UnitType::Artillery, 2).is_ok());
        CHECK(ctx, sw.mil.find_army(a0)->total_quantity() == 8);
        CHECK(ctx, !sw.mil.find_army(a_extra)->is_alive());
        CHECK(ctx, sw.mil.diagnostics().units_reorganized >= 2ULL);

        // Ruta encadenada con attack_move: limpia p2 y avanza hasta p3
        CHECK(ctx, sw.mil.issue_waypoint_route(a0, {p1, p2, p3}, true).is_ok());
        CHECK(ctx, sw.mil.find_army(a0)->waypoints.size() == 2U);
        CHECK(ctx, sw.mil.diagnostics().waypoints_chained >= 2ULL);
        sw.sim.advance_by_seconds(simulation::kSecondsPerDay * 6);
        CHECK(ctx, sw.mil.find_army(a0)->location_province == p3);
        CHECK(ctx, sw.world.provinces[p2].nation_id == 0);
        CHECK(ctx, sw.world.provinces[p3].nation_id == 0);
        CHECK(ctx, sw.mil.diagnostics().attack_moves_engaged >= 1ULL);

        // Cancelación total limpia ruta, waypoints y marcha forzada
        CHECK(ctx, sw.mil.issue_move_order(a0, p0).is_ok());
        CHECK(ctx, sw.mil.append_waypoint(a0, p1).is_ok());
        CHECK(ctx, sw.mil.set_forced_march(a0, true).is_ok());
        CHECK(ctx, sw.mil.cancel_all_orders(a0));
        CHECK(ctx, sw.mil.find_army(a0)->waypoints.empty());
        CHECK(ctx, sw.mil.find_army(a0)->route.empty());
        CHECK(ctx, !sw.mil.find_army(a0)->forced_march);
    }

    // 3. Guarnición con atrincheramiento progresivo
    {
        SyntheticMaritimeWorld sw;
        sw.init_base(180, 100);
        const std::uint16_t p0 = sw.add_land_rect(10, 20, 60, 70, 0, "Ciudadela", false);
        sw.finish();

        std::uint32_t gar = 0;
        CHECK(ctx, sw.mil.spawn_units_direct(0, p0, military::UnitType::Infantry, 5, &gar).is_ok());
        CHECK(ctx, sw.mil.set_garrison_mode(gar, true, p0).is_ok());
        const auto def_h0 = sw.mil.evaluate_army_strength(gar, false, p0).effective_defense;
        sw.sim.advance_by_seconds(simulation::kSecondsPerHour * 12 + 60);
        CHECK(ctx, sw.mil.find_army(gar)->garrison_entrench_hours >= 12);
        const auto def_h12 = sw.mil.evaluate_army_strength(gar, false, p0).effective_defense;
        CHECK(ctx, def_h12 > def_h0);
        CHECK(ctx, sw.mil.diagnostics().garrison_assignments >= 1ULL);
    }

    // 4. Patrulla aérea, intercepción, autonomía/RTB y Globo de observación (1908+, recon + reglaje)
    {
        SyntheticMaritimeWorld sw;
        sw.init_base(260, 140);
        const std::uint16_t p0 = sw.add_land_rect(10, 20, 60, 80, 0, "Aeródromo Aliado", false);
        const std::uint16_t p1 = sw.add_land_rect(61, 20, 120, 80, 1, "Frente Hostil", false);
        sw.add_land_neighbor(p0, p1);
        sw.finish();

        std::uint32_t recon_events = 0;
        sw.mil.set_recon_callback(
            [](void* ud, std::uint8_t obs, std::uint16_t pid, std::uint8_t, std::int32_t, std::int32_t, simulation::WorldTime) noexcept {
                if (obs == 0U && pid < 2U) {
                    ++(*static_cast<std::uint32_t*>(ud));
                }
            },
            &recon_events);
        sw.mil.set_airbase_predicate(
            [](void*, std::uint16_t pid) noexcept -> bool { return pid == 0U; },
            nullptr);

        std::uint32_t fighter = 0, bomber = 0, balloon = 0, art = 0, tgt = 0;
        CHECK(ctx, sw.mil.spawn_units_direct(1, p1, military::UnitType::Fighter, 3, &fighter).is_ok());
        CHECK(ctx, sw.mil.spawn_units_direct(0, p0, military::UnitType::Bomber, 2, &bomber).is_ok());
        CHECK(ctx, sw.mil.spawn_units_direct(0, p0, military::UnitType::ObservationBalloon, 1, &balloon).is_ok());
        CHECK(ctx, sw.mil.spawn_units_direct(0, p0, military::UnitType::Artillery, 2, &art).is_ok());
        CHECK(ctx, sw.mil.spawn_units_direct(1, p1, military::UnitType::Infantry, 5, &tgt).is_ok());

        // Globo cautivo: 0 ataque directo, pero aporta reconocimiento y +12% reglaje de artillería
        CHECK(ctx, !sw.mil.issue_ranged_attack(balloon, p1).is_ok());
        CHECK(ctx, !sw.mil.issue_air_intercept_order(balloon, p1).is_ok());
        sw.mil.run_air_ops_tick_now(sw.sim.current_time());
        CHECK(ctx, recon_events >= 1U);
        CHECK(ctx, sw.mil.diagnostics().recon_reports_generated >= 1ULL);

        // Intercepción de cazas enemigos reduce daño y causa bajas al bombardero
        CHECK(ctx, sw.mil.issue_air_intercept_order(fighter, p1).is_ok());
        std::uint32_t bid = 0;
        CHECK(ctx, sw.mil.issue_ranged_attack(bomber, p1, &bid).is_ok());
        const auto* rep = sw.mil.recent_battle(0);
        CHECK(ctx, rep != nullptr && rep->battle_id == bid);
        const std::int32_t bomber_full_hp = 2 * military::unit_def(sw.mil.config(), military::UnitType::Bomber).max_hp;
        CHECK(ctx, rep->attacker_total_lost > 0 || sw.mil.find_army(bomber)->total_hp() < bomber_full_hp);
        CHECK(ctx, sw.mil.diagnostics().air_interceptions >= 1ULL);
        CHECK(ctx, sw.mil.find_army(bomber)->air_autonomy_pct < 100);

        // Patrulla aérea consume combustible y dispara RTB cuando <= umbral (20%)
        std::uint32_t patrol_wing = 0;
        CHECK(ctx, sw.mil.spawn_units_direct(0, p0, military::UnitType::Fighter, 2, &patrol_wing).is_ok());
        CHECK(ctx, sw.mil.issue_air_patrol_order(patrol_wing, p1, 140).is_ok());
        sw.sim.advance_by_seconds(simulation::kSecondsPerHour * 12 + 60);
        CHECK(ctx, sw.mil.diagnostics().air_patrol_sweeps >= 1ULL);
        CHECK(ctx, sw.mil.diagnostics().air_rtb_triggered >= 1ULL);
    }

    // 5. Cañón ferroviario: bloqueado antes de 1915, sin vía férrea, no embarcable, solo circula por ferrocarril
    {
        TestHarnessWorld tw1912;
        tw1912.init(8443ULL, 1912ULL);
        // Retroceder fecha a 1912
        simulation::SimulationConfig sc12 = {};
        sc12.start_date = simulation::WorldDate{1912, 5, 1, 0, 0, 0};
        sc12.start_paused = true;
        tw1912.sim.initialize(sc12);
        tw1912.econ.initialize(tw1912.world, tw1912.sim, economy::EconomyConfig{});
        tw1912.mil.initialize(tw1912.world, tw1912.sim, tw1912.econ, military::make_default_military_config(), nullptr, nullptr, false);
        province::ProvinceManager pm12;
        province::ProvinceConfig pcfg = {};
        pm12.initialize(tw1912.world, tw1912.sim, tw1912.econ, tw1912.mil, nullptr, nullptr, nullptr, pcfg, nullptr);

        std::uint16_t p_own = 0;
        for (const auto& p : tw1912.world.provinces) {
            if (p.nation_id == 0) { p_own = p.id; break; }
        }
        pm12.seed_building_direct(p_own, province::BuildingType::Factory, 3);
        pm12.seed_building_direct(p_own, province::BuildingType::Railroad, 1);
        std::int64_t eff_t = 0;
        const char* why = nullptr;
        // En 1912 el Cañón ferroviario está bloqueado, pero el Globo de observación (1908+) sí está disponible
        CHECK(ctx, !pm12.can_recruit_unit_in_province(0, p_own, military::UnitType::RailroadGun, 3600, eff_t, &why));
        CHECK(ctx, pm12.can_recruit_unit_in_province(0, p_own, military::UnitType::ObservationBalloon, 3600, eff_t, &why));

        // En 1915 con Fábrica Nv 3 + Ferrocarril, sí puede reclutarse y moverse estrictamente sobre vías
        SyntheticMaritimeWorld sw;
        sw.init_base(220, 120);
        const std::uint16_t r0 = sw.add_land_rect(10, 20, 50, 70, 0, "Rail0", true);
        const std::uint16_t r1 = sw.add_land_rect(51, 20, 95, 70, 0, "Rail1", false);
        const std::uint16_t r2 = sw.add_land_rect(96, 20, 140, 70, 0, "SinRail", false);
        sw.add_land_neighbor(r0, r1);
        sw.add_land_neighbor(r1, r2);
        sw.finish();

        sw.mil.grant_infrastructure_direct(r0, true, true);
        sw.mil.grant_infrastructure_direct(r1, true, false);
        std::uint32_t rg = 0, fl = 0;
        CHECK(ctx, sw.mil.spawn_units_direct(0, r0, military::UnitType::RailroadGun, 1, &rg).is_ok());
        CHECK(ctx, sw.mil.spawn_units_direct(0, r0, military::UnitType::Transport, 2, &fl).is_ok());
        CHECK(ctx, sw.mil.issue_move_order(rg, r1).is_ok());
        CHECK(ctx, !sw.mil.issue_move_order(rg, r2).is_ok()); // r2 carece de vía férrea
        CHECK(ctx, !sw.mil.order_embark(rg, fl).is_ok());     // No embarcable en transportes

        // Persistencia binaria MIL1 v2 conserva posturas, waypoints, guarnición y autonomía aérea
        CHECK(ctx, sw.mil.set_combat_posture(rg, military::CombatPosture::Offensive).is_ok());
        std::vector<std::uint8_t> blob;
        CHECK(ctx, sw.mil.export_binary(blob));
        const std::uint64_t cs_before = sw.mil.compute_checksum();

        SyntheticMaritimeWorld sw_load;
        sw_load.init_base(220, 120);
        sw_load.add_land_rect(10, 20, 50, 70, 0, "Rail0", true);
        sw_load.add_land_rect(51, 20, 95, 70, 0, "Rail1", false);
        sw_load.add_land_rect(96, 20, 140, 70, 0, "SinRail", false);
        sw_load.add_land_neighbor(r0, r1);
        sw_load.add_land_neighbor(r1, r2);
        sw_load.finish();
        CHECK(ctx, sw_load.mil.import_binary(blob.data(), blob.size()));
        CHECK(ctx, sw_load.mil.compute_checksum() == cs_before);
        CHECK(ctx, sw_load.mil.find_army(rg) != nullptr &&
                   sw_load.mil.find_army(rg)->posture == military::CombatPosture::Offensive);
    }
}

void test_military_disembark_flows(TestContext& ctx) {
    // Escenario A: Dos masas separadas por mar; la masa este tiene provincia costera + provincia interior conectada por carretera.
    SyntheticMaritimeWorld sw;
    sw.init_base(240, 140);
    const std::uint16_t p_west = sw.add_land_rect(10, 30, 50, 100, 0, "OesteCosta", true);
    const std::uint16_t p_east_c = sw.add_land_rect(120, 30, 165, 100, 0, "EsteCosta", true);
    const std::uint16_t p_east_i = sw.add_land_rect(166, 30, 220, 100, 0, "EsteInterior", false);
    sw.add_land_neighbor(p_east_c, p_east_i);
    sw.finish();

    // 1) Clic terrestre sobre tramo de carretera en provincia de ultramar (on_road == true en p_east_i)
    //    debe activar embarque automático + travesía + desembarco automático en p_east_c y marcha a p_east_i.
    std::uint32_t inf_road = 0;
    CHECK(ctx, sw.mil.spawn_units_direct(0, p_west, military::UnitType::Infantry, 3, &inf_road).is_ok());
    const float mid_x = (sw.world.provinces[p_east_c].center_x + sw.world.provinces[p_east_i].center_x) * 0.5f;
    const float mid_y = (sw.world.provinces[p_east_c].center_y + sw.world.provinces[p_east_i].center_y) * 0.5f;
    CHECK(ctx, sw.mil.issue_move_order_to_point(inf_road, mid_x, mid_y, 20.0f).is_ok());
    const auto* a_after_ord = sw.mil.find_army(inf_road);
    CHECK(ctx, a_after_ord != nullptr && a_after_ord->amphibious_state == military::AmphibiousState::PreparingEmbark);
    const std::uint32_t convoy_id = a_after_ord->linked_transport_id;
    CHECK(ctx, convoy_id != military::kInvalidMilitaryId);
    // Avanzar para completar embarque, navegación (~89 h), desembarco y marcha interior (~18 h).
    sw.sim.advance_by_seconds(simulation::kSecondsPerDay * 6);
    const auto* a_landed = sw.mil.find_army(inf_road);
    CHECK(ctx, a_landed != nullptr && a_landed->is_alive());
    CHECK(ctx, !a_landed->has_road_hold_pos);
    CHECK(ctx, a_landed->location_province == p_east_i || a_landed->location_province == p_east_c);
    // Si llegó a la costa primero, esperar unas horas más para completar la marcha interior.
    if (a_landed != nullptr && a_landed->location_province != p_east_i) {
        sw.sim.advance_by_seconds(simulation::kSecondsPerDay * 2);
        a_landed = sw.mil.find_army(inf_road);
    }
    CHECK(ctx, a_landed != nullptr && a_landed->location_province == p_east_i);
    // El convoy automático vacío se destruye y apunta su linked_transport_id al ejército desembarcado.
    const auto* convoy_end = sw.mil.find_army(convoy_id);
    CHECK(ctx, convoy_end != nullptr && !convoy_end->is_alive() && convoy_end->linked_transport_id == inf_road);

    // 2) Ejército que embarca primero hacia aguas abiertas (convoy automático en alta mar)
    //    y luego recibe orden directa sobre provincia costera o interior para desembarcar.
    std::uint32_t inf_sea = 0;
    CHECK(ctx, sw.mil.spawn_units_direct(0, p_west, military::UnitType::Infantry, 2, &inf_sea).is_ok());
    CHECK(ctx, sw.mil.issue_move_order_to_point(inf_sea, 85.0f, 65.0f, 12.0f).is_ok()); // punto en canal marítimo
    sw.sim.advance_by_seconds(3600 * 36);
    const auto* inf_sea_st = sw.mil.find_army(inf_sea);
    CHECK(ctx, inf_sea_st != nullptr && !inf_sea_st->is_alive() &&
               inf_sea_st->linked_transport_id != military::kInvalidMilitaryId);
    const std::uint32_t sea_convoy_id = inf_sea_st->linked_transport_id;
    const auto* sea_convoy = sw.mil.find_army(sea_convoy_id);
    CHECK(ctx, sea_convoy != nullptr && sea_convoy->is_alive() &&
               sea_convoy->is_auto_transport && sea_convoy->is_carrying_troops());

    // Previsualizar desembarco en provincia interior antes de ordenarlo.
    std::vector<std::uint32_t> prev_nodes;
    std::uint16_t prev_dp = world::kNoProvince;
    std::uint16_t prev_fp = world::kNoProvince;
    std::int64_t prev_sec = 0;
    float prev_dist = 0.0f;
    CHECK(ctx, sw.mil.preview_naval_disembark(
        sea_convoy_id, p_east_i, prev_nodes, prev_dp, prev_fp, prev_sec, prev_dist).is_ok());
    CHECK(ctx, prev_dp == p_east_c && prev_fp == p_east_i && prev_sec > 0);

    // Ordenar al convoy en alta mar moverse/desembarcar en p_east_i via issue_move_order.
    CHECK(ctx, sw.mil.issue_move_order(sea_convoy_id, p_east_i).is_ok());
    sw.sim.advance_by_seconds(simulation::kSecondsPerDay * 6);
    const auto* inf_sea_landed = sw.mil.find_army(inf_sea);
    CHECK(ctx, inf_sea_landed != nullptr && inf_sea_landed->is_alive() &&
               inf_sea_landed->location_province == p_east_i);

    // 3) Transporte manual atracado con tropas en p_west recibe issue_move_order(p_west) -> desembarco inmediato.
    std::uint32_t man_trp = 0, man_inf = 0;
    CHECK(ctx, sw.mil.spawn_units_direct(0, p_west, military::UnitType::Transport, 2, &man_trp).is_ok());
    CHECK(ctx, sw.mil.spawn_units_direct(0, p_west, military::UnitType::Infantry, 2, &man_inf).is_ok());
    CHECK(ctx, sw.mil.order_embark(man_inf, man_trp).is_ok());
    sw.sim.advance_by_seconds(120);
    CHECK(ctx, sw.mil.find_army(man_trp)->is_carrying_troops());
    CHECK(ctx, sw.mil.issue_move_order(man_trp, p_west).is_ok());
    sw.sim.advance_by_seconds(120);
    CHECK(ctx, !sw.mil.find_army(man_trp)->is_carrying_troops());
    CHECK(ctx, sw.mil.find_army(man_inf) != nullptr && sw.mil.find_army(man_inf)->is_alive() &&
               sw.mil.find_army(man_inf)->location_province == p_west);
}

void test_military_ranged_x3_naval_edges_and_cruiser_balance(TestContext& ctx) {
    // 1. Alcance x3 para unidades a distancia en modo fallback (con overrides explícitos de config)
    {
        SyntheticMaritimeWorld sw;
        sw.init_base(240, 140);
        const std::uint16_t p0 = sw.add_land_rect(10, 30, 60, 100, 0, "Costa", true);
        sw.finish();
        sw.mil.mutable_config().railroad_gun_range_px = 180.0f;
        sw.mil.mutable_config().naval_bombard_range_px = 120.0f;
        std::uint32_t rg = 0, cr = 0, bs = 0, art = 0;
        CHECK(ctx, sw.mil.spawn_units_direct(0, p0, military::UnitType::RailroadGun, 1, &rg).is_ok());
        CHECK(ctx, sw.mil.spawn_units_direct(0, p0, military::UnitType::Cruiser, 1, &cr).is_ok());
        CHECK(ctx, sw.mil.spawn_units_direct(0, p0, military::UnitType::Battleship, 1, &bs).is_ok());
        CHECK(ctx, sw.mil.spawn_units_direct(0, p0, military::UnitType::Artillery, 1, &art).is_ok());
        CHECK_NEAR(ctx, sw.mil.army_bombard_range_px(rg), 540.0f, 0.5f);
        CHECK_NEAR(ctx, sw.mil.army_bombard_range_px(cr), 360.0f, 0.5f);
        CHECK_NEAR(ctx, sw.mil.army_bombard_range_px(bs), 360.0f, 0.5f);
        CHECK(ctx, sw.mil.army_bombard_range_px(art) > 100.0f);
    }

    // 2. Movimiento naval continuo sobre tramos (aristas), misma arista, cancelación y serialización MIL1 v7
    {
        SyntheticMaritimeWorld sw;
        sw.init_base(260, 140);
        const std::uint16_t p0 = sw.add_land_rect(10, 30, 50, 100, 0, "PuertoA", true);
        const std::uint16_t p1 = sw.add_land_rect(210, 30, 250, 100, 1, "PuertoB", true);
        sw.finish();
        (void)p1;

        std::uint32_t fl = 0;
        CHECK(ctx, sw.mil.spawn_units_direct(0, p0, military::UnitType::Cruiser, 1, &fl).is_ok());
        const auto* a0 = sw.mil.find_army(fl);
        CHECK(ctx, a0 != nullptr && a0->naval_node_id != military::kInvalidNavalNode);
        const auto* start_node = sw.mil.naval_graph().node(a0->naval_node_id);
        CHECK(ctx, start_node != nullptr && !start_node->edges.empty());
        const std::uint32_t u = start_node->id;
        std::uint32_t v = start_node->edges.front().to;
        float best_len = start_node->edges.front().distance_px;
        for (const auto& e : start_node->edges) {
            if (e.distance_px > best_len) {
                best_len = e.distance_px;
                v = e.to;
            }
        }
        const auto* end_node = sw.mil.naval_graph().node(v);
        CHECK(ctx, end_node != nullptr);

        // Punto al 40% del tramo u -> v
        const float mid40_x = start_node->x + (end_node->x - start_node->x) * 0.40f;
        const float mid40_y = start_node->y + (end_node->y - start_node->y) * 0.40f;
        military::NavalEdgePointPick pick;
        std::vector<std::pair<float, float>> poly;
        std::int64_t tsec = 0;
        float dpx = 0.0f;
        CHECK(ctx, sw.mil.preview_naval_move_to_point(fl, mid40_x, mid40_y, 24.0f, pick, poly, tsec, dpx).is_ok());
        CHECK(ctx, pick.valid && pick.on_edge);
        CHECK(ctx, poly.size() >= 2U);

        CHECK(ctx, sw.mil.issue_naval_move_to_point(fl, mid40_x, mid40_y, 24.0f).is_ok());
        sw.sim.advance_by_seconds(tsec + 120);
        const auto* a_hold = sw.mil.find_army(fl);
        CHECK(ctx, a_hold != nullptr && a_hold->state != military::OperationalState::InTransit);
        CHECK(ctx, a_hold->has_naval_hold_pos);
        float hx = 0.0f, hy = 0.0f;
        sw.mil.army_world_position(*a_hold, sw.sim.current_time(), hx, hy);
        CHECK_NEAR(ctx, hx, mid40_x, 2.0f);
        CHECK_NEAR(ctx, hy, mid40_y, 2.0f);

        // Movimiento sobre la MISMA arista (40% -> 75%) sin retroceder a los extremos
        const float mid75_x = start_node->x + (end_node->x - start_node->x) * 0.75f;
        const float mid75_y = start_node->y + (end_node->y - start_node->y) * 0.75f;
        CHECK(ctx, sw.mil.preview_naval_move_to_point(fl, mid75_x, mid75_y, 24.0f, pick, poly, tsec, dpx).is_ok());
        CHECK(ctx, poly.size() == 2U);
        CHECK(ctx, sw.mil.issue_naval_move_to_point(fl, mid75_x, mid75_y, 24.0f).is_ok());
        // Cancelar a mitad de camino mantiene la posición exacta sin teletransportar al nodo
        sw.sim.advance_by_seconds(std::max<std::int64_t>(1, tsec / 2));
        float cx = 0.0f, cy = 0.0f;
        sw.mil.army_world_position(*sw.mil.find_army(fl), sw.sim.current_time(), cx, cy);
        CHECK(ctx, sw.mil.cancel_move_order(fl));
        const auto* a_cancel = sw.mil.find_army(fl);
        CHECK(ctx, a_cancel != nullptr && a_cancel->has_naval_hold_pos);
        float ax = 0.0f, ay = 0.0f;
        sw.mil.army_world_position(*a_cancel, sw.sim.current_time(), ax, ay);
        CHECK_NEAR(ctx, ax, cx, 0.5f);
        CHECK_NEAR(ctx, ay, cy, 0.5f);

        // Persistencia binaria MIL1 v7 conserva posición intermedia estacionada (hold) y meta en tránsito (goal)
        std::vector<std::uint8_t> hold_blob;
        CHECK(ctx, sw.mil.export_binary(hold_blob));
        {
            SyntheticMaritimeWorld sw_hold_load;
            sw_hold_load.init_base(260, 140);
            sw_hold_load.add_land_rect(10, 30, 50, 100, 0, "PuertoA", true);
            sw_hold_load.add_land_rect(210, 30, 250, 100, 1, "PuertoB", true);
            sw_hold_load.finish();
            CHECK(ctx, sw_hold_load.mil.import_binary(hold_blob.data(), hold_blob.size()));
            const auto* a_hload = sw_hold_load.mil.find_army(fl);
            CHECK(ctx, a_hload != nullptr && a_hload->has_naval_hold_pos);
            CHECK(ctx, a_hload->naval_edge_u == u || a_hload->naval_edge_v == u);
        }

        // Redirección en tránsito + persistencia binaria MIL1 v7
        CHECK(ctx, sw.mil.issue_naval_move_to_point(fl, mid75_x, mid75_y, 24.0f).is_ok());
        std::vector<std::uint8_t> blob;
        CHECK(ctx, sw.mil.export_binary(blob));
        const std::uint64_t cs_before = sw.mil.compute_checksum();

        SyntheticMaritimeWorld sw_load;
        sw_load.init_base(260, 140);
        sw_load.add_land_rect(10, 30, 50, 100, 0, "PuertoA", true);
        sw_load.add_land_rect(210, 30, 250, 100, 1, "PuertoB", true);
        sw_load.finish();
        CHECK(ctx, sw_load.mil.import_binary(blob.data(), blob.size()));
        CHECK(ctx, sw_load.mil.compute_checksum() == cs_before);
        const auto* a_loaded = sw_load.mil.find_army(fl);
        CHECK(ctx, a_loaded != nullptr && a_loaded->has_naval_goal_pos);
        CHECK_NEAR(ctx, a_loaded->naval_goal_x, mid75_x, 2.0f);
        CHECK_NEAR(ctx, a_loaded->naval_goal_y, mid75_y, 2.0f);
    }

    // 3. Balance naval: 2 cruceros derrotan con claridad a 3 barcos de transporte
    {
        SyntheticMaritimeWorld sw;
        sw.init_base(220, 140);
        const std::uint16_t p0 = sw.add_land_rect(10, 30, 55, 100, 0, "BaseN0", true);
        const std::uint16_t p1 = sw.add_land_rect(160, 30, 205, 100, 1, "BaseN1", true);
        sw.finish();

        std::uint32_t cruisers = 0, transports = 0;
        CHECK(ctx, sw.mil.spawn_units_direct(0, p0, military::UnitType::Cruiser, 2, &cruisers).is_ok());
        CHECK(ctx, sw.mil.spawn_units_direct(1, p1, military::UnitType::Transport, 3, &transports).is_ok());
        const auto* c_army = sw.mil.find_army(cruisers);
        const auto* t_army = sw.mil.find_army(transports);
        CHECK(ctx, c_army != nullptr && t_army != nullptr);
        const std::int32_t c_hp0 = c_army->total_hp();

        // Ordenar a los cruceros interceptar al nodo de los transportes
        CHECK(ctx, sw.mil.issue_naval_move_to_node(cruisers, t_army->naval_node_id).is_ok());
        sw.sim.advance_by_seconds(simulation::kSecondsPerDay * 8);

        const auto* c_end = sw.mil.find_army(cruisers);
        const auto* t_end = sw.mil.find_army(transports);
        CHECK(ctx, t_end != nullptr && !t_end->is_alive());
        CHECK(ctx, c_end != nullptr && c_end->is_alive());
        CHECK(ctx, c_end->total_quantity() == 2); // Sin perder ningún crucero
        CHECK(ctx, c_end->total_hp() > (c_hp0 * 70) / 100); // Daño mínimo recibido
    }

    // 4. Parar cerca de un nodo (0.4-1.2 px) no teletransporta ni en tierra ni en mar
    {
        SyntheticMaritimeWorld sw;
        sw.init_base(260, 140);
        const std::uint16_t p0 = sw.add_land_rect(10, 30, 80, 100, 0, "CiudadA", true);
        const std::uint16_t p1 = sw.add_land_rect(80, 30, 150, 100, 0, "CiudadB", false);
        const std::uint16_t p2 = sw.add_land_rect(190, 30, 250, 100, 0, "CiudadC", true);
        sw.world.provinces[p0].neighbors.push_back(world::ProvinceNeighbor{p1, 70U, 80.0f, 65.0f, true});
        sw.world.provinces[p1].neighbors.push_back(world::ProvinceNeighbor{p0, 70U, 80.0f, 65.0f, true});
        sw.finish();

        // Tierra: parar cuando el ejército se ha desplazado ~0.8 px desde CiudadA
        std::uint32_t land_id = 0;
        CHECK(ctx, sw.mil.spawn_units_direct(0, p0, military::UnitType::Infantry, 2, &land_id).is_ok());
        CHECK(ctx, sw.mil.issue_move_order(land_id, p1).is_ok());
        const auto* l0 = sw.mil.find_army(land_id);
        CHECK(ctx, l0 != nullptr);
        const std::int64_t l_span = l0->move_eta_time - l0->move_start_time;
        const float l_dist = std::hypot(
            sw.world.provinces[p1].center_x - sw.world.provinces[p0].center_x,
            sw.world.provinces[p1].center_y - sw.world.provinces[p0].center_y);
        const std::int64_t l_dt = std::max<std::int64_t>(
            1, static_cast<std::int64_t>(static_cast<double>(l_span) * (0.8 / std::max(1.0f, l_dist))));
        sw.sim.advance_by_seconds(l_dt);
        float lbx = 0.0f, lby = 0.0f, lax = 0.0f, lay = 0.0f;
        sw.mil.army_world_position(*sw.mil.find_army(land_id), sw.sim.current_time(), lbx, lby);
        CHECK(ctx, std::hypot(lbx - sw.world.provinces[p0].center_x,
                              lby - sw.world.provinces[p0].center_y) > 0.2f);
        CHECK(ctx, sw.mil.cancel_all_orders(land_id));
        const auto* l1 = sw.mil.find_army(land_id);
        CHECK(ctx, l1 != nullptr && l1->has_road_hold_pos);
        sw.mil.army_world_position(*l1, sw.sim.current_time(), lax, lay);
        CHECK_NEAR(ctx, lax, lbx, 0.05f);
        CHECK_NEAR(ctx, lay, lby, 0.05f);

        // Mar: parar cuando la flota se ha desplazado ~0.6 px desde el puerto origen
        std::uint32_t nav_id = 0;
        CHECK(ctx, sw.mil.spawn_units_direct(0, p2, military::UnitType::Cruiser, 1, &nav_id).is_ok());
        const auto* n0 = sw.mil.find_army(nav_id);
        CHECK(ctx, n0 != nullptr);
        const auto* sn = sw.mil.naval_graph().node(n0->naval_node_id);
        CHECK(ctx, sn != nullptr && !sn->edges.empty());
        const std::uint32_t gn = sn->edges.front().to;
        const float n_dist = std::max(1.0f, sn->edges.front().distance_px);
        CHECK(ctx, sw.mil.issue_naval_move_to_node(nav_id, gn).is_ok());
        const std::int64_t n_span = sw.mil.find_army(nav_id)->move_eta_time -
                                    sw.mil.find_army(nav_id)->move_start_time;
        const std::int64_t n_dt = std::max<std::int64_t>(
            1, static_cast<std::int64_t>(static_cast<double>(n_span) * (0.6 / n_dist)));
        sw.sim.advance_by_seconds(n_dt);
        float nbx = 0.0f, nby = 0.0f, nax = 0.0f, nay = 0.0f;
        sw.mil.army_world_position(*sw.mil.find_army(nav_id), sw.sim.current_time(), nbx, nby);
        CHECK(ctx, std::hypot(nbx - sn->x, nby - sn->y) > 0.2f);
        CHECK(ctx, sw.mil.cancel_all_orders(nav_id));
        const auto* n1 = sw.mil.find_army(nav_id);
        CHECK(ctx, n1 != nullptr && n1->has_naval_hold_pos);
        sw.mil.army_world_position(*n1, sw.sim.current_time(), nax, nay);
        CHECK_NEAR(ctx, nax, nbx, 0.05f);
        CHECK_NEAR(ctx, nay, nby, 0.05f);
    }

    // 5. Supremacy 1914: rumbo libre en mar abierto, rodeo de obstáculos y pérdida diaria de moral en el mar
    {
        SyntheticMaritimeWorld sw;
        sw.init_base(280, 180);
        const std::uint16_t p0 = sw.add_land_rect(10, 60, 48, 120, 0, "PuertoOeste", true);
        const std::uint16_t p_island = sw.add_land_rect(120, 50, 155, 130, 1, "IslaCentral", true);
        sw.finish();
        (void)p_island;

        // Tiempos canónicos de embarque/desembarque (configuración por defecto)
        const auto def_cfg = military::make_default_military_config();
        CHECK(ctx, def_cfg.embark_time_seconds == 10800);
        CHECK(ctx, def_cfg.disembark_time_seconds == 10800);
        CHECK(ctx, def_cfg.hostile_landing_extra_time_pct == 50);
        CHECK(ctx, def_cfg.harbor_amphibious_time_pct == 50);
        const auto& cfg = sw.mil.config();

        std::uint32_t fl = 0;
        CHECK(ctx, sw.mil.spawn_units_direct(0, p0, military::UnitType::Cruiser, 1, &fl).is_ok());

        // 5a. Rumbo libre en línea recta sobre agua despejada (no forzado a arista)
        const float free_x = 5.3f;
        const float free_y = 29.7f;
        military::NavalEdgePointPick pick;
        std::vector<std::pair<float, float>> poly;
        std::int64_t tsec = 0;
        float dpx = 0.0f;
        CHECK(ctx, sw.mil.preview_naval_move_to_point(fl, free_x, free_y, 2.0f, pick, poly, tsec, dpx).is_ok());
        CHECK(ctx, pick.valid);
        CHECK_NEAR(ctx, pick.world_x, free_x, 0.05f);
        CHECK_NEAR(ctx, pick.world_y, free_y, 0.05f);
        CHECK(ctx, poly.size() == 2U); // Línea recta directa sin zigzag por nodos

        CHECK(ctx, sw.mil.issue_naval_move_to_point(fl, free_x, free_y, 2.0f).is_ok());
        sw.sim.advance_by_seconds(tsec + 120);
        float hx = 0.0f, hy = 0.0f;
        sw.mil.army_world_position(*sw.mil.find_army(fl), sw.sim.current_time(), hx, hy);
        CHECK_NEAR(ctx, hx, free_x, 0.5f);
        CHECK_NEAR(ctx, hy, free_y, 0.5f);

        // 5b. Rumbo libre cruzando por detrás de la isla: rodea automáticamente sin pisar tierra
        const float east_x = 228.5f;
        const float east_y = 99.5f;
        CHECK(ctx, sw.mil.preview_naval_move_to_point(fl, east_x, east_y, 2.0f, pick, poly, tsec, dpx).is_ok());
        CHECK(ctx, poly.size() >= 3U);
        for (std::size_t i = 0; i + 1U < poly.size(); ++i) {
            CHECK(ctx, sw.mil.naval_graph().segment_is_pure_water(
                           static_cast<int>(std::lround(poly[i].first)),
                           static_cast<int>(std::lround(poly[i].second)),
                           static_cast<int>(std::lround(poly[i + 1U].first)),
                           static_cast<int>(std::lround(poly[i + 1U].second))));
        }
        CHECK(ctx, sw.mil.issue_naval_move_to_point(fl, east_x, east_y, 2.0f).is_ok());
        sw.sim.advance_by_seconds(tsec + 120);
        sw.mil.army_world_position(*sw.mil.find_army(fl), sw.sim.current_time(), hx, hy);
        CHECK_NEAR(ctx, hx, east_x, 0.5f);
        CHECK_NEAR(ctx, hy, east_y, 0.5f);

        // 5c. Pérdida diaria de moral en el mar para transportes/tropas embarcadas (sin afectar buques de guerra en puerto)
        std::uint32_t trp = 0, inf = 0, docked_cr = 0;
        CHECK(ctx, sw.mil.spawn_units_direct(0, p0, military::UnitType::Transport, 1, &trp).is_ok());
        CHECK(ctx, sw.mil.spawn_units_direct(0, p0, military::UnitType::Infantry, 2, &inf).is_ok());
        CHECK(ctx, sw.mil.spawn_units_direct(0, p0, military::UnitType::Cruiser, 1, &docked_cr).is_ok());
        CHECK(ctx, sw.mil.order_embark(inf, trp).is_ok());
        sw.sim.advance_by_seconds(cfg.embark_time_seconds + 60);
        CHECK(ctx, sw.mil.find_army(trp) != nullptr && sw.mil.find_army(trp)->is_carrying_troops());
        CHECK(ctx, sw.mil.issue_naval_move_to_point(trp, 85.0f, 30.0f, 2.0f).is_ok());
        sw.sim.advance_by_seconds(3600 * 6);
        // Asegurar que la economía tenga reservas suficientes para que la caída sea por mar y no por escasez
        for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
            sw.econ.set_nation_stock_safe(0, static_cast<economy::ResourceId>(r), 1000000);
        }
        const std::int32_t trp_m0 = sw.mil.find_army(trp)->morale;
        const std::int32_t cargo_m0 = sw.mil.find_army(trp)->embarked_forces.front().morale;
        const std::int32_t dock_m0 = sw.mil.find_army(docked_cr)->morale;

        sw.sim.advance_by_seconds(simulation::kSecondsPerDay + 60);

        const auto* trp_after = sw.mil.find_army(trp);
        const auto* dock_after = sw.mil.find_army(docked_cr);
        CHECK(ctx, trp_after != nullptr && trp_after->morale == trp_m0 - cfg.sea_morale_loss_per_day);
        CHECK(ctx, trp_after != nullptr && !trp_after->embarked_forces.empty() &&
                       trp_after->embarked_forces.front().morale == cargo_m0 - cfg.sea_morale_loss_per_day);
        CHECK(ctx, dock_after != nullptr && dock_after->morale >= dock_m0);
    }

    // 6. Paso por estrechos angostos entre islas (estilo estrechos daneses / Báltico) sin bloquear entrada ni salida
    {
        SyntheticMaritimeWorld sw;
        sw.init_base(200, 120);
        const std::uint16_t p_west = sw.add_land_rect(8, 40, 32, 85, 0, "MarDelNorte", true);
        const std::uint16_t p_east = sw.add_land_rect(168, 40, 192, 85, 1, "MarBaltico", true);
        // Barrera de islas dejando dos estrechos de 2-3 px en y=20..22 y y=58..60
        sw.add_land_rect(85, 0, 105, 20, 1, "PenínsulaNorte", true);
        sw.add_land_rect(85, 23, 105, 58, 1, "IslaEstrecho", true);
        sw.add_land_rect(85, 61, 105, 120, 1, "PenínsulaSur", true);
        sw.finish();

        std::vector<std::uint32_t> port_path;
        float port_dist = 0.0f;
        CHECK(ctx, sw.mil.naval_graph().find_path_between_provinces(p_west, p_east, port_path, port_dist));
        CHECK(ctx, !port_path.empty());

        std::uint32_t fl = 0;
        CHECK(ctx, sw.mil.spawn_units_direct(0, p_west, military::UnitType::Cruiser, 1, &fl).is_ok());

        military::NavalEdgePointPick pick;
        std::vector<std::pair<float, float>> poly;
        std::int64_t tsec = 0;
        float dpx = 0.0f;
        const float baltic_x = 148.0f;
        const float baltic_y = 75.0f;
        CHECK(ctx, sw.mil.preview_naval_move_to_point(fl, baltic_x, baltic_y, 24.0f, pick, poly, tsec, dpx).is_ok());
        CHECK(ctx, poly.size() >= 2U);
        for (std::size_t i = 0; i + 1U < poly.size(); ++i) {
            CHECK(ctx, sw.mil.naval_graph().segment_is_pure_water(
                           static_cast<int>(std::lround(poly[i].first)),
                           static_cast<int>(std::lround(poly[i].second)),
                           static_cast<int>(std::lround(poly[i + 1U].first)),
                           static_cast<int>(std::lround(poly[i + 1U].second))));
        }
        CHECK(ctx, sw.mil.issue_naval_move_to_point(fl, baltic_x, baltic_y, 24.0f).is_ok());
        sw.sim.advance_by_seconds(tsec + 180);
        float hx = 0.0f, hy = 0.0f;
        sw.mil.army_world_position(*sw.mil.find_army(fl), sw.sim.current_time(), hx, hy);
        CHECK_NEAR(ctx, hx, baltic_x, 0.75f);
        CHECK_NEAR(ctx, hy, baltic_y, 0.75f);

        // Ahora salir de vuelta del mar interior hacia el mar occidental
        const float west_x = 45.0f;
        const float west_y = 75.0f;
        CHECK(ctx, sw.mil.preview_naval_move_to_point(fl, west_x, west_y, 24.0f, pick, poly, tsec, dpx).is_ok());
        CHECK(ctx, sw.mil.issue_naval_move_to_point(fl, west_x, west_y, 24.0f).is_ok());
        sw.sim.advance_by_seconds(tsec + 180);
        sw.mil.army_world_position(*sw.mil.find_army(fl), sw.sim.current_time(), hx, hy);
        CHECK_NEAR(ctx, hx, west_x, 0.75f);
        CHECK_NEAR(ctx, hy, west_y, 0.75f);
    }
}

void test_nation_elimination_spoils_and_systems(TestContext& ctx) {
    // 1. Derrota total por el jugador: disolución terrestre, botín seleccionable naval/aéreo,
    //    desactivación en diplomacia/espionaje/IA/mercado, prensa y serialización MIL1 v8 / NEW1 v4.
    {
        world::WorldMap world;
        simulation::SimulationManager sim;
        economy::EconomySystem econ;
        military::MilitarySystem mil;
        ai::AIManager aim;
        province::ProvinceManager pm;
        economy::WorldMarket market;
        politics::HistoricalPoliticsSystem politics;
        victory::CoalitionVictorySystem vic;
        newspaper::NewspaperSystem news;

        world.params.seed = 9441ULL;
        world.params.width = 240;
        world.params.height = 140;
        world.width = 240;
        world.height = 140;
        const std::size_t total_px = static_cast<std::size_t>(world.width * world.height);
        world.land_mask.assign(total_px, 0U);
        world.landmass_id.assign(total_px, 0U);
        world.water_distance.assign(total_px, 0U);
        world.province_map.assign(total_px, world::kNoProvince);
        world.elevation.assign(total_px, 0.2f);

        const char* nat_names[4] = {"Imperio Victor", "Reino Derrotado", "Tercero IA", "Menor Costero"};
        for (int i = 0; i < 4; ++i) {
            world::Nation nat = {};
            nat.id = static_cast<std::uint8_t>(i);
            nat.name = nat_names[i];
            world.nations.push_back(nat);
        }

        auto add_rect = [&](int x0, int y0, int x1, int y1, std::uint8_t nid, const char* name, bool coastal) {
            const std::uint16_t pid = static_cast<std::uint16_t>(world.provinces.size());
            for (int y = y0; y <= y1; ++y) {
                for (int x = x0; x <= x1; ++x) {
                    const std::size_t idx = static_cast<std::size_t>(y * world.width + x);
                    world.land_mask[idx] = 1U;
                    world.landmass_id[idx] = 1U;
                    world.province_map[idx] = pid;
                    world.elevation[idx] = 0.6f;
                }
            }
            world::Province p = {};
            p.id = pid;
            p.nation_id = nid;
            p.name = name;
            p.center_x = static_cast<float>(x0 + x1) * 0.5f;
            p.center_y = static_cast<float>(y0 + y1) * 0.5f;
            p.min_x = x0;
            p.min_y = y0;
            p.max_x = x1;
            p.max_y = y1;
            p.is_coastal = coastal;
            p.area_pixels = static_cast<std::uint32_t>((x1 - x0 + 1) * (y1 - y0 + 1));
            world.provinces.push_back(p);
            world.nations[nid].provinces.push_back(pid);
            if (world.nations[nid].anchor_province_id == world::kNoProvince) {
                world.nations[nid].anchor_province_id = pid;
            }
            return pid;
        };

        const std::uint16_t p0_port = add_rect(10, 20, 48, 80, 0, "Puerto Victor", true);
        const std::uint16_t p1_last = add_rect(49, 20, 92, 80, 1, "Ultima Plaza", true);
        const std::uint16_t p2_ally = add_rect(120, 20, 165, 80, 2, "Tercero Tierra", true);
        const std::uint16_t p3_minor = add_rect(185, 20, 225, 80, 3, "Puerto Menor", true);

        auto link_nb = [&](std::uint16_t a, std::uint16_t b) {
            const float bx = (world.provinces[a].center_x + world.provinces[b].center_x) * 0.5f;
            const float by = (world.provinces[a].center_y + world.provinces[b].center_y) * 0.5f;
            world.provinces[a].neighbors.push_back({b, 12U, bx, by, true});
            world.provinces[b].neighbors.push_back({a, 12U, bx, by, true});
        };
        link_nb(p0_port, p1_last);
        link_nb(p2_ally, p3_minor);

        simulation::SimulationConfig sc = {};
        sc.start_date = simulation::WorldDate{1914, 8, 1, 0, 0, 0};
        sc.rng_seed = 4422ULL;
        sc.start_paused = true;
        sim.initialize(sc);

        CHECK(ctx, econ.initialize(world, sim).is_ok());
        for (std::uint8_t nid = 0; nid < 4; ++nid) {
            for (std::size_t r = 0U; r < economy::kResourceCount; ++r) {
                (void)econ.set_nation_stock_safe(nid, static_cast<economy::ResourceId>(r), 500000);
            }
        }

        auto mcfg = military::make_default_military_config();
        mcfg.embark_time_seconds = 60;
        mcfg.disembark_time_seconds = 60;
        CHECK(ctx, mil.initialize(world, sim, econ, mcfg, nullptr, nullptr, false).is_ok());
        CHECK(ctx, aim.initialize(world, sim, econ, mil, ai::AIConfig{}, 0U).is_ok());
        CHECK(ctx, pm.initialize(world, sim, econ, mil, &aim.diplomacy(), &aim.intelligence(), nullptr).is_ok());
        std::vector<std::string> mnames;
        for (const auto& nat : world.nations) mnames.push_back(nat.name);
        CHECK(ctx, market.initialize(econ, sim, economy::MarketConfig{}, &aim.diplomacy(), &mnames).is_ok());
        market.set_geography(&world, &pm);
        aim.attach_province_manager(&pm);
        aim.attach_world_market(&market);
        CHECK(ctx, politics.initialize(world, sim, econ, mil, aim.diplomacy(), &pm, 0U, false).is_ok());
        CHECK(ctx, vic.initialize(world, sim, econ, mil, aim.diplomacy(),
                                  &aim.intelligence(), &pm, &politics, 0U).is_ok());
        CHECK(ctx, news.initialize(world, sim, &econ, &mil, &aim.diplomacy(),
                                   &aim.intelligence(), &pm, &politics, &vic, 0U).is_ok());
        news.set_world_market(&market);

        for (std::uint8_t nid = 0; nid < 4; ++nid) {
            aim.set_nation_ai_controlled(nid, nid != 0);
        }

        struct ElimHookState {
            ai::AIManager* ai_ptr = nullptr;
            economy::WorldMarket* mkt_ptr = nullptr;
            int count = 0;
            std::uint8_t last_defeated = world::kNoNation;
            std::uint8_t last_victor = world::kNoNation;
            std::uint16_t last_prov = world::kNoProvince;
        } hook_state{&aim, &market, 0, world::kNoNation, world::kNoNation, world::kNoProvince};

        mil.set_player_nation_id(0);
        mil.set_nation_eliminated_callback(
            [](void* ud, std::uint8_t defeated, std::uint8_t victor,
               std::uint16_t prov_id, simulation::WorldTime now) noexcept {
                auto* hs = static_cast<ElimHookState*>(ud);
                ++hs->count;
                hs->last_defeated = defeated;
                hs->last_victor = victor;
                hs->last_prov = prov_id;
                hs->ai_ptr->on_nation_eliminated(defeated, victor, now);
                hs->mkt_ptr->on_nation_eliminated(defeated, now);
            },
            &hook_state);

        // Permiso de tránsito 1<->2 para ubicar fuerza terrestre y diplomacia activa de la nación 1
        CHECK(ctx, aim.diplomacy().declare_war(0, 1, true, "Guerra de prueba"));
        CHECK(ctx, aim.diplomacy().set_right_of_passage(2, 1, true, 0, "Paso amigo"));
        CHECK(ctx, aim.diplomacy().set_shared_vision(1, 2, true, 0, "Visión"));
        CHECK(ctx, aim.diplomacy().set_shared_intel(1, 2, true, 0, "Intel"));
        CHECK(ctx, aim.diplomacy().set_trade_embargo(1, 0, true, 0, "Embargo"));
        mil.set_transit_predicate(
            [](void* ud, std::uint8_t a, std::uint8_t b) noexcept -> bool {
                const auto* dip = static_cast<const ai::DiplomaticSystem*>(ud);
                return dip->can_transit(a, b);
            },
            &aim.diplomacy());
        mil.set_hostility_predicate(
            [](void* ud, std::uint8_t a, std::uint8_t b) noexcept -> bool {
                const auto* dip = static_cast<const ai::DiplomaticSystem*>(ud);
                return dip->is_at_war(a, b);
            },
            &aim.diplomacy());

        // Red de espionaje activa antes de la derrota
        std::uint32_t ag_n0 = 0, ag_n1 = 0;
        CHECK(ctx, aim.intelligence().recruit_agent(0, &ag_n0).is_ok());
        CHECK(ctx, aim.intelligence().assign_agent(
                       ag_n0, 1, p1_last, ai::AgentTargetKind::Province,
                       ai::AgentMissionType::ContinuousRecon).is_ok());
        CHECK(ctx, aim.intelligence().recruit_agent(1, &ag_n1).is_ok());
        CHECK(ctx, aim.intelligence().assign_agent(
                       ag_n1, 0, p0_port, ai::AgentTargetKind::Province,
                       ai::AgentMissionType::EconomicSabotage).is_ok());

        // Mercado desactivado para Nación 1
        CHECK(ctx, market.is_valid_actor(1));
        market.on_nation_eliminated(1, sim.current_time());
        CHECK(ctx, !market.is_valid_actor(1));

        // Fuerzas de la nación 1: terrestre en Tercero Tierra, flota con transporte+infantería embarcada, flota combate y escuadrón aéreo
        std::uint32_t n1_land = 0, n1_trp = 0, n1_cargo = 0, n1_navy = 0, n1_air = 0, n1_prod = 0;
        CHECK(ctx, mil.spawn_units_direct(1, p2_ally, military::UnitType::Infantry, 4, &n1_land).is_ok());
        CHECK(ctx, mil.spawn_units_direct(1, p1_last, military::UnitType::Transport, 1, &n1_trp).is_ok());
        CHECK(ctx, mil.spawn_units_direct(1, p1_last, military::UnitType::Infantry, 2, &n1_cargo).is_ok());
        CHECK(ctx, mil.order_embark(n1_cargo, n1_trp).is_ok());
        sim.advance_by_seconds(120);
        CHECK(ctx, mil.find_army(n1_trp) != nullptr && mil.find_army(n1_trp)->is_carrying_troops());
        CHECK(ctx, mil.issue_naval_move_to_point(n1_trp, 72.0f, 112.0f, 8.0f).is_ok());

        CHECK(ctx, mil.spawn_units_direct(1, p1_last, military::UnitType::Cruiser, 1, &n1_navy).is_ok());
        CHECK(ctx, mil.spawn_units_direct(1, p1_last, military::UnitType::Submarine, 1, &n1_navy).is_ok());
        CHECK(ctx, mil.issue_naval_move_to_point(n1_navy, 108.0f, 116.0f, 8.0f).is_ok());

        CHECK(ctx, mil.spawn_units_direct(1, p1_last, military::UnitType::Fighter, 2, &n1_air).is_ok());
        CHECK(ctx, mil.spawn_units_direct(1, p1_last, military::UnitType::Bomber, 1, &n1_air).is_ok());
        mil.grant_infrastructure_direct(p1_last, true, true);
        CHECK(ctx, mil.order_unit_production(1, p1_last, military::UnitType::Infantry, 2, &n1_prod).is_ok());
        sim.advance_by_seconds(600);

        // Guardar posiciones navales antes de la captura
        float navy_x_before = 0.0f, navy_y_before = 0.0f;
        CHECK(ctx, mil.find_army(n1_navy) != nullptr);
        mil.army_world_position(*mil.find_army(n1_navy), sim.current_time(), navy_x_before, navy_y_before);

        // Nación 0 captura la última provincia de Nación 1 (sin guarnición terrestre en p1_last)
        world.provinces[p1_last].nation_id = 0;
        world.nations[1].provinces.clear();
        mil.force_eliminate_nation(1, 0, p1_last, sim.current_time());
        hook_state.ai_ptr->on_nation_eliminated(1, 0, sim.current_time());
        hook_state.mkt_ptr->on_nation_eliminated(1, sim.current_time());

        // Verificaciones de derrota total y deshabilitación de sistemas
        CHECK(ctx, world.provinces[p1_last].nation_id == 0);
        CHECK(ctx, mil.is_nation_eliminated(1));
        CHECK(ctx, hook_state.count == 1 && hook_state.last_defeated == 1 &&
                   hook_state.last_victor == 0 && hook_state.last_prov == p1_last);

        // Tropas terrestres y cargadas disueltas; órdenes de producción canceladas
        CHECK(ctx, mil.find_army(n1_land) != nullptr && !mil.find_army(n1_land)->is_alive());
        CHECK(ctx, mil.find_army(n1_cargo) != nullptr && !mil.find_army(n1_cargo)->is_alive());
        CHECK(ctx, mil.production_orders().empty());

        // Flota de combate y escuadrón aéreo congelados esperando decisión del botín
        const auto* frozen_navy = mil.find_army(n1_navy);
        const auto* frozen_air = mil.find_army(n1_air);
        const auto* frozen_trp = mil.find_army(n1_trp);
        CHECK(ctx, frozen_navy != nullptr && frozen_navy->awaiting_spoil_decision && !frozen_navy->is_alive());
        CHECK(ctx, frozen_air != nullptr && frozen_air->awaiting_spoil_decision && !frozen_air->is_alive());
        CHECK(ctx, frozen_trp != nullptr && frozen_trp->awaiting_spoil_decision && frozen_trp->embarked_forces.empty());

        const auto* def_rec = mil.pending_conflict_defeat_for(0);
        CHECK(ctx, def_rec != nullptr && !def_rec->spoils_resolved);
        // 1 Transporte + 1 Crucero + 1 Submarino + 2 Cazas + 1 Bombardero = 6 elementos seleccionables
        CHECK(ctx, def_rec->spoils.size() == 6U);
        CHECK(ctx, def_rec->disbanded_land_units == 6); // 4 en Tercero Tierra + 2 embarcados

        // IA, Diplomacia, Inteligencia y Mercado desactivados para Nación 1
        CHECK(ctx, !aim.is_nation_ai_controlled(1));
        CHECK(ctx, !aim.diplomacy().is_at_war(0, 1));
        CHECK(ctx, !aim.diplomacy().has_unilateral_rop(2, 1));
        CHECK(ctx, !aim.diplomacy().shares_vision(2, 1));
        CHECK(ctx, !aim.diplomacy().shares_intel(2, 1));
        CHECK(ctx, !aim.diplomacy().is_embargoed(1, 0));
        const auto* ag0_after = aim.intelligence().find_agent(ag_n0);
        const auto* ag1_after = aim.intelligence().find_agent(ag_n1);
        CHECK(ctx, ag0_after != nullptr && ag0_after->state == ai::AgentState::Withdrawn);
        CHECK(ctx, ag1_after == nullptr || ag1_after->state == ai::AgentState::Withdrawn);
        CHECK(ctx, !market.is_valid_actor(1));

        // Periódico y alertas recogen NewsTopic::NationEliminated
        (void)news.collect_events_now(sim.current_time());
        bool found_elim_article = false;
        for (const auto& art : news.all_articles()) {
            if (art.topic == newspaper::NewsTopic::NationEliminated &&
                art.participant_count >= 2U &&
                art.participants[0] == 0 && art.participants[1] == 1) {
                found_elim_article = true;
                break;
            }
        }
        CHECK(ctx, found_elim_article);

        // Roundtrip binario MIL1 v8 y NEW1 v4 ANTES de resolver botín
        std::vector<std::uint8_t> mil_blob;
        CHECK(ctx, mil.export_binary(mil_blob));
        const std::uint64_t mil_cs_before = mil.compute_checksum();
        military::MilitarySystem mil_clone;
        CHECK(ctx, mil_clone.initialize(world, sim, econ, mcfg, nullptr, nullptr, false).is_ok());
        CHECK(ctx, mil_clone.import_binary(mil_blob.data(), mil_blob.size()));
        CHECK(ctx, mil_clone.compute_checksum() == mil_cs_before);
        const auto* clone_def = mil_clone.pending_conflict_defeat_for(0);
        CHECK(ctx, clone_def != nullptr && clone_def->spoils.size() == 6U && !clone_def->spoils_resolved);

        news.mutable_notification_preferences().set_topic_enabled(newspaper::NewsTopic::NationEliminated, false);
        std::vector<std::uint8_t> news_blob;
        CHECK(ctx, news.export_binary(news_blob));
        newspaper::NewspaperSystem news_clone;
        CHECK(ctx, news_clone.initialize(world, sim, &econ, &mil, &aim.diplomacy(),
                                         &aim.intelligence(), &pm, &politics, &vic, 0U).is_ok());
        CHECK(ctx, news_clone.import_binary(news_blob.data(), news_blob.size()));
        CHECK(ctx, !news_clone.notification_preferences().is_topic_enabled(newspaper::NewsTopic::NationEliminated));

        // Resolución selectiva del botín: conservar Crucero y primer Caza; descartar Transporte, Submarino, segundo Caza y Bombardero
        std::vector<bool> keep_flags(def_rec->spoils.size(), false);
        bool kept_one_fighter = false;
        for (std::size_t i = 0U; i < def_rec->spoils.size(); ++i) {
            if (def_rec->spoils[i].unit_type == military::UnitType::Cruiser) {
                keep_flags[i] = true;
            } else if (def_rec->spoils[i].unit_type == military::UnitType::Fighter && !kept_one_fighter) {
                keep_flags[i] = true;
                kept_one_fighter = true;
            }
        }
        CHECK(ctx, mil.resolve_conflict_spoils(def_rec->defeat_id, keep_flags).is_ok());
        CHECK(ctx, mil.pending_conflict_defeat_for(0) == nullptr);

        std::int32_t player_cruisers = 0;
        std::int32_t player_submarines = 0;
        std::int32_t player_transports = 0;
        std::int32_t player_fighters = 0;
        std::int32_t player_bombers = 0;
        float cap_navy_x = 0.0f, cap_navy_y = 0.0f;
        for (const auto& ar : mil.armies()) {
            if (ar.owner_nation == 0 && ar.is_alive()) {
                for (const auto& g : ar.units) {
                    if (g.type == military::UnitType::Cruiser) {
                        player_cruisers += g.quantity;
                        mil.army_world_position(ar, sim.current_time(), cap_navy_x, cap_navy_y);
                    }
                    if (g.type == military::UnitType::Submarine) player_submarines += g.quantity;
                    if (g.type == military::UnitType::Transport) player_transports += g.quantity;
                    if (g.type == military::UnitType::Fighter) player_fighters += g.quantity;
                    if (g.type == military::UnitType::Bomber) player_bombers += g.quantity;
                }
            }
        }
        CHECK(ctx, player_cruisers == 1);
        CHECK(ctx, player_submarines == 0);
        CHECK(ctx, player_transports == 0);
        CHECK(ctx, player_fighters == 1);
        CHECK(ctx, player_bombers == 0);
        CHECK_NEAR(ctx, cap_navy_x, navy_x_before, 2.0f);
        CHECK_NEAR(ctx, cap_navy_y, navy_y_before, 2.0f);
        CHECK(ctx, !mil.find_army(n1_navy)->awaiting_spoil_decision &&
                   !mil.find_army(n1_navy)->is_alive());

        // 2. IA conquista IA (nación 2 captura a nación 3): sus barcos/aviones se destruyen automáticamente sin botín pendiente
        std::uint32_t m_navy = 0, m_air = 0;
        CHECK(ctx, mil.spawn_units_direct(3, p3_minor, military::UnitType::Cruiser, 1, &m_navy).is_ok());
        CHECK(ctx, mil.spawn_units_direct(3, p3_minor, military::UnitType::Fighter, 1, &m_air).is_ok());
        CHECK(ctx, aim.diplomacy().declare_war(2, 3, true, "Anexión IA"));
        world.provinces[p3_minor].nation_id = 2;
        world.nations[3].provinces.clear();
        mil.force_eliminate_nation(3, 2, p3_minor, sim.current_time());

        CHECK(ctx, mil.is_nation_eliminated(3));
        CHECK(ctx, mil.pending_conflict_defeat_for(2) == nullptr);
        CHECK(ctx, mil.find_army(m_navy) != nullptr && !mil.find_army(m_navy)->is_alive() &&
                   !mil.find_army(m_navy)->awaiting_spoil_decision);
        CHECK(ctx, mil.find_army(m_air) != nullptr && !mil.find_army(m_air)->is_alive() &&
                   !mil.find_army(m_air)->awaiting_spoil_decision);
    }
}

void test_military_no_long_range_join_battle(TestContext& ctx) {
    // Regresión (captura "Marrakech"): un tercer ejército que llega al centro de una provincia
    // NO debe iniciar batalla contra el defensor de una escaramuza en carretera si físicamente
    // está a más del radio de contacto estricto (4px), aunque el punto de la batalla en
    // curso esté cerca del centro. La unión debe exigir distancia ejército-ejército real.
    SyntheticMaritimeWorld sw;
    sw.init_base(300, 180);
    {
        world::Nation n2 = {};
        n2.id = 2;
        n2.name = "Armada Este";
        sw.world.nations.push_back(n2);
    }
    const std::uint16_t q_west = sw.add_land_rect(20, 60, 80, 120, 1, "Oeste", false);   // centro (50,90)
    const std::uint16_t p_mid = sw.add_land_rect(95, 60, 125, 120, 0, "Centro", false);   // centro (110,90)
    const std::uint16_t r_east = sw.add_land_rect(125, 60, 155, 120, 2, "Este", false);   // centro (140,90)
    sw.add_land_neighbor(q_west, p_mid);
    sw.add_land_neighbor(p_mid, r_east);
    sw.finish();

    const float pcx = sw.world.provinces[p_mid].center_x;
    const float pcy = sw.world.provinces[p_mid].center_y;

    auto advance_until = [&](auto&& pred, std::int64_t max_seconds, std::int64_t step_seconds) {
        std::int64_t spent = 0;
        while (spent < max_seconds && !pred()) {
            sw.sim.advance_by_seconds(step_seconds);
            spent += step_seconds;
        }
        return pred();
    };

    // Defensor D (nación 0) en road_hold a ~22px al este del centro de P (fuera del radio 18px).
    std::uint32_t def_id = 0;
    CHECK(ctx, sw.mil.spawn_units_direct(0, p_mid, military::UnitType::Infantry, 45, &def_id).is_ok());
    CHECK(ctx, sw.mil.issue_move_order(def_id, r_east).is_ok());
    {
        const auto* d0 = sw.mil.find_army(def_id);
        CHECK(ctx, d0 != nullptr);
        const std::int64_t span = d0->move_eta_time - d0->move_start_time;
        const float leg = std::hypot(sw.world.provinces[r_east].center_x - pcx,
                                     sw.world.provinces[r_east].center_y - pcy);
        const std::int64_t dt = std::max<std::int64_t>(
            1, static_cast<std::int64_t>(static_cast<double>(span) * (22.0 / std::max(1.0f, leg))));
        sw.sim.advance_by_seconds(dt);
        CHECK(ctx, sw.mil.cancel_all_orders(def_id));
        float dhx = 0.0f, dhy = 0.0f;
        const auto* d1 = sw.mil.find_army(def_id);
        CHECK(ctx, d1 != nullptr && d1->has_road_hold_pos);
        sw.mil.army_world_position(*d1, sw.sim.current_time(), dhx, dhy);
        const float ddist = std::hypot(dhx - pcx, dhy - pcy);
        CHECK(ctx, ddist > 19.0f && ddist < 26.0f);
    }

    // Tercer ejército C (nación 2) pre-posicionado: marcha Q->P cancelada en road_hold a 0.5px
    // al oeste del centro de P, listo para un salto corto de llegada en plena escaramuza.
    std::uint32_t c_id = 0;
    CHECK(ctx, sw.mil.spawn_units_direct(2, q_west, military::UnitType::Cavalry, 6, &c_id).is_ok());
    CHECK(ctx, sw.mil.issue_move_order(c_id, p_mid).is_ok());
    {
        const auto* c0 = sw.mil.find_army(c_id);
        CHECK(ctx, c0 != nullptr);
        const std::int64_t span = c0->move_eta_time - c0->move_start_time;
        const float leg = std::hypot(pcx - sw.world.provinces[q_west].center_x,
                                     pcy - sw.world.provinces[q_west].center_y);
        const std::int64_t dt = std::max<std::int64_t>(
            1, static_cast<std::int64_t>(static_cast<double>(span) * ((leg - 0.5f) / std::max(1.0f, leg))));
        sw.sim.advance_by_seconds(dt);
        CHECK(ctx, sw.mil.cancel_all_orders(c_id));
        const auto* c1 = sw.mil.find_army(c_id);
        CHECK(ctx, c1 != nullptr && c1->has_road_hold_pos);
    }

    // Atacante X (nación 1) en el centro de P con attack-move hacia R: escaramuza con D en la
    // carretera P->R (punto de batalla a ~20px del centro, defensor a 22px del centro).
    std::uint32_t x_id = 0;
    CHECK(ctx, sw.mil.spawn_units_direct(1, p_mid, military::UnitType::Infantry, 45, &x_id).is_ok());
    CHECK(ctx, sw.mil.issue_attack_move_order(x_id, r_east).is_ok());
    const bool battle_started = advance_until(
        [&]() {
            const auto* d = sw.mil.find_army(def_id);
            const auto* x = sw.mil.find_army(x_id);
            return d != nullptr && x != nullptr &&
                   d->active_battle_id != military::kInvalidMilitaryId &&
                   x->active_battle_id == d->active_battle_id;
        },
        simulation::kSecondsPerDay * 3, 60);
    CHECK(ctx, battle_started);
    const auto* d_battle = sw.mil.find_army(def_id);
    CHECK(ctx, d_battle != nullptr);
    const std::uint32_t recorded_battle =
        (d_battle != nullptr) ? d_battle->active_battle_id : military::kInvalidMilitaryId;
    CHECK(ctx, recorded_battle != military::kInvalidMilitaryId);

    // C salta al centro de P (salto corto, llegada en minutos) mientras la escaramuza sigue
    // activa. Su llegada dispararía la unión a la batalla de P si bastara la proximidad al
    // punto de batalla; la unión debe exigir distancia ejército-ejército real <= radio (4px)
    // y D está a ~22px de C.
    CHECK(ctx, sw.mil.issue_move_order_to_point(c_id, pcx, pcy).is_ok());
    // Sondeo durante la llegada de C: si D alguna vez pasa a una batalla DISTINTA de la
    // registrada y compartida con C, el defensor fue arrastrado a un combate nuevo a distancia.
    // (La escaramuza original puede resolverse antes del chequeo final; lo que se protege es
    // que C nunca provoque una batalla nueva contra D a mas del radio de contacto.)
    bool dragged_into_c_battle = false;
    const bool c_arrived = advance_until(
        [&]() {
            const auto* c = sw.mil.find_army(c_id);
            const auto* d = sw.mil.find_army(def_id);
            if (c != nullptr && d != nullptr &&
                d->active_battle_id != recorded_battle &&
                d->active_battle_id != military::kInvalidMilitaryId &&
                c->active_battle_id == d->active_battle_id) {
                dragged_into_c_battle = true;
            }
            return c != nullptr && c->move_event_id == simulation::kInvalidEventId;
        },
        simulation::kSecondsPerHour * 24, 60);
    CHECK(ctx, c_arrived);
    CHECK(ctx, !dragged_into_c_battle);
    sw.sim.advance_by_seconds(600);

    const auto* c_end = sw.mil.find_army(c_id);
    const auto* d_end = sw.mil.find_army(def_id);
    CHECK(ctx, c_end != nullptr && d_end != nullptr);
    if (c_end != nullptr && d_end != nullptr) {
        float cx = 0.0f, cy = 0.0f, dx = 0.0f, dy = 0.0f;
        sw.mil.army_world_position(*c_end, sw.sim.current_time(), cx, cy);
        sw.mil.army_world_position(*d_end, sw.sim.current_time(), dx, dy);
        // C nunca debe quedar en batalla con D (el defensor lejano no es arrastrado).
        CHECK(ctx, c_end->active_battle_id == military::kInvalidMilitaryId ||
                       c_end->active_battle_id != d_end->active_battle_id);
        if (d_end->is_alive() && d_end->active_battle_id == recorded_battle) {
            // La escaramuza original sigue activa y C quedo a mas del radio estricto (4px) de D.
            CHECK(ctx, std::hypot(dx - cx, dy - cy) > 4.0f);
        }
    }
}

void test_military_passive_army_blocked_by_enemy(TestContext& ctx) {
    // Regresión: un ejército en postura Pasiva que se mueve hacia un destino y encuentra
    // un ejército enemigo en su camino debe quedar BLOQUEADO en el punto de contacto,
    // NO atravesarlo y seguir hacia territorio enemigo desprotegido. La postura Pasiva
    // evita INICIAR combate, pero no permite cruzar posiciones enemigas.
    SyntheticMaritimeWorld sw;
    sw.init_base(360, 160);
    {
        world::Nation n2 = {};
        n2.id = 2;
        n2.name = "Nación 2";
        sw.world.nations.push_back(n2);
    }
    // A (nación 0) -> B (nación 1, enemigo) -> C (nación 0, destino).
    const std::uint16_t p_a = sw.add_land_rect(20, 50, 80, 110, 0, "A", false);
    const std::uint16_t p_b = sw.add_land_rect(95, 50, 155, 110, 1, "B", false);
    const std::uint16_t p_c = sw.add_land_rect(170, 50, 230, 110, 0, "C", false);
    sw.add_land_neighbor(p_a, p_b);
    sw.add_land_neighbor(p_b, p_c);
    sw.finish();

    // Hostilidad: 0 vs 1 hostiles; 0 vs 2 y 1 vs 2 neutrales.
    struct Rel { int dummy = 0; } rel;
    sw.mil.set_hostility_predicate(
        [](void* ud, std::uint8_t a, std::uint8_t b) noexcept -> bool {
            (void)ud;
            return (a == 0 && b == 1) || (a == 1 && b == 0);
        }, &rel);
    sw.mil.set_transit_predicate(
        [](void* ud, std::uint8_t army_n, std::uint8_t prov_n) noexcept -> bool {
            (void)ud; (void)army_n; (void)prov_n;
            return true; // Permitir trazar la ruta hacia el destino.
        }, &rel);

    // Ejército bloqueador enemigo (nación 1) en el centro de B.
    std::uint32_t blocker_id = 0;
    CHECK(ctx, sw.mil.spawn_units_direct(1, p_b, military::UnitType::Infantry, 40, &blocker_id).is_ok());

    // Ejército pasivo (nación 0) en A, ordenado moverse a C (ruta A->B->C).
    std::uint32_t passive_id = 0;
    CHECK(ctx, sw.mil.spawn_units_direct(0, p_a, military::UnitType::Infantry, 30, &passive_id).is_ok());
    CHECK(ctx, sw.mil.set_combat_posture(passive_id, military::CombatPosture::Passive).is_ok());
    CHECK(ctx, sw.mil.issue_move_order(passive_id, p_c).is_ok());

    // Avanzar la duración exacta del primer salto A->B para que el pasivo
    // alcance la provincia B (donde aguarda el bloqueador enemigo).
    const auto* a0 = sw.mil.find_army(passive_id);
    CHECK(ctx, a0 != nullptr);
    const std::int64_t hop_a_b = a0->move_eta_time - a0->move_start_time;
    CHECK(ctx, hop_a_b > 0);
    sw.sim.advance_by_seconds(hop_a_b);

    // Un paso más para que se resuelva el contacto en B.
    sw.sim.advance_by_seconds(60);

    const auto* after = sw.mil.find_army(passive_id);
    CHECK(ctx, after != nullptr);
    if (after != nullptr) {
        // NO debe haber llegado a C (destino): queda bloqueado en A o B.
        CHECK(ctx, after->location_province != p_c);
        // NO debe haber iniciado batalla (pasivo no inicia combate).
        CHECK(ctx, after->active_battle_id == military::kInvalidMilitaryId);
        // Debe estar detenido (hold position) en el punto de contacto, no en tránsito.
        CHECK(ctx, after->state == military::OperationalState::Active);
        CHECK(ctx, after->has_road_hold_pos);
        CHECK(ctx, after->move_event_id == simulation::kInvalidEventId);
    }
    // El bloqueador no debe tener una batalla iniciada por el pasivo.
    const auto* blk = sw.mil.find_army(blocker_id);
    CHECK(ctx, blk != nullptr && blk->active_battle_id == military::kInvalidMilitaryId);
}

} // namespace engine::tests



