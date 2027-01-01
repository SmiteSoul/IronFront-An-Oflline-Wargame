// Telemetría de victoria en simulación de escenario completo.
//
// Objetivo: cargar el escenario real Europa 1908 (data/europa_1908.ifgeo),
// initializar TODOS los subsistemas del juego (simulación, economía, militar,
// IA, provincias, política histórica, coaliciones y victoria) tal como lo hace
// engine/runtime/iron_front_main.cpp, deixar que la IA controle todas las
// naciones y simular N días. Por cada nación y cada muestra se telemetrizan:
//   territorios, ejércitos y unidades por tipo, recursos, producción y
//   estado de victoria (puntos, cuota territorial, viva/eliminada).
//
// Aseguramiento (CHECKS):
//   1. Todos los subsistemas inicializan sin error.
//   2. El reloj de simulación avanza los N días solicitados.
//   3. La IA produce unidades, inicia batallas y mantiene guerras activas.
//   4. La IA avanza en el escenario: el líder territorial final supera al
//      inicial, o la campaña termina con un ganador declarado (victoria/eliminación).
//   5. El sistema de victoria evalúa la campaña (ranking no vacío).
//
// Uso: ejecutar desde la raíz del repo (lee data/europa_1908.ifgeo y
//       data/doctrina_iron_front.json). Salida "VERDICT PASS" / "VERDICT FAIL".

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "engine/ai/ai_manager.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/economy/economy_types.hpp"
#include "engine/geo/geo_binary.hpp"
#include "engine/geo/geo_economy_bridge.hpp"
#include "engine/geo/geo_projector.hpp"
#include "engine/military/military_system.hpp"
#include "engine/military/military_types.hpp"
#include "engine/politics/historical_politics_system.hpp"
#include "engine/province/province_manager.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/victory/coalition_victory_system.hpp"
#include "engine/victory/victory_types.hpp"
#include "engine/world/world_generator.hpp"

namespace {

using namespace engine;

constexpr int kTotalDays = 120;        // 120 días de simulación (4 meses).
constexpr int kSampleEveryDays = 5;     // Muestra de telemetría cada 5 días.
constexpr std::uint64_t kRngSeed = 19081914ULL;

struct ScenarioSim {
    geo::RealCountryPack pack;
    world::WorldMap world;
    geo::RealMapContext rctx;
    simulation::SimulationManager sim;
    economy::EconomySystem econ;
    military::MilitarySystem mil;
    ai::AIManager ai;
    province::ProvinceManager pm;
    politics::HistoricalPoliticsSystem politics;
    victory::CoalitionVictorySystem victory;

    bool init() {
        std::vector<std::uint8_t> raw;
        {
            const char* kPaths[] = {
                "data/europa_1908.ifgeo",
                "../data/europa_1908.ifgeo",
                "/data/europa_1908.ifgeo"
            };
            for (const char* p : kPaths) {
                std::FILE* f = std::fopen(p, "rb");
                if (!f) continue;
                std::fseek(f, 0, SEEK_END);
                const long sz = std::ftell(f);
                if (sz > 0) {
                    std::rewind(f);
                    raw.resize(static_cast<std::size_t>(sz));
                    const std::size_t rd = std::fread(raw.data(), 1U, raw.size(), f);
                    if (rd != raw.size()) raw.clear();
                }
                std::fclose(f);
                if (!raw.empty()) break;
            }
        }
        if (raw.empty() || !geo::load_geopack_from_memory(raw.data(), raw.size(), pack).is_ok() ||
            pack.periods.empty()) {
            return false;
        }
        const geo::RealScenarioPeriod* p1908 = &pack.periods[0];
        if (!geo::build_real_world_map(*p1908, geo::AdminDetailLevel::Admin1, false,
                                      960, 490, world, rctx).is_ok()) {
            return false;
        }

        // --- Initialización idéntica al arranque del juego (iron_front_main.cpp) ---
        simulation::SimulationConfig sc = {};
        sc.start_date = {p1908->effective_start_year(), p1908->start_month, p1908->start_day, 0, 0, 0};
        sc.rng_seed = kRngSeed;
        sc.start_paused = false;
        sc.enable_calendar_markers = true;
        sc.initial_event_capacity = 256U;
        // Simulación headless: sin límite de eventos ni de presupuesto por paso,
        // para que advance_by_seconds() recorre los días completos (el juego usa
        // presupuestos por fotograma para mantener FPS, inapropiados aquí).
        sc.max_events_per_update = 0U;   // 0 = sin límite
        sc.max_update_budget_ms = 0U;    // 0 = sin límite
        sim.initialize(sc);
        sim.scheduler().clear();

        geo::RealToGameEconomyScale esc = {};
        if (!geo::initialize_real_world_economy(*p1908, rctx, world, esc, sim, econ).is_ok()) {
            return false;
        }
        if (!mil.initialize(world, sim, econ, military::make_default_military_config(),
                            p1908, &rctx, true).is_ok()) {
            return false;
        }

        ai::AIConfig ac = {};
        if (!ai.initialize(world, sim, econ, mil, ac, 0xFFU).is_ok()) return false;
        ai.doctrine().load_from_file("data/doctrina_iron_front.json");
        ai.diplomacy().apply_historical_1908_diplomacy();

        province::ProvinceConfig pc = {};
        if (!pm.initialize(world, sim, econ, mil, &ai.diplomacy(), &ai.intelligence(),
                           &rctx, pc, p1908).is_ok()) {
            return false;
        }
        ai.attach_province_manager(&pm);
        mil.set_province_morale_query(
            [](void* ctx, std::uint16_t province_id) noexcept -> std::int32_t {
                const auto* self = static_cast<const ScenarioSim*>(ctx);
                if (self == nullptr) return 80;
                const auto* ps = self->pm.province_state(province_id);
                return (ps != nullptr) ? ps->morale : 80;
            }, this);

        if (!politics.initialize(world, sim, econ, mil, ai.diplomacy(), &pm, 0U, true).is_ok()) {
            return false;
        }
        if (!victory.initialize(world, sim, econ, mil, ai.diplomacy(),
                                &ai.intelligence(), &pm, &politics, 0U).is_ok()) {
            return false;
        }
        ai.attach_victory_system(&victory);
        return true;
    }
};

struct NationSnapshot {
    std::uint8_t nation_id = 0;
    std::string name;
    bool alive = true;
    std::int64_t provinces = 0;
    std::int64_t armies = 0;
    std::int64_t inf = 0, cav = 0, art = 0, tank = 0, ac = 0;
    std::int64_t naval = 0, air = 0, transport = 0;
    std::int64_t money_stock = 0, grain_stock = 0;
    std::int64_t income = 0;
    std::int64_t victory_points = 0;
    std::int64_t power_index = 0;
    std::int64_t territory_share_pct = 0;
};

NationSnapshot snapshot_nation(const ScenarioSim& s, std::uint8_t nid) {
    NationSnapshot sn;
    sn.nation_id = nid;
    sn.name = (nid < s.world.nations.size()) ? s.world.nations[nid].name : std::string("?");

    if (nid < s.world.nations.size()) {
        sn.provinces = static_cast<std::int64_t>(s.world.nations[nid].provinces.size());
        sn.alive = !s.world.nations[nid].provinces.empty();
    }

    const military::MilitaryConfig mc = military::make_default_military_config();
    for (const auto& a : s.mil.armies()) {
        if (!a.is_alive() || a.owner_nation != nid) continue;
        ++sn.armies;
        for (const auto& g : a.units) {
            if (g.quantity <= 0) continue;
            switch (g.type) {
                case military::UnitType::Infantry:    sn.inf += g.quantity; break;
                case military::UnitType::Cavalry:     sn.cav += g.quantity; break;
                case military::UnitType::Artillery:   sn.art += g.quantity; break;
                case military::UnitType::Tank:        sn.tank += g.quantity; break;
                case military::UnitType::ArmoredCar:  sn.ac += g.quantity; break;
                case military::UnitType::Transport:   sn.transport += g.quantity; break;
                case military::UnitType::Fighter:     sn.air += g.quantity; break;
                case military::UnitType::Bomber:      sn.air += g.quantity; break;
                default:
                    if (a.domain == military::UnitDomain::Naval) sn.naval += g.quantity;
                    else if (a.domain == military::UnitDomain::Air) sn.air += g.quantity;
                    else sn.inf += g.quantity;
                    break;
            }
        }
    }

    const auto* ne = s.econ.nation_economy(nid);
    if (ne != nullptr) {
        const std::size_t mi = static_cast<std::size_t>(economy::ResourceId::Money);
        const std::size_t gi = static_cast<std::size_t>(economy::ResourceId::Grain);
        sn.money_stock = ne->resources[mi].stock;
        sn.grain_stock = ne->resources[gi].stock;
        sn.income = ne->income;
    }

    const auto* vs = s.victory.nation_state(nid);
    if (vs != nullptr) {
        sn.victory_points = vs->victory_points;
        sn.territory_share_pct = vs->territory_share_pct;
        sn.power_index = vs->power.total_power_index;
        sn.alive = vs->alive;
    }
    return sn;
}

void print_snapshot_line(const char* tag, int day, const NationSnapshot& sn) {
    std::printf("TELEM %s day=%d nid=%u name=%s alive=%d prov=%lld armies=%lld "
                "inf=%lld cav=%lld art=%lld tank=%lld ac=%lld naval=%lld air=%lld transport=%lld "
                "money=%lld grain=%lld income=%lld vp=%lld power=%lld share=%lld\n",
                tag, day, (unsigned)sn.nation_id, sn.name.c_str(), sn.alive ? 1 : 0,
                (long long)sn.provinces, (long long)sn.armies,
                (long long)sn.inf, (long long)sn.cav, (long long)sn.art, (long long)sn.tank,
                (long long)sn.ac, (long long)sn.naval, (long long)sn.air, (long long)sn.transport,
                (long long)sn.money_stock, (long long)sn.grain_stock, (long long)sn.income,
                (long long)sn.victory_points, (long long)sn.power_index,
                (long long)sn.territory_share_pct);
}

} // namespace

int main() {
    std::printf("=== IRON FRONT: TELEMETRIA VICTORIA (escenario Europa 1908, %d dias, IA total) ===\n",
                kTotalDays);

    ScenarioSim s;
    if (!s.init()) {
        std::printf("VERDICT FAIL (init_fallido)\n");
        return 1;
    }
    std::printf("INIT ok nations=%zu provinces=%zu start=%lld\n",
                s.world.nations.size(), s.world.provinces.size(),
                (long long)s.sim.current_time());

    const std::size_t nation_count = s.world.nations.size();
    const std::int64_t total_prov = static_cast<std::int64_t>(s.world.provinces.size());

    std::int64_t leader_prov_start = 0;
    std::int64_t leader_vp_start = 0;
    for (std::size_t i = 0; i < nation_count; ++i) {
        const auto sn = snapshot_nation(s, static_cast<std::uint8_t>(i));
        leader_prov_start = std::max(leader_prov_start, sn.provinces);
        leader_vp_start = std::max(leader_vp_start, sn.victory_points);
    }
    std::printf("SNAPSHOT day=0 leader_prov=%lld leader_vp=%lld\n",
                (long long)leader_prov_start, (long long)leader_vp_start);

    // --- Simulación: avanzar kTotalDays en pasos de 1 día ---
    const auto t0 = std::chrono::steady_clock::now();
    int next_sample = kSampleEveryDays;
    for (int day = 1; day <= kTotalDays; ++day) {
        s.sim.advance_by_seconds(simulation::kSecondsPerDay);
        if (day == next_sample) {
            for (std::size_t i = 0; i < nation_count; ++i) {
                const auto sn = snapshot_nation(s, static_cast<std::uint8_t>(i));
                print_snapshot_line("S", day, sn);
            }
            next_sample += kSampleEveryDays;
        }
    }
    const double elapsed_ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

    // --- Muestra final completa ---
    for (std::size_t i = 0; i < nation_count; ++i) {
        const auto sn = snapshot_nation(s, static_cast<std::uint8_t>(i));
        print_snapshot_line("F", kTotalDays, sn);
    }

    // --- Resumen de campaña / victoria ---
    const auto& summary = s.victory.campaign_summary();
    std::printf("CAMPAIGN outcome=%s ended=%d elapsed_days=%lld winner=%s reason=%s\n",
                victory::campaign_outcome_es(summary.outcome), summary.ended ? 1 : 0,
                (long long)summary.elapsed_days,
                summary.winner_label[0] != '\0' ? summary.winner_label : "-",
                summary.end_reason_es[0] != '\0' ? summary.end_reason_es : "-");

    std::int64_t leader_prov_end = 0, leader_vp_end = 0;
    std::size_t eliminated = 0;
    for (std::size_t i = 0; i < nation_count; ++i) {
        const auto sn = snapshot_nation(s, static_cast<std::uint8_t>(i));
        leader_prov_end = std::max(leader_prov_end, sn.provinces);
        leader_vp_end = std::max(leader_vp_end, sn.victory_points);
        if (!sn.alive) ++eliminated;
    }
    std::printf("SUMMARY elapsed_ms=%.0f nations=%zu eliminated=%zu leader_prov=%lld (start %lld) "
                "leader_vp=%lld (start %lld) total_prov=%lld\n",
                elapsed_ms, nation_count, eliminated,
                (long long)leader_prov_end, (long long)leader_prov_start,
                (long long)leader_vp_end, (long long)leader_vp_start, total_prov);

    // Ranking final (top 5).
    const auto& ranking = s.victory.national_ranking();
    std::printf("RANKING top5:\n");
    const std::size_t top = std::min<std::size_t>(5, ranking.size());
    for (std::size_t i = 0; i < top; ++i) {
        const auto& r = ranking[i];
        const std::string name = (r.nation_id < s.world.nations.size())
                                     ? s.world.nations[r.nation_id].name
                                     : std::string("?");
        std::printf("  #%d %s vp=%lld power=%lld prov=%lld share=%lld%% delta=%lld\n",
                    r.rank, name.c_str(), (long long)r.victory_points,
                    (long long)r.power_index, (long long)r.province_count,
                    (long long)r.territory_share_pct, (long long)r.rank_delta);
    }

    // --- Diagnósticos de subsistemas ---
    const auto& md = s.mil.diagnostics();
    const auto& ad = s.ai.diagnostics();
    std::uint64_t wars = 0;
    for (std::uint8_t x = 0; x < nation_count; ++x)
        for (std::uint8_t y = static_cast<std::uint8_t>(x + 1); y < nation_count; ++y)
            if (s.ai.diplomacy().is_at_war(x, y)) ++wars;
    std::printf("DIAG sim_time=%lld units_created=%llu units_destroyed=%llu battles=%llu "
                "battles_finished=%llu moves=%llu occupations=%llu attack_moves=%llu "
                "ai_decisions=%llu buildings_built=%llu wars_active=%llu "
                "embarks=%llu disembarks=%llu amphibious_interrupted=%llu embarked_losses=%llu\n",
                (long long)s.sim.current_time(),
                (unsigned long long)md.total_units_created,
                (unsigned long long)md.total_units_destroyed,
                (unsigned long long)md.battles_started,
                (unsigned long long)md.battles_finished,
                (unsigned long long)md.moves_ordered,
                (unsigned long long)md.occupations_completed,
                (unsigned long long)md.attack_moves_engaged,
                (unsigned long long)ad.decisions_recorded,
                (unsigned long long)ad.buildings_built,
                (unsigned long long)wars,
                (unsigned long long)md.embark_completed,
                (unsigned long long)md.disembark_completed,
                (unsigned long long)md.amphibious_interrupted,
                (unsigned long long)md.embarked_losses_from_sinking);

    // --- CHECKS ---
    int failures = 0;
    auto check = [&](bool ok, const char* what) {
        std::printf("CHECK %s %s\n", ok ? "OK" : "FAIL", what);
        if (!ok) ++failures;
    };

    check(!s.world.nations.empty(), "escenario_cargado");
    check(s.sim.current_time() >= static_cast<simulation::WorldTime>(kTotalDays) *
                 simulation::kSecondsPerDay, "reloj_avanzó_120_dias");
    check(md.total_units_created > 0, "ia_creó_unidades");
    check(md.battles_started > 0, "ia_inició_batallas");
    check(wars > 0, "guerras_activas");
    check(!ranking.empty(), "sistema_victoria_evalúa_ranking");
    check(leader_prov_end > leader_prov_start || summary.ended,
          "ia_avanza_o_hay_ganador");
    check(leader_vp_end >= leader_vp_start, "puntos_victoria_no_retroceden");

    if (failures == 0) {
        std::printf("VERDICT PASS\n");
        return 0;
    }
    std::printf("VERDICT FAIL (%d checks fallidos)\n", failures);
    return 1;
}
