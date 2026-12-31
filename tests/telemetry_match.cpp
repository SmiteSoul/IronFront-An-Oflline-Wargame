// Telemetría de partida simulada (A/B): se compila igual contra el baseline y contra
// la rama con el balance nuevo; comparar la salida de ambas para verificar:
//  - La IA cambia posturas de combate y ordena attack-moves (doctrina de veteranos S1914).
//  - Cobertura de Oficinas de Reclutamiento y concentración de Cuarteles/Talleres en dobles.
//  - Aislamiento/rodeo detectado en ejércitos.
//  - Bola de nieve: concentración provincial (Gini, cuota del líder, eliminaciones).
//  - Tiempos/costes: construcción, reclutamiento, reparación (25%), espionaje/agentes al 50%.
//  - Recuperación de moral de provincia ocupada (días hasta moral >=75).
// Uso: ejecutar desde la raíz del repo (lee data/europa_1908.ifgeo).

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <unordered_map>
#include <vector>

#include "engine/ai/ai_manager.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/economy/world_market.hpp"
#include "engine/geo/geo_binary.hpp"
#include "engine/geo/geo_economy_bridge.hpp"
#include "engine/geo/geo_projector.hpp"
#include "engine/military/military_system.hpp"
#include "engine/province/province_manager.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/world/world_generator.hpp"

namespace {

using namespace engine;

void print_config_snapshot() {
    const province::ProvinceConfig pc;
    std::printf("CFG occupied_morale=%d capital_shock=%d morale_step_day=%d repair_scale_pct=%d\n",
                pc.initial_occupied_morale, pc.capital_fall_morale_shock,
                pc.max_morale_step_per_day, pc.repair_cost_scale_pct);
    std::printf("CFG build_seconds office=%lld barracks=%lld factory=%lld fortress=%lld railroad=%lld harbor=%lld aerodrome=%lld\n",
                (long long)province::building_spec(province::BuildingType::RecruitingOffice).base_build_seconds,
                (long long)province::building_spec(province::BuildingType::Barracks).base_build_seconds,
                (long long)province::building_spec(province::BuildingType::Factory).base_build_seconds,
                (long long)province::building_spec(province::BuildingType::Fortress).base_build_seconds,
                (long long)province::building_spec(province::BuildingType::Railroad).base_build_seconds,
                (long long)province::building_spec(province::BuildingType::Harbor).base_build_seconds,
                (long long)province::building_spec(province::BuildingType::Aerodrome).base_build_seconds);
    const military::MilitaryConfig mc = military::make_default_military_config();
    auto ud = [&](military::UnitType t) { return military::unit_def(mc, t).production_time_seconds; };
    std::printf("CFG recruit_seconds infantry=%lld cavalry=%lld artillery=%lld armoredcar=%lld tank=%lld battleship=%lld fighter=%lld bomber=%lld\n",
                (long long)ud(military::UnitType::Infantry), (long long)ud(military::UnitType::Cavalry),
                (long long)ud(military::UnitType::Artillery), (long long)ud(military::UnitType::ArmoredCar),
                (long long)ud(military::UnitType::Tank), (long long)ud(military::UnitType::Battleship),
                (long long)ud(military::UnitType::Fighter), (long long)ud(military::UnitType::Bomber));
    std::printf("CFG military isolation_morale_penalty=%d railroad_build=%lld harbor_build=%lld\n",
                mc.isolation_morale_penalty,
                (long long)mc.railroad_build_time_seconds, (long long)mc.harbor_build_time_seconds);
    const ai::AIConfig ac;
    std::printf("CFG espionage money=[%lld,%lld,%lld,%lld] hours=[%lld,%lld,%lld,%lld]\n",
                (long long)ac.espionage[0].money_cost, (long long)ac.espionage[1].money_cost,
                (long long)ac.espionage[2].money_cost, (long long)ac.espionage[3].money_cost,
                (long long)(ac.espionage[0].duration_seconds / 3600), (long long)(ac.espionage[1].duration_seconds / 3600),
                (long long)(ac.espionage[2].duration_seconds / 3600), (long long)(ac.espionage[3].duration_seconds / 3600));
    std::printf("CFG agent recruit_money=%lld recovery_money=%lld recovery_hours=%lld transfer_hours=%lld sabotage_days=%lld mission_upkeep0=%lld mission_hours0=%lld\n",
                (long long)ac.agent_recruit_cost_money, (long long)ac.agent_recovery_cost_money,
                (long long)(ac.agent_recovery_seconds / 3600), (long long)(ac.agent_transfer_seconds / 3600),
                (long long)(ac.sabotage_duration_seconds / 86400),
                (long long)ac.agent_missions[3].daily_upkeep_money,
                (long long)(ac.agent_missions[3].operation_seconds / 3600));
}

double gini_of(std::vector<double> values) {
    if (values.empty()) return 0.0;
    std::sort(values.begin(), values.end());
    const double n = static_cast<double>(values.size());
    double cum = 0.0;
    double total = 0.0;
    for (std::size_t i = 0; i < values.size(); ++i) {
        cum += static_cast<double>(i + 1) * values[i];
        total += values[i];
    }
    if (total <= 0.0) return 0.0;
    return (2.0 * cum) / (n * total) - (n + 1.0) / n;
}

struct BenchWorld {
    geo::RealCountryPack pack;
    world::WorldMap world;
    geo::RealMapContext rctx;
    simulation::SimulationManager sim;
    economy::EconomySystem econ;
    military::MilitarySystem mil;
    ai::AIManager ai;
    province::ProvinceManager pm;
    economy::WorldMarket market;

    bool init(const std::vector<std::uint8_t>& bytes) {
        if (!geo::load_geopack_from_memory(bytes.data(), bytes.size(), pack).is_ok() || pack.periods.empty()) return false;
        const auto* p1908 = &pack.periods[0];
        if (!geo::build_real_world_map(*p1908, geo::AdminDetailLevel::Admin1, false, 960, 490, world, rctx).is_ok()) return false;
        simulation::SimulationConfig sc = {};
        sc.start_date = {p1908->effective_start_year(), p1908->start_month, p1908->start_day, 0, 0, 0};
        sc.rng_seed = 19081914ULL;
        sim.initialize(sc);
        geo::RealToGameEconomyScale esc = {};
        if (!geo::initialize_real_world_economy(*p1908, rctx, world, esc, sim, econ).is_ok()) return false;
        if (!mil.initialize(world, sim, econ, military::make_default_military_config(), p1908, &rctx, true).is_ok()) return false;
        ai::AIConfig ac = {};
        if (!ai.initialize(world, sim, econ, mil, ac, 0xFFU).is_ok()) return false;
        ai.doctrine().load_from_file("data/doctrina_iron_front.json");
        ai.diplomacy().apply_historical_1908_diplomacy();
        province::ProvinceConfig pc = {};
        if (!pm.initialize(world, sim, econ, mil, &ai.diplomacy(), &ai.intelligence(), &rctx, pc, p1908).is_ok()) return false;
        ai.attach_province_manager(&pm);
        std::vector<std::string> names;
        for (const auto& wn : world.nations) names.push_back(wn.name);
        economy::MarketConfig mc = {};
        if (!market.initialize(econ, sim, mc, &ai.diplomacy(), &names).is_ok()) return false;
        ai.attach_world_market(&market);
        return true;
    }
};

std::vector<std::uint8_t> read_file_bytes(const char* path) {
    std::vector<std::uint8_t> out;
    std::FILE* f = std::fopen(path, "rb");
    if (!f) return out;
    std::fseek(f, 0, SEEK_END);
    const long sz = std::ftell(f);
    if (sz <= 0) { std::fclose(f); return out; }
    std::rewind(f);
    out.resize(static_cast<std::size_t>(sz));
    const std::size_t rd = std::fread(out.data(), 1U, out.size(), f);
    std::fclose(f);
    if (rd != out.size()) out.clear();
    return out;
}

void run_match_telemetry() {
    const std::vector<std::uint8_t> raw = read_file_bytes("data/europa_1908.ifgeo");
    if (raw.empty()) { std::printf("MATCH_ERROR no_geopack\n"); return; }
    BenchWorld bw;
    if (!bw.init(raw)) { std::printf("MATCH_ERROR init_failed\n"); return; }

    const std::size_t nation_count = bw.world.nations.size();
    std::vector<double> prov_start;
    for (const auto& wn : bw.world.nations) prov_start.push_back(static_cast<double>(wn.provinces.size()));
    const double total_prov = static_cast<double>(bw.world.provinces.size());

    // Muestreo cada 6 h durante 30 días: transiciones de postura y attack-move.
    std::unordered_map<std::uint32_t, std::uint8_t> last_posture;
    std::unordered_map<std::uint32_t, bool> last_attack;
    std::uint64_t posture_transitions = 0;
    std::uint64_t attack_entries = 0;
    std::uint64_t samples_passive = 0, samples_defensive = 0, samples_offensive = 0;
    std::uint64_t samples_isolated = 0, samples_armies = 0, samples_attackmove = 0;
    const auto t0 = std::chrono::steady_clock::now();
    for (int step = 0; step < 120; ++step) {
        bw.sim.advance_by_seconds(simulation::kSecondsPerHour * 6);
        for (const auto& a : bw.mil.armies()) {
            if (!a.is_alive() || a.domain == military::UnitDomain::Air) continue;
            ++samples_armies;
            const std::uint8_t p = static_cast<std::uint8_t>(a.posture);
            if (p == 0) ++samples_passive; else if (p == 2) ++samples_offensive; else ++samples_defensive;
            auto it = last_posture.find(a.id);
            if (it != last_posture.end() && it->second != p) ++posture_transitions;
            last_posture[a.id] = p;
            const bool am = a.attack_move || a.delayed_attack_move;
            if (am) ++samples_attackmove;
            auto ia = last_attack.find(a.id);
            if (ia != last_attack.end() && am && !ia->second) ++attack_entries;
            last_attack[a.id] = am;
            if (a.isolated) ++samples_isolated;
        }
    }
    const double elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

    std::vector<double> prov_end;
    std::size_t eliminated = 0;
    double leader_end = 0.0;
    for (const auto& wn : bw.world.nations) {
        prov_end.push_back(static_cast<double>(wn.provinces.size()));
        if (wn.provinces.empty()) ++eliminated;
        leader_end = std::max(leader_end, static_cast<double>(wn.provinces.size()));
    }
    double leader_start = 0.0;
    for (double v : prov_start) leader_start = std::max(leader_start, v);

    std::uint64_t wars = 0;
    for (std::uint8_t x = 0; x < nation_count; ++x)
        for (std::uint8_t y = static_cast<std::uint8_t>(x + 1); y < nation_count; ++y)
            if (bw.ai.diplomacy().is_at_war(x, y)) ++wars;

    // Edificios y cobertura (guías de veteranos: Oficina en todas, Cuartel/Taller en dobles).
    const std::size_t total_p = bw.world.provinces.size();
    std::uint64_t n_office = 0, n_barracks = 0, n_barracks_double = 0;
    std::uint64_t n_factory = 0, n_factory_double = 0, n_fortress = 0, n_railroad = 0, n_harbor = 0, n_aerodrome = 0;
    for (std::size_t pid = 0; pid < total_p; ++pid) {
        const auto id = static_cast<std::uint16_t>(pid);
        const bool is_double = bw.econ.province_economy(id) != nullptr && bw.econ.province_economy(id)->has_secondary_resource;
        if (bw.pm.province_state(id) == nullptr) continue;
        if (bw.pm.building_level(id, province::BuildingType::RecruitingOffice) > 0) ++n_office;
        if (bw.pm.building_level(id, province::BuildingType::Barracks) > 0) { ++n_barracks; if (is_double) ++n_barracks_double; }
        if (bw.pm.building_level(id, province::BuildingType::Factory) > 0) { ++n_factory; if (is_double) ++n_factory_double; }
        if (bw.pm.building_level(id, province::BuildingType::Fortress) > 0) ++n_fortress;
        if (bw.pm.building_level(id, province::BuildingType::Railroad) > 0) ++n_railroad;
        if (bw.pm.building_level(id, province::BuildingType::Harbor) > 0) ++n_harbor;
        if (bw.pm.building_level(id, province::BuildingType::Aerodrome) > 0) ++n_aerodrome;
    }

    // Fuerzas al cierre.
    const military::MilitaryConfig mc = military::make_default_military_config();
    std::uint64_t qty_inf = 0, qty_cav = 0, qty_art = 0, qty_tank = 0, qty_ac = 0, qty_other = 0;
    double morale_sum = 0.0, org_sum = 0.0;
    std::uint64_t army_count = 0, isolated_end = 0;
    double hp_ratio_sum = 0.0;
    for (const auto& a : bw.mil.armies()) {
        if (!a.is_alive()) continue;
        ++army_count;
        morale_sum += a.morale;
        org_sum += a.organization;
        if (a.isolated) ++isolated_end;
        std::int32_t cap = 0;
        for (const auto& ug : a.units) {
            if (ug.quantity <= 0) continue;
            cap += ug.quantity * military::unit_def(mc, ug.type).max_hp;
            switch (ug.type) {
                case military::UnitType::Infantry: qty_inf += ug.quantity; break;
                case military::UnitType::Cavalry: qty_cav += ug.quantity; break;
                case military::UnitType::Artillery: qty_art += ug.quantity; break;
                case military::UnitType::Tank: qty_tank += ug.quantity; break;
                case military::UnitType::ArmoredCar: qty_ac += ug.quantity; break;
                default: qty_other += ug.quantity; break;
            }
        }
        if (cap > 0) hp_ratio_sum += static_cast<double>(a.total_hp()) / static_cast<double>(cap);
    }

    const auto& ad = bw.ai.diagnostics();
    const auto& md = bw.mil.diagnostics();
    const auto& pd = bw.pm.diagnostics();
    std::printf("MATCH elapsed_ms=%.0f nations=%zu provinces=%zu\n", elapsed_ms, nation_count, total_p);
    std::printf("MATCH posture_transitions_sampled=%llu attackmove_entries_sampled=%llu\n",
                (unsigned long long)posture_transitions, (unsigned long long)attack_entries);
    std::printf("MATCH posture_samples passive=%llu defensive=%llu offensive=%llu attackmove=%llu isolated=%llu total_army_samples=%llu\n",
                (unsigned long long)samples_passive, (unsigned long long)samples_defensive,
                (unsigned long long)samples_offensive, (unsigned long long)samples_attackmove,
                (unsigned long long)samples_isolated, (unsigned long long)samples_armies);
    std::printf("MATCH ai decisions=%llu buildings_built=%llu upgraded=%llu repaired=%llu espionage_ops=%llu agents_recruited=%llu sabotages=%llu disbanded=%llu\n",
                (unsigned long long)ad.decisions_recorded, (unsigned long long)ad.buildings_built,
                (unsigned long long)ad.buildings_upgraded, (unsigned long long)ad.buildings_repaired,
                (unsigned long long)ad.espionage_ops_launched, (unsigned long long)ad.agents_recruited,
                (unsigned long long)ad.sabotages_applied, (unsigned long long)ad.units_disbanded);
    std::printf("MATCH mil battles_started=%llu occupations=%llu retreats=%llu attack_moves_engaged=%llu moves_ordered=%llu units_created=%llu\n",
                (unsigned long long)md.battles_started, (unsigned long long)md.occupations_completed,
                (unsigned long long)md.retreats_triggered, (unsigned long long)md.attack_moves_engaged,
                (unsigned long long)md.moves_ordered, (unsigned long long)md.total_units_created);
    std::printf("MATCH province revolts=%llu buildings_demolished=%llu\n",
                (unsigned long long)pd.revolts_triggered, (unsigned long long)pd.buildings_demolished);
    std::printf("MATCH wars_active=%llu\n", (unsigned long long)wars);
    std::printf("MATCH buildings office=%llu (%.1f%%) barracks=%llu barracks_double=%llu (%.1f%%) factory=%llu factory_double=%llu (%.1f%%) fortress=%llu railroad=%llu harbor=%llu aerodrome=%llu\n",
                (unsigned long long)n_office, total_p ? 100.0 * n_office / total_p : 0.0,
                (unsigned long long)n_barracks, (unsigned long long)n_barracks_double,
                n_barracks ? 100.0 * n_barracks_double / n_barracks : 0.0,
                (unsigned long long)n_factory, (unsigned long long)n_factory_double,
                n_factory ? 100.0 * n_factory_double / n_factory : 0.0,
                (unsigned long long)n_fortress,
                (unsigned long long)n_railroad, (unsigned long long)n_harbor, (unsigned long long)n_aerodrome);
    std::printf("MATCH forces armies=%llu inf=%llu cav=%llu art=%llu tank=%llu armored=%llu other=%llu avg_morale=%.1f avg_org=%.1f avg_hp_ratio=%.2f isolated_end=%llu\n",
                (unsigned long long)army_count, (unsigned long long)qty_inf, (unsigned long long)qty_cav,
                (unsigned long long)qty_art, (unsigned long long)qty_tank, (unsigned long long)qty_ac,
                (unsigned long long)qty_other,
                army_count ? morale_sum / army_count : 0.0, army_count ? org_sum / army_count : 0.0,
                army_count ? hp_ratio_sum / army_count : 0.0, (unsigned long long)isolated_end);
    std::printf("MATCH snowball gini_start=%.4f gini_end=%.4f leader_start=%.0f leader_end=%.0f leader_share_end=%.3f eliminated=%zu\n",
                gini_of(prov_start), gini_of(prov_end), leader_start, leader_end,
                total_prov > 0 ? leader_end / total_prov : 0.0, eliminated);
}

// Sandbox mínimo (mundo generado) para micro-mediciones de tiempos/costes.
struct MicroSandbox {
    world::WorldMap world;
    simulation::SimulationManager sim;
    economy::EconomySystem econ;
    military::MilitarySystem mil;
    ai::AIManager ai;
    province::ProvinceManager pm;

    bool init() {
        world::GenerationParams gp;
        gp.seed = 8443ULL;
        gp.width = 640;
        gp.height = 304;
        if (!world::generate_world(gp, world).is_ok()) return false;
        simulation::SimulationConfig sc;
        sc.start_date = simulation::WorldDate{1914, 1, 1, 0, 0, 0};
        sc.rng_seed = 19081914ULL ^ 8443ULL;
        sc.start_paused = false;
        sim.initialize(sc);
        if (!econ.initialize(world, sim).is_ok()) return false;
        const std::array<std::int64_t, economy::kResourceCount> grant = {
            50000, 50000, 50000, 50000, 50000, 50000, 50000, 500000};
        for (std::size_t n = 0; n < world.nations.size(); ++n)
            econ.refund_resources(static_cast<std::uint8_t>(n), grant, sim.current_time());
        if (!mil.initialize(world, sim, econ, military::make_default_military_config(), nullptr, nullptr, true).is_ok()) return false;
        ai::AIConfig ac;
        if (!ai.initialize(world, sim, econ, mil, ac, 0U).is_ok()) return false;
        province::ProvinceConfig pc;
        return pm.initialize(world, sim, econ, mil, &ai.diplomacy(), &ai.intelligence(), nullptr, pc).is_ok();
    }
};

void run_micro_telemetry() {
    MicroSandbox sb;
    if (!sb.init() || sb.world.nations.size() < 2U) { std::printf("MICRO_ERROR init_failed\n"); return; }
    const std::uint8_t n = 0U;
    const std::uint16_t cap = sb.pm.nation_capital(n);

    std::printf("MICRO build_seconds factory@cap=%lld fortress@cap=%lld railroad@cap=%lld\n",
                (long long)sb.pm.calculate_build_duration_seconds(province::BuildingType::Factory, 1, cap),
                (long long)sb.pm.calculate_build_duration_seconds(province::BuildingType::Fortress, 1, cap),
                (long long)sb.pm.calculate_build_duration_seconds(province::BuildingType::Railroad, 1, cap));

    // Reclutamiento efectivo de infantería con Oficina (como el test de cronología).
    bool ok_recruit = false;
    std::int64_t eff_inf = -1;
    if (sb.pm.start_building(n, cap, 1U, province::BuildingType::RecruitingOffice).is_ok()) {
        sb.sim.advance_by_seconds(simulation::kSecondsPerDay);
        const military::MilitaryConfig mc = military::make_default_military_config();
        const std::int64_t base_prod = military::unit_def(mc, military::UnitType::Infantry).production_time_seconds;
        ok_recruit = sb.pm.can_recruit_unit_in_province(n, cap, military::UnitType::Infantry, base_prod, eff_inf);
    }
    std::printf("MICRO recruit_infantry_effective_seconds=%lld ok=%d\n", (long long)eff_inf, ok_recruit ? 1 : 0);

    // Reparación de fortaleza: coste frente al coste base de construcción.
    std::int64_t repair_money_pct = -1;
    std::int32_t integrity_after_damage = -1;
    if (sb.pm.start_building(n, cap, 4U, province::BuildingType::Fortress).is_ok()) {
        sb.sim.advance_by_seconds(simulation::kSecondsPerDay * 3);
        sb.pm.on_province_battle_damage(cap, 360, sb.sim.current_time());
        const auto* slot = sb.pm.find_parcel(cap, 4U);
        if (slot != nullptr) {
            integrity_after_damage = slot->integrity_pct;
            const auto rcost = sb.pm.calculate_repair_cost(*slot);
            const auto bcost = sb.pm.calculate_build_cost(province::BuildingType::Fortress, slot->level);
            const std::size_t mi = static_cast<std::size_t>(economy::ResourceId::Money);
            if (bcost[mi] > 0) repair_money_pct = (rcost[mi] * 100) / bcost[mi];
        }
    }
    std::printf("MICRO fortress_integrity_after_damage=%d repair_money_pct_of_base=%lld\n",
                integrity_after_damage, (long long)repair_money_pct);

    // Recuperación de moral ocupada: capturar una provincia de la nación 1 y medir
    // la convergencia hacia su moral objetivo (días hasta >=70, moral al día 7 y objetivo).
    std::uint16_t victim = world::kNoProvince;
    if (!sb.world.nations[1].provinces.empty()) victim = sb.world.nations[1].provinces[0];
    std::int32_t morale_at_capture = -1;
    std::int32_t days_to_70 = -1;
    std::int32_t morale_day2 = -1, morale_day3 = -1, morale_day7 = -1;
    std::int32_t target_morale = -1;
    if (victim != world::kNoProvince) {
        auto& n1_provs = sb.world.nations[1].provinces;
        n1_provs.erase(std::remove(n1_provs.begin(), n1_provs.end(), victim), n1_provs.end());
        sb.world.provinces[victim].nation_id = 0U;
        sb.world.nations[0].provinces.push_back(victim);
        sb.pm.on_province_captured(victim, 1U, 0U, sb.sim.current_time());
        const auto* st = sb.pm.province_state(victim);
        if (st != nullptr) morale_at_capture = st->morale;
        for (int d = 1; d <= 14; ++d) {
            sb.sim.advance_by_seconds(simulation::kSecondsPerDay);
            const auto* cur = sb.pm.province_state(victim);
            if (cur == nullptr) continue;
            target_morale = cur->target_morale;
            if (d == 2) morale_day2 = cur->morale;
            if (d == 3) morale_day3 = cur->morale;
            if (d == 7) morale_day7 = cur->morale;
            if (days_to_70 < 0 && cur->morale >= 70) days_to_70 = d;
        }
    }
    std::printf("MICRO occupied_morale_at_capture=%d target_morale=%d morale_day2=%d morale_day3=%d morale_day7=%d days_to_morale_70=%d\n",
                morale_at_capture, target_morale, morale_day2, morale_day3, morale_day7, days_to_70);
}

} // namespace

int main() {
    std::printf("=== IRON FRONT TELEMETRIA (partida simulada Europa 1908, 30 dias) ===\n");
    print_config_snapshot();
    run_micro_telemetry();
    run_match_telemetry();
    std::printf("=== FIN TELEMETRIA ===\n");
    return 0;
}
