// Telemetría del conflicto Weimar vs Baviera en el escenario histórico 1920.
//
// Objetivo: reproducir headless el escenario "World in Flames 1920" tal como lo
// carga engine/runtime/iron_front_main.cpp, dejar que la IA controle todas las
// naciones y simular N días. Se enfoca EXCLUSIVAMENTE en capturar la batalla
// entre la República de Weimar y la República Soviética de Baviera, que el
// usuario observa como: "Weimar ataca, parece ganar la batalla, y luego se
// retira".
//
// Para CADA batalla activa o finalizada entre Weimar y Baviera se telemetriza:
//   - battle_id, provincia, atacante/defensor (nación + ejército).
//   - rounds, moral_start, pérdidas por lado.
//   - poder de cada lado (evaluate_army_strength: effective_attack/defense).
//   - ratio my/en y la decisión de retiro de la IA (réplica exacta de la
//     protección is_winning de la PR #25 en engine/ai/ai_components.cpp ~4311).
//   - el retiro por umbral de moral del military_system (retreat_morale_threshold
//     = 22 + bonus Passive, en engine/military/military_system.cpp ~8223), que
//     NO tiene la guard is_winning y puede forzar retiro aun ganando.
//
// Esto permite distinguir el mecanismo real del "Weimar gana y se retira":
//   (a) retiro de la IA (severely_outnumbered || (critical_morale && !is_winning)),
//   (b) retiro por umbral moral del military_system (morale <= threshold),
//   (c) otro trigger (postura/holdout/agotamiento).
//
// Uso: ejecutar desde la raíz del repo (lee data/europa_1908.ifgeo y
//       data/doctrina_iron_front.json). Salida VERDICT PASS / VERDICT FAIL.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "engine/ai/ai_manager.hpp"
#include "engine/ai/ai_types.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/economy/economy_types.hpp"
#include "engine/economy/world_market.hpp"
#include "engine/geo/geo_binary.hpp"
#include "engine/geo/geo_economy_bridge.hpp"
#include "engine/geo/geo_projector.hpp"
#include "engine/military/military_system.hpp"
#include "engine/military/military_types.hpp"
#include "engine/politics/historical_politics_system.hpp"
#include "engine/politics/scenario_1920.hpp"
#include "engine/province/province_manager.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/victory/coalition_victory_system.hpp"
#include "engine/victory/victory_types.hpp"
#include "engine/world/world_generator.hpp"

namespace {

using namespace engine;

constexpr int kTotalDays = 120;        // 120 días de simulación.
constexpr std::uint64_t kRngSeed = 19200101ULL;

// Constantes réplica de la configuración de retiro (no expuestas públicamente).
constexpr std::int32_t kRetreatMoraleThreshold = 22;   // military_types.hpp:332
constexpr std::int32_t kPosturePassiveRetreatBonus = 18; // military_types.hpp:400
constexpr std::int32_t kRetreatPowerRatioPct = 55;     // ai_types.hpp:1031
constexpr std::int32_t kCriticalMoraleNoGen = 30;      // ai_components.cpp:4308
constexpr std::int32_t kCriticalMoraleWithGen = 36;    // ai_components.cpp:4308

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
    economy::WorldMarket market;

    std::int32_t weimar_id = -1;
    std::int32_t bavaria_id = -1;

    bool init() {
        // Cargar el paquete geográfico real (1908); el 1920 se deriva del mismo
        // mapa y luego se remapa a naciones 1920.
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

        // Remap a naciones 1920 (Weimar=0, Baviera=1 en kNations1920).
        politics::apply_1920_remap_to_world(world, rctx);

        // Identificación de Weimar y Baviera.
        weimar_id = politics::find_1920_nation(world, "República de Weimar");
        bavaria_id = politics::find_1920_nation(world, "República Soviética de Baviera");

        // --- Inicialización idéntica a iron_front_main.cpp para 1920 ---------
        simulation::SimulationConfig sc = {};
        sc.start_date = {1920, 1, 1, 0, 0, 0};
        sc.rng_seed = kRngSeed;
        sc.start_paused = false;
        sc.enable_calendar_markers = true;
        sc.initial_event_capacity = 256U;
        sc.max_events_per_update = 0U;   // sin límite (headless)
        sc.max_update_budget_ms = 0U;    // sin límite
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
        // Diplomacia histórica 1920 (Weimar declara guerra a Baviera).
        politics::apply_1920_initial_diplomacy(ai.diplomacy(), world);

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

        const bool balanced_virgin = false;
        if (!politics.initialize(world, sim, econ, mil, ai.diplomacy(), &pm,
                                 static_cast<std::uint8_t>(0U), false).is_ok()) {
            return false;
        }
        politics::apply_1920_initial_politics(politics, world);
        politics::apply_1920_spanish_flu_and_collapse(world, econ, pm, balanced_virgin);

        if (!victory.initialize(world, sim, econ, mil, ai.diplomacy(),
                                &ai.intelligence(), &pm, &politics, 0U).is_ok()) {
            return false;
        }
        ai.attach_victory_system(&victory);

        // Mercado mundial (como en main, con all_outmap_independent = is_1920).
        std::vector<std::string> market_names;
        market_names.reserve(world.nations.size());
        for (const auto& wn : world.nations) market_names.push_back(wn.name);
        economy::MarketConfig mcfg = {};
        mcfg.all_outmap_independent = true;
        if (!market.initialize(econ, sim, mcfg, &ai.diplomacy(), &market_names).is_ok()) {
            return false;
        }
        ai.attach_world_market(&market);
        return true;
    }

    // Poder de un ejército réplica de army_power() en ai_components.cpp.
    std::int32_t army_power(const military::Army& army, bool atk) const {
        const auto br = mil.evaluate_army_strength(army.id, atk, army.location_province);
        return std::max(1, atk ? br.effective_attack : br.effective_defense);
    }

    const char* nation_name(std::int32_t nid) const {
        if (nid < 0 || static_cast<std::size_t>(nid) >= world.nations.size()) return "?";
        return world.nations[static_cast<std::size_t>(nid)].name.c_str();
    }

    const char* province_name(std::uint16_t pid) const {
        if (pid >= world.provinces.size()) return "?";
        return world.provinces[static_cast<std::size_t>(pid)].name.c_str();
    }

    std::int64_t total_units(const military::Army& a) const {
        std::int64_t s = 0;
        for (const auto& g : a.units) if (g.quantity > 0) s += g.quantity;
        return s;
    }

    // Umbral de retiro por moral del military_system (réplica de ~8223).
    std::int32_t retreat_threshold(const military::Army& a) const {
        return kRetreatMoraleThreshold +
            ((a.posture == military::CombatPosture::Passive) ? kPosturePassiveRetreatBonus : 0);
    }
};

// --- Telemetría de una batalla activa -------------------------------------
void telemetry_active_battle(const ScenarioSim& s, int day, const military::ActiveBattle& b) {
    const bool involves = (b.attacker_nation == static_cast<std::uint8_t>(s.weimar_id)) ||
                          (b.defender_nation == static_cast<std::uint8_t>(s.weimar_id)) ||
                          (b.attacker_nation == static_cast<std::uint8_t>(s.bavaria_id)) ||
                          (b.defender_nation == static_cast<std::uint8_t>(s.bavaria_id));
    if (!involves) return;

    const auto* atk = s.mil.find_army(b.attacker_army_id);
    const auto* def = s.mil.find_army(b.defender_army_id);
    if (atk == nullptr || def == nullptr) return;

    const std::int32_t atk_p = s.army_power(*atk, true);
    const std::int32_t def_p = s.army_power(*def, false);
    const std::int32_t ratio_pct = (def_p > 0) ? (atk_p * 100) / def_p : 0;

    // Decisión de retiro de la IA réplica (PR #25) para el atacante.
    const bool atk_has_gen = (atk->general_id != military::kInvalidGeneralId);
    const std::int32_t atk_eff_pct = atk_has_gen
        ? std::min(90, kRetreatPowerRatioPct + 15) : kRetreatPowerRatioPct;
    const bool atk_severely = (atk_p * 100) < (def_p * atk_eff_pct);
    const bool atk_crit = atk->morale < (atk_has_gen ? kCriticalMoraleWithGen : kCriticalMoraleNoGen);
    const bool atk_winning = (atk_p * 100) >= (def_p * 100);
    const bool atk_ai_retreat = atk_severely || (atk_crit && !atk_winning);

    const bool def_has_gen = (def->general_id != military::kInvalidGeneralId);
    const std::int32_t def_eff_pct = def_has_gen
        ? std::min(90, kRetreatPowerRatioPct + 15) : kRetreatPowerRatioPct;
    const bool def_severely = (def_p * 100) < (atk_p * def_eff_pct);
    const bool def_crit = def->morale < (def_has_gen ? kCriticalMoraleWithGen : kCriticalMoraleNoGen);
    const bool def_winning = (def_p * 100) >= (atk_p * 100);
    const bool def_ai_retreat = def_severely || (def_crit && !def_winning);

    // Retiro por umbral moral del military_system (NO tiene guard is_winning).
    const std::int32_t atk_thr = s.retreat_threshold(*atk);
    const std::int32_t def_thr = s.retreat_threshold(*def);
    const bool atk_morale_retreat = atk->morale <= atk_thr;
    const bool def_morale_retreat = def->morale <= def_thr;

    std::printf("BATTLE_ACT day=%d bid=%u prov=%u(%s) atk=%d(%u) def=%d(%u) rounds=%d "
                "atk_m=%d def_m=%d atk_p=%d def_p=%d ratio=%d%% "
                "atk{sev=%d crit=%d win=%d ai_ret=%d mthr=%d(%d)} "
                "def{sev=%d crit=%d win=%d ai_ret=%d mthr=%d(%d)}\n",
                day, b.battle_id, b.province_id, s.province_name(b.province_id),
                s.weimar_id, b.attacker_army_id, s.bavaria_id, b.defender_army_id,
                b.rounds, atk->morale, def->morale, atk_p, def_p, ratio_pct,
                atk_severely ? 1 : 0, atk_crit ? 1 : 0, atk_winning ? 1 : 0,
                atk_ai_retreat ? 1 : 0, atk_morale_retreat ? 1 : 0, atk_thr,
                def_severely ? 1 : 0, def_crit ? 1 : 0, def_winning ? 1 : 0,
                def_ai_retreat ? 1 : 0, def_morale_retreat ? 1 : 0, def_thr);
}

// --- Telemetría de una batalla finalizada ---------------------------------
void telemetry_finished_battle(const ScenarioSim& s, int day, const military::BattleReport& r) {
    const bool involves = (r.attacker_nation == static_cast<std::uint8_t>(s.weimar_id)) ||
                          (r.defender_nation == static_cast<std::uint8_t>(s.weimar_id)) ||
                          (r.attacker_nation == static_cast<std::uint8_t>(s.bavaria_id)) ||
                          (r.defender_nation == static_cast<std::uint8_t>(s.bavaria_id));
    if (!involves) return;

    // Recuperar estado final de los ejércitos si aún existen.
    const auto* atk = s.mil.find_army(r.attacker_army_id);
    const auto* def = s.mil.find_army(r.defender_army_id);
    const std::int32_t atk_p = atk ? s.army_power(*atk, true) : 0;
    const std::int32_t def_p = def ? s.army_power(*def, false) : 0;
    const std::int32_t ratio_pct = (def_p > 0) ? (atk_p * 100) / def_p : 0;
    const bool atk_winning = (atk_p * 100) >= (def_p * 100);

    // Clasificación del mecanismo de retiro.
    const char* mechanism = "victory";
    if (r.outcome == military::BattleOutcome::AttackerRetreat) {
        if (atk && atk->morale <= s.retreat_threshold(*atk)) mechanism = "mil_morale_retreat";
        else if (atk) {
            const bool atk_sev = (atk_p * 100) < (def_p * 55);
            const bool atk_crit = atk->morale < 30;
            if (atk_sev) mechanism = "ai_severe";
            else if (atk_crit && !atk_winning) mechanism = "ai_morale_notwinning";
            else mechanism = "ai_other";
        } else mechanism = "unknown";
    } else if (r.outcome == military::BattleOutcome::DefenderRetreat) {
        if (def && def->morale <= s.retreat_threshold(*def)) mechanism = "mil_morale_retreat";
        else if (def) {
            const bool def_sev = (def_p * 100) < (atk_p * 55);
            const bool def_crit = def->morale < 30;
            if (def_sev) mechanism = "ai_severe";
            else if (def_crit && !(def_p * 100 >= atk_p * 100)) mechanism = "ai_morale_notwinning";
            else mechanism = "ai_other";
        } else mechanism = "unknown";
    }

    std::printf("BATTLE_END day=%d bid=%u prov=%u(%s) atk=%d def=%d rounds=%d "
                "outcome=%s(%d) atk_lost=%d def_lost=%d captured=%d "
                "atk_m0=%d def_m0=%d atk_p=%d def_p=%d ratio=%d%% atk_win=%d mechanism=%s\n",
                day, r.battle_id, r.province_id, s.province_name(r.province_id),
                r.attacker_nation, r.defender_nation, r.rounds,
                military::battle_outcome_es(r.outcome), static_cast<int>(r.outcome),
                r.attacker_total_lost, r.defender_total_lost, r.province_captured ? 1 : 0,
                r.attacker_morale_start, r.defender_morale_start,
                atk_p, def_p, ratio_pct, atk_winning ? 1 : 0, mechanism);
}

} // namespace

int main() {
    std::printf("=== IRON FRONT: TELEMETRIA 1920 (Weimar vs Baviera, %d dias, IA total) ===\n",
                kTotalDays);

    ScenarioSim s;
    if (!s.init()) {
        std::printf("VERDICT FAIL (init_fallido)\n");
        return 1;
    }
    std::printf("INIT ok nations=%zu provinces=%zu weimar_id=%d bavaria_id=%d start=%lld\n",
                s.world.nations.size(), s.world.provinces.size(),
                s.weimar_id, s.bavaria_id,
                (long long)s.sim.current_time());
    if (s.weimar_id < 0 || s.bavaria_id < 0) {
        std::printf("VERDICT FAIL (no_se_encontraron_weimar_bavaria)\n");
        return 1;
    }

    // Estado inicial de Weimar y Baviera.
    for (const auto& wn : s.world.nations) {
        if (static_cast<std::int32_t>(wn.id) == s.weimar_id ||
            static_cast<std::int32_t>(wn.id) == s.bavaria_id) {
            std::printf("NATION day=0 id=%u name=%s prov=%zu\n",
                        wn.id, wn.name.c_str(), wn.provinces.size());
        }
    }
    // Guerra activa inicial.
    std::printf("WAR day=0 weimar_bavaria=%d\n",
                s.ai.diplomacy().is_at_war(static_cast<std::uint8_t>(s.weimar_id),
                                           static_cast<std::uint8_t>(s.bavaria_id)) ? 1 : 0);

    std::size_t last_report_count = s.mil.battle_report_count();
    std::size_t battles_seen = 0;
    std::size_t battles_ended = 0;

    const auto t0 = std::chrono::steady_clock::now();
    for (int day = 1; day <= kTotalDays; ++day) {
        s.sim.advance_by_seconds(simulation::kSecondsPerDay);

        // Batallas activas entre Weimar y Baviera (después del avance).
        for (const auto& b : s.mil.active_battles()) {
            telemetry_active_battle(s, day, b);
        }

        // Batallas finalizadas en este paso.
        const std::size_t cnt = s.mil.battle_report_count();
        for (std::size_t i = last_report_count; i < cnt; ++i) {
            const std::size_t rev = cnt - 1 - i;  // recent_battle(0) = más reciente.
            if (const auto* r = s.mil.recent_battle(rev); r != nullptr) {
                telemetry_finished_battle(s, day, *r);
                ++battles_ended;
            }
        }
        last_report_count = cnt;

        // Conteo de batallas activas distintas (para detectar inicio).
        for (const auto& b : s.mil.active_battles()) {
            const bool involves = (b.attacker_nation == static_cast<std::uint8_t>(s.weimar_id)) ||
                                  (b.defender_nation == static_cast<std::uint8_t>(s.weimar_id));
            if (involves) ++battles_seen;
        }
    }
    const double elapsed_ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

    // Estado final de los ejércitos de Weimar y Baviera.
    for (std::uint8_t nid : {static_cast<std::uint8_t>(s.weimar_id),
                              static_cast<std::uint8_t>(s.bavaria_id)}) {
        for (const auto& a : s.mil.armies()) {
            if (!a.is_alive() || a.owner_nation != nid) continue;
            std::printf("ARMY_FINAL nid=%u name=%s id=%u prov=%u(%s) state=%d posture=%s "
                        "morale=%d org=%d units=%lld battle=%u\n",
                        nid, s.nation_name(nid), a.id, a.location_province,
                        s.province_name(a.location_province),
                        static_cast<int>(a.state),
                        military::combat_posture_es(a.posture), a.morale, a.organization,
                        (long long)s.total_units(a), a.active_battle_id);
        }
    }

    const auto& md = s.mil.diagnostics();
    const auto& ad = s.ai.diagnostics();
    std::printf("DIAG sim_time=%lld battles_started=%llu battles_finished=%llu "
                "retreats_triggered=%llu moves=%llu occupations=%llu "
                "attack_moves=%llu ai_decisions=%llu\n",
                (long long)s.sim.current_time(),
                (unsigned long long)md.battles_started,
                (unsigned long long)md.battles_finished,
                (unsigned long long)md.retreats_triggered,
                (unsigned long long)md.moves_ordered,
                (unsigned long long)md.occupations_completed,
                (unsigned long long)md.attack_moves_engaged,
                (unsigned long long)ad.decisions_recorded);
    std::printf("SUMMARY elapsed_ms=%.0f battles_seen=%zu battles_ended=%zu "
                "reports=%zu\n",
                elapsed_ms, battles_seen, battles_ended, s.mil.battle_report_count());

    int failures = 0;
    auto check = [&](bool ok, const char* what) {
        std::printf("CHECK %s %s\n", ok ? "OK" : "FAIL", what);
        if (!ok) ++failures;
    };
    check(s.weimar_id >= 0 && s.bavaria_id >= 0, "weimar_bavaria_identificados");
    check(s.sim.current_time() >= static_cast<simulation::WorldTime>(kTotalDays) *
                 simulation::kSecondsPerDay, "reloj_avanzó_120_dias");
    check(battles_seen > 0, "hubo_batallas_weimar_bavaria");

    if (failures == 0) {
        std::printf("VERDICT PASS\n");
        return 0;
    }
    std::printf("VERDICT FAIL (%d checks fallidos)\n", failures);
    return 1;
}
