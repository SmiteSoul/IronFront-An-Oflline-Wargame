#include <chrono>
#include <cstdio>
#include <string>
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
#include "tests/test_harness.hpp"

namespace engine::tests {

namespace {

struct HeadlessAISandbox {
    world::WorldMap world;
    simulation::SimulationManager sim;
    economy::EconomySystem econ;
    military::MilitarySystem mil;
    ai::AIManager ai;

    bool init(std::uint64_t seed, bool spawn_garrisons = true, std::uint8_t player_nation = 0xFFU) {
        world::GenerationParams gp;
        gp.seed = seed;
        gp.width = 640;
        gp.height = 304;
        if (!world::generate_world(gp, world).is_ok()) {
            return false;
        }
        simulation::SimulationConfig sc;
        sc.start_date = simulation::WorldDate{1914, 1, 1, 0, 0, 0};
        sc.rng_seed = 19140101ULL ^ seed;
        sc.start_paused = false;
        sim.initialize(sc);

        if (!econ.initialize(world, sim).is_ok()) {
            return false;
        }
        if (!mil.initialize(world, sim, econ, military::make_default_military_config(),
                            nullptr, nullptr, spawn_garrisons).is_ok()) {
            return false;
        }
        ai::AIConfig ac;
        return ai.initialize(world, sim, econ, mil, ac, player_nation).is_ok();
    }
};

bool find_any_border_pair(
    const world::WorldMap& w,
    std::uint8_t a,
    std::uint8_t& out_b,
    std::uint16_t& out_pa,
    std::uint16_t& out_pb) noexcept {
    for (const auto& p : w.provinces) {
        if (p.nation_id != a) continue;
        for (const auto& nb : p.neighbors) {
            const std::uint8_t other = w.provinces[nb.province_id].nation_id;
            if (other != a && other < w.nations.size()) {
                out_b = other;
                out_pa = p.id;
                out_pb = nb.province_id;
                return true;
            }
        }
    }
    return false;
}

} // namespace

void test_ai_doctrine_diplomacy_and_fog_of_war(TestContext& ctx) {
    // 1. Doctrina: carga base + importación offline JSON / CSV / KV
    ai::DoctrineManager dm;
    dm.load_builtin_doctrine();
    CHECK(ctx, dm.count() >= 16U);

    const std::size_t json_file_loaded = dm.load_from_file("data/doctrina_iron_front.json");
    CHECK(ctx, json_file_loaded == 4U);
    CHECK(ctx, dm.find_by_id(101) != nullptr);

    const std::string csv_sample =
        "id,category,name,description,source,priority,confidence,score_modifier,rule_key\n"
        "201,Logistics,Reserva de combustible,Conservar reservas de petróleo,Manual,85,90,18,protect_supply_lines\n";
    CHECK(ctx, dm.load_from_csv_text(csv_sample) == 1U);

    const std::string kv_sample =
        "id=202\n"
        "category=Defense\n"
        "name=Guardia en puertos\n"
        "description=No dejar puertos clave sin vigilancia\n"
        "priority=80\n"
        "confidence=88\n"
        "score_modifier=15\n"
        "rule_key=guard_flanks\n"
        "---\n";
    CHECK(ctx, dm.load_from_kv_text(kv_sample) == 1U);

    ai::DoctrineEvalContext dc;
    dc.economic_crisis = true;
    const ai::DoctrineAdvice eco_adv = dm.evaluate_context(ai::DoctrineCategory::Economy, dc);
    CHECK(ctx, eco_adv.matched_count >= 1U);
    CHECK(ctx, eco_adv.total_modifier > 0);
    CHECK(ctx, !eco_adv.primary_principle.empty());

    // 2. Diplomacia: formal vs sorpresa y consecuencias persistentes por traición
    HeadlessAISandbox sb;
    CHECK(ctx, sb.init(8443ULL, false));

    const std::int32_t pop_before = sb.ai.diplomacy().global_popularity(0);
    std::uint32_t prop_id = 0;
    CHECK(ctx, sb.ai.diplomacy().propose_agreement(0, 1, ai::DiplomaticProposalKind::Alliance, "cooperación", &prop_id));
    CHECK(ctx, sb.ai.diplomacy().accept_proposal(prop_id, "acuerdo mutuo"));
    CHECK(ctx, sb.ai.diplomacy().are_allied(0, 1));
    CHECK(ctx, sb.ai.diplomacy().shares_vision(0, 1));

    // Romper alianza con guerra sorpresa hunde confianza y popularidad global
    CHECK(ctx, sb.ai.diplomacy().declare_war(0, 1, false, "ataque sorpresa"));
    CHECK(ctx, sb.ai.diplomacy().is_at_war(0, 1));
    CHECK(ctx, sb.ai.diplomacy().global_popularity(0) < pop_before - 25);
    CHECK(ctx, sb.ai.diplomacy().relation(0, 1).treaties_broken >= 1U);
    CHECK(ctx, sb.ai.diplomacy().relation(0, 1).trust < 30);

    // 3. Niebla de guerra: ejército enemigo en provincia interior no debe verse hasta recon
    std::uint16_t hidden_pid = world::kNoProvince;
    for (const auto& p : sb.world.provinces) {
        if (p.nation_id != 2) continue;
        bool borders_zero = false;
        for (const auto& nb : p.neighbors) {
            if (sb.world.provinces[nb.province_id].nation_id == 0) {
                borders_zero = true;
                break;
            }
        }
        if (!borders_zero) {
            hidden_pid = p.id;
            break;
        }
    }
    if (hidden_pid != world::kNoProvince) {
        CHECK(ctx, sb.mil.spawn_units_direct(2, hidden_pid, military::UnitType::Infantry, 18).is_ok());
        sb.ai.intelligence().refresh_nation_intel(0, sb.sim.current_time());
        const auto* pi_before = sb.ai.intelligence().province_intel(0, hidden_pid);
        CHECK(ctx, pi_before != nullptr);
        CHECK(ctx, pi_before->level == ai::KnowledgeLevel::Unknown);
        CHECK(ctx, pi_before->estimated_units == 0);

        // Tras reconocimiento militar real, la fuerza aparece con confianza alta
        sb.ai.intelligence().inject_recon_report(0, hidden_pid, 90);
        const auto* pi_after = sb.ai.intelligence().province_intel(0, hidden_pid);
        CHECK(ctx, pi_after != nullptr);
        CHECK(ctx, pi_after->level == ai::KnowledgeLevel::Observed);
        CHECK(ctx, pi_after->estimated_units == 18);
    }

    // 4. Operación de espionaje real: descuenta dinero y resuelve por evento
    sb.ai.set_nation_ai_controlled(0, false);
    const std::int64_t money_before = sb.econ.nation_economy(0)->resources[static_cast<std::size_t>(economy::ResourceId::Money)].stock;
    CHECK(ctx, sb.ai.intelligence().launch_espionage_op(0, 2, hidden_pid, ai::EspionageOpType::EconomicIntel).is_ok());
    const std::int64_t money_after = sb.econ.nation_economy(0)->resources[static_cast<std::size_t>(economy::ResourceId::Money)].stock;
    CHECK(ctx, money_after < money_before);
    sb.sim.advance_by_seconds(simulation::kSecondsPerDay * 2);
    CHECK(ctx, sb.ai.intelligence().ops_launched() >= 1ULL);
    CHECK(ctx, sb.ai.intelligence().active_ops_count(0) == 0U);
}

void test_ai_twelve_strategic_scenarios(TestContext& ctx) {
    // Escenario 1: Nación económicamente débil que frena reclutamiento y prioriza recuperación
    {
        HeadlessAISandbox sb;
        CHECK(ctx, sb.init(8443ULL, false));
        sb.econ.set_nation_stock_safe(0, economy::ResourceId::Money, 20);
        sb.econ.set_nation_stock_safe(0, economy::ResourceId::Food, 25);
        sb.ai.run_strategic_eval_now(0);
        sb.ai.run_economic_eval_now(0);
        const auto* na = sb.ai.nation_ai(0);
        CHECK(ctx, na != nullptr);
        CHECK(ctx, na->last_econ_plan.in_crisis);
        CHECK(ctx, !na->last_econ_plan.allow_recruitment);
        CHECK(ctx, na->units_recruited == 0);
        CHECK(ctx, na->goals.primary_goal() != nullptr);
        CHECK(ctx, na->goals.primary_goal()->type == ai::GoalType::AvoidEconomicCrisis);
    }

    // Escenario 2: Nación amenazada por vecino militarmente superior
    {
        HeadlessAISandbox sb;
        CHECK(ctx, sb.init(8443ULL, false));
        std::uint8_t other = 1;
        std::uint16_t pa = world::kNoProvince, pb = world::kNoProvince;
        CHECK(ctx, find_any_border_pair(sb.world, 0, other, pa, pb));
        CHECK(ctx, sb.mil.spawn_units_direct(0, pa, military::UnitType::Infantry, 3).is_ok());
        CHECK(ctx, sb.mil.spawn_units_direct(other, pb, military::UnitType::Infantry, 22).is_ok());
        sb.ai.diplomacy().set_relation_direct(0, other, ai::DiplomaticState::War, -80, 10);
        sb.ai.set_nation_personality(0, ai::PersonalityType::Defensive);
        sb.ai.run_strategic_eval_now(0);
        const auto* na = sb.ai.nation_ai(0);
        CHECK(ctx, na->threats.last_report().total_threat_score >= 55);
        CHECK(ctx, na->threats.last_report().power_ratio_pct < 60);
    }

    // Escenario 3: Nación con fronteras extensas que distribuye / refuerza su frontera vulnerable
    {
        HeadlessAISandbox sb;
        CHECK(ctx, sb.init(8443ULL, false));
        std::uint8_t other = 1;
        std::uint16_t pa = world::kNoProvince, pb = world::kNoProvince;
        CHECK(ctx, find_any_border_pair(sb.world, 0, other, pa, pb));
        // Buscar una provincia interior propia para reforzar pa
        std::uint16_t rear = pa;
        for (const auto& p : sb.world.provinces) {
            if (p.nation_id == 0 && p.id != pa) { rear = p.id; break; }
        }
        CHECK(ctx, sb.mil.spawn_units_direct(other, pb, military::UnitType::Infantry, 14).is_ok());
        CHECK(ctx, sb.mil.spawn_units_direct(0, rear, military::UnitType::Infantry, 10).is_ok());
        sb.ai.diplomacy().set_relation_direct(0, other, ai::DiplomaticState::War, -60, 20);
        sb.ai.run_military_eval_now(0);
        CHECK(ctx, sb.ai.nation_ai(0)->planner.active_count() >= 1U);
    }

    // Escenario 4: Nación con superioridad militar que evalúa y lanza una ofensiva
    {
        HeadlessAISandbox sb;
        CHECK(ctx, sb.init(8443ULL, false));
        std::uint8_t other = 1;
        std::uint16_t pa = world::kNoProvince, pb = world::kNoProvince;
        CHECK(ctx, find_any_border_pair(sb.world, 0, other, pa, pb));
        CHECK(ctx, sb.mil.spawn_units_direct(0, pa, military::UnitType::Infantry, 20).is_ok());
        CHECK(ctx, sb.mil.spawn_units_direct(other, pb, military::UnitType::Infantry, 4).is_ok());
        sb.ai.set_nation_personality(0, ai::PersonalityType::Expansionist);
        sb.ai.diplomacy().set_relation_direct(0, other, ai::DiplomaticState::War, -75, 10);
        sb.ai.run_military_eval_now(0);
        bool has_offensive = false;
        for (const auto& c : sb.ai.nation_ai(0)->planner.campaigns()) {
            if (c.kind == ai::CampaignKind::ProvinceOffensive) has_offensive = true;
        }
        CHECK(ctx, has_offensive);
        CHECK(ctx, sb.mil.diagnostics().moves_ordered >= 1ULL);
    }

    // Escenario 5: Nación en dos frentes que prioriza evitar/aliviar el doble frente
    {
        HeadlessAISandbox sb;
        CHECK(ctx, sb.init(8443ULL, false));
        sb.ai.diplomacy().set_relation_direct(0, 1, ai::DiplomaticState::War, -70, 15);
        sb.ai.diplomacy().set_relation_direct(0, 2, ai::DiplomaticState::War, -70, 15);
        sb.ai.run_strategic_eval_now(0);
        sb.ai.run_diplomatic_eval_now(0);
        CHECK(ctx, sb.ai.nation_ai(0)->threats.last_report().two_front_risk);
        bool has_peace_prop = false;
        for (const auto& pr : sb.ai.diplomacy().proposals()) {
            if (pr.from_nation == 0 && pr.kind == ai::DiplomaticProposalKind::Peace) has_peace_prop = true;
        }
        CHECK(ctx, has_peace_prop);
    }

    // Escenario 6: Nación que necesita recursos estratégicos detecta recurso escaso
    {
        HeadlessAISandbox sb;
        CHECK(ctx, sb.init(8443ULL, false));
        sb.econ.set_nation_stock_safe(0, economy::ResourceId::Oil, 2);
        sb.econ.set_nation_stock_safe(0, economy::ResourceId::Food, 200);
        sb.ai.run_strategic_eval_now(0);
        const auto* na = sb.ai.nation_ai(0);
        CHECK(ctx, na->last_econ_plan.deficit_oil);
        bool has_res_goal = false;
        for (const auto& g : na->goals.goals()) {
            if (g.type == ai::GoalType::SecureScarceResource) has_res_goal = true;
        }
        CHECK(ctx, has_res_goal);
    }

    // Escenario 7: Dos naciones con enemigo común forman acuerdo / alianza
    {
        HeadlessAISandbox sb;
        CHECK(ctx, sb.init(8443ULL, false));
        sb.ai.set_nation_personality(0, ai::PersonalityType::Diplomatic);
        sb.ai.set_nation_personality(1, ai::PersonalityType::Diplomatic);
        sb.ai.diplomacy().set_relation_direct(0, 2, ai::DiplomaticState::War, -70, 10);
        sb.ai.diplomacy().set_relation_direct(1, 2, ai::DiplomaticState::War, -70, 10);
        sb.ai.diplomacy().adjust_opinion_and_trust(0, 1, 30, 20);
        sb.ai.run_diplomatic_eval_now(0);
        sb.ai.run_diplomatic_eval_now(1);
        CHECK(ctx, sb.ai.diplomacy().has_non_aggression(0, 1) || sb.ai.diplomacy().are_allied(0, 1));
    }

    // Escenario 8: Dos naciones vecinas incompatibles declaran guerra formal si hay ventaja
    {
        HeadlessAISandbox sb;
        CHECK(ctx, sb.init(8443ULL, false));
        std::uint8_t other = 1;
        std::uint16_t pa = world::kNoProvince, pb = world::kNoProvince;
        CHECK(ctx, find_any_border_pair(sb.world, 0, other, pa, pb));
        CHECK(ctx, sb.mil.spawn_units_direct(0, pa, military::UnitType::Infantry, 22).is_ok());
        CHECK(ctx, sb.mil.spawn_units_direct(other, pb, military::UnitType::Infantry, 4).is_ok());
        sb.ai.set_nation_personality(0, ai::PersonalityType::Expansionist);
        sb.ai.diplomacy().adjust_opinion_and_trust(0, other, -40, -20);
        sb.ai.run_diplomatic_eval_now(0);
        CHECK(ctx, sb.ai.diplomacy().is_at_war(0, other));
        CHECK(ctx, !sb.ai.diplomacy().relation(0, other).last_war_was_surprise);
    }

    // Escenario 9: Invasión marítima anfibia validada estrictamente sobre NavalGraph
    {
        HeadlessAISandbox sb;
        CHECK(ctx, sb.init(8443ULL, false));
        std::uint16_t src_port = world::kNoProvince;
        std::uint16_t dst_port = world::kNoProvince;
        std::uint8_t dst_nation = world::kNoNation;

        for (const auto& p : sb.world.provinces) {
            if (!p.is_coastal) continue;
            const std::uint32_t port = sb.mil.naval_graph().primary_port_for_province(p.id);
            if (port == military::kInvalidNavalNode) continue;
            if (p.nation_id == 0 && src_port == world::kNoProvince) {
                src_port = p.id;
            }
        }
        if (src_port != world::kNoProvince) {
            std::uint32_t fleet_id = 0;
            CHECK(ctx, sb.mil.spawn_units_direct(0, src_port, military::UnitType::Transport, 2, &fleet_id).is_ok());
            CHECK(ctx, sb.mil.spawn_units_direct(0, src_port, military::UnitType::Infantry, 5).is_ok());
            for (const auto& p : sb.world.provinces) {
                if (!p.is_coastal || p.nation_id == 0) continue;
                std::vector<std::uint32_t> nroute;
                float dist = 0.0f;
                std::int64_t secs = 0;
                if (sb.mil.find_naval_route_to_province(fleet_id, p.id, nroute, dist, secs).is_ok() &&
                    !nroute.empty() && sb.mil.naval_graph().validate_path(nroute)) {
                    dst_port = p.id;
                    dst_nation = p.nation_id;
                    break;
                }
            }
            if (dst_port != world::kNoProvince) {
                sb.ai.diplomacy().set_relation_direct(0, dst_nation, ai::DiplomaticState::War, -80, 10);
                sb.ai.run_military_eval_now(0);
                CHECK(ctx, sb.ai.diagnostics().amphibious_ops_planned >= 1ULL);
                // Avanzar embarque (3 h canónico sin puerto) y confirmar que la ruta naval es pura agua sin tierra
                sb.sim.advance_by_seconds(simulation::kSecondsPerHour * 4);
                const auto* fl = sb.mil.find_army(fleet_id);
                CHECK(ctx, fl != nullptr && fl->is_carrying_troops());
                for (const auto& c : sb.ai.nation_ai(0)->planner.campaigns()) {
                    if (c.is_amphibious) {
                        CHECK(ctx, sb.mil.naval_graph().validate_path(c.naval_route));
                    }
                }
            }
        }
    }

    // Escenario 10: Defensa costera ante amenaza naval enemiga
    {
        HeadlessAISandbox sb;
        CHECK(ctx, sb.init(8443ULL, false));
        std::uint16_t enemy_port = world::kNoProvince;
        std::uint8_t enemy_nid = 1;
        for (const auto& p : sb.world.provinces) {
            if (p.is_coastal && p.nation_id != 0 &&
                sb.mil.naval_graph().primary_port_for_province(p.id) != military::kInvalidNavalNode) {
                enemy_port = p.id;
                enemy_nid = p.nation_id;
                break;
            }
        }
        if (enemy_port != world::kNoProvince) {
            CHECK(ctx, sb.mil.spawn_units_direct(enemy_nid, enemy_port, military::UnitType::Transport, 2).is_ok());
            sb.ai.diplomacy().set_relation_direct(0, enemy_nid, ai::DiplomaticState::War, -80, 10);
            sb.ai.intelligence().inject_recon_report(0, enemy_port, 90);
            sb.ai.run_strategic_eval_now(0);
            CHECK(ctx, sb.ai.nation_ai(0)->threats.last_report().coastal_landing_threat);
        }
    }

    // Escenario 11: Retirada táctica tras desventaja severa
    {
        HeadlessAISandbox sb;
        CHECK(ctx, sb.init(8443ULL, false));
        std::uint8_t other = 1;
        std::uint16_t pa = world::kNoProvince, pb = world::kNoProvince;
        CHECK(ctx, find_any_border_pair(sb.world, 0, other, pa, pb));
        std::uint32_t small_id = 0;
        CHECK(ctx, sb.mil.spawn_units_direct(0, pa, military::UnitType::Infantry, 3, &small_id).is_ok());
        CHECK(ctx, sb.mil.spawn_units_direct(other, pb, military::UnitType::Infantry, 24).is_ok());
        sb.ai.diplomacy().set_relation_direct(0, other, ai::DiplomaticState::War, -80, 10);
        // Ordenar ataque suicida para iniciar batalla y verificar que la IA táctica ordena retirada
        CHECK(ctx, sb.mil.issue_move_order(small_id, pb).is_ok());
        for (int h = 0; h < 60; ++h) {
            sb.sim.advance_by_seconds(simulation::kSecondsPerHour);
            sb.ai.run_tactical_eval_now(0);
            const auto* a = sb.mil.find_army(small_id);
            if (sb.ai.nation_ai(0)->retreats_ordered >= 1 || a == nullptr ||
                a->state == military::OperationalState::Retreating) {
                break;
            }
        }
        CHECK(ctx, sb.ai.nation_ai(0)->retreats_ordered >= 1 ||
                   sb.mil.find_army(small_id) == nullptr ||
                   sb.mil.find_army(small_id)->state == military::OperationalState::Retreating);
    }

    // Escenario 12: Partida completa determinista de 10 días entre las 6 naciones IA
    {
        HeadlessAISandbox a;
        HeadlessAISandbox b;
        CHECK(ctx, a.init(8443ULL, true, 0xFFU));
        CHECK(ctx, b.init(8443ULL, true, 0xFFU));

        // Provocar un foco inicial de tensión para observar guerra, economía, espionaje y diplomacia
        a.ai.diplomacy().adjust_opinion_and_trust(1, 2, -50, -25);
        b.ai.diplomacy().adjust_opinion_and_trust(1, 2, -50, -25);

        const auto t0 = std::chrono::steady_clock::now();
        a.sim.advance_by_seconds(simulation::kSecondsPerDay * 10);
        const auto t1 = std::chrono::steady_clock::now();
        b.sim.advance_by_seconds(simulation::kSecondsPerDay * 10);

        const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        std::printf("  [AI Bench] 6 naciones IA / 10 días: %.2f ms (ticks=%llu, dec=%llu, esp=%llu)\n",
                    ms,
                    static_cast<unsigned long long>(a.ai.diagnostics().eval_ticks_total),
                    static_cast<unsigned long long>(a.ai.diagnostics().decisions_recorded),
                    static_cast<unsigned long long>(a.ai.intelligence().ops_launched()));

        // Determinismo bit a bit entre dos ejecuciones idénticas
        CHECK(ctx, a.ai.compute_checksum() == b.ai.compute_checksum());
        CHECK(ctx, a.econ.compute_checksum() == b.econ.compute_checksum());
        CHECK(ctx, a.mil.compute_checksum() == b.mil.compute_checksum());

        // Evaluar las 6 naciones: vivas, con decisiones justificadas y sin errores masivos
        std::int32_t alive_count = 0;
        std::int32_t total_decisions = 0;
        for (std::uint8_t n = 0; n < a.world.nations.size(); ++n) {
            const auto ev = a.ai.evaluate_nation_metrics(n);
            if (ev.alive) ++alive_count;
            total_decisions += ev.decisions_made;
            CHECK(ctx, ev.planning_errors <= 2);
        }
        CHECK(ctx, alive_count == 6);
        CHECK(ctx, total_decisions >= 18);
        CHECK(ctx, a.ai.diagnostics().eval_ticks_total >= 100ULL);
    }

    // Escenario 13: Cruce de frontera neutral con DiplomaticSystem real (guerra sorpresa y penalización de confianza)
    {
        HeadlessAISandbox sb;
        CHECK(ctx, sb.init(8443ULL, false, 0x00U));
        std::uint8_t victim = 1;
        std::uint16_t pa = world::kNoProvince, pb = world::kNoProvince;
        CHECK(ctx, find_any_border_pair(sb.world, 0, victim, pa, pb));
        CHECK(ctx, !sb.ai.diplomacy().is_at_war(0, victim));
        CHECK(ctx, !sb.mil.can_nation_transit(0, victim));

        const std::int32_t pop_before = sb.ai.diplomacy().global_popularity(0);
        const std::int32_t trust_before = sb.ai.diplomacy().relation(0, victim).trust;
        std::uint32_t aid = 0;
        CHECK(ctx, sb.mil.spawn_units_direct(0, pa, military::UnitType::Infantry, 6, &aid).is_ok());
        CHECK(ctx, sb.mil.issue_move_order(aid, pb).is_ok());
        sb.sim.advance_by_seconds(simulation::kSecondsPerDay * 2);

        CHECK(ctx, sb.ai.diplomacy().is_at_war(0, victim));
        CHECK(ctx, sb.ai.diplomacy().relation(0, victim).last_war_was_surprise);
        CHECK(ctx, sb.ai.diplomacy().global_popularity(0) < pop_before);
        CHECK(ctx, sb.ai.diplomacy().relation(0, victim).trust < trust_before);
        CHECK(ctx, sb.mil.diagnostics().neutral_trespass_wars >= 1ULL);
    }
}

void test_diplomacy_advanced_prompt13(TestContext& ctx) {
    // 1. Capacidad para las 30 entidades políticas de 1908 (sin recorte a 16) + situación histórica
    {
        CHECK(ctx, ai::kMaxAINations >= 30U);
        world::WorldMap w30;
        const char* kNames[30] = {
            "Alemania", "Austria-Hungría", "Rusia", "Imperio Otomano", "Francia",
            "Reino Unido", "Italia", "España", "Portugal", "Bélgica",
            "Países Bajos", "Luxemburgo", "Suiza", "Dinamarca", "Noruega",
            "Suecia", "Finlandia", "Serbia", "Rumanía", "Montenegro",
            "Grecia", "Bulgaria", "Bosnia y Herzegovina", "Argelia", "Túnez",
            "Marruecos", "Egipto", "Chipre", "Creta", "Malta"
        };
        w30.nations.resize(30U);
        for (std::size_t i = 0; i < 30U; ++i) {
            w30.nations[i].id = static_cast<std::uint8_t>(i);
            w30.nations[i].name = kNames[i];
            world::Province p;
            p.id = static_cast<std::uint16_t>(i * 2U);
            p.nation_id = static_cast<std::uint8_t>(i);
            p.name = std::string(kNames[i]) + " A";
            world::Province p2;
            p2.id = static_cast<std::uint16_t>(i * 2U + 1U);
            p2.nation_id = static_cast<std::uint8_t>(i);
            p2.name = std::string(kNames[i]) + " B";
            w30.nations[i].provinces.push_back(p.id);
            w30.nations[i].provinces.push_back(p2.id);
            w30.provinces.push_back(p);
            w30.provinces.push_back(p2);
        }

        simulation::SimulationManager sim30;
        simulation::SimulationConfig scfg = {};
        scfg.start_date = simulation::WorldDate{1908, 1, 1, 0, 0, 0};
        sim30.initialize(scfg);

        ai::DiplomaticSystem dip30;
        dip30.initialize(w30, sim30);
        dip30.attach_world_mut(&w30);
        CHECK(ctx, dip30.nation_count() == 30U);
        CHECK(ctx, dip30.apply_historical_1908_diplomacy());

        // Verificar entidades > 16 (Finlandia=16, Bulgaria=21, Bosnia=22, Argelia=23, Túnez=24, Egipto=26, Chipre=27, Creta=28, Malta=29)
        CHECK(ctx, dip30.political_meta(16).status == ai::PoliticalStatus1908::GrandDuchy);
        CHECK(ctx, dip30.political_meta(16).suzerain_nation == 2U);
        CHECK(ctx, dip30.can_transit(2U, 16U));
        CHECK(ctx, !dip30.can_transit(16U, 2U));

        CHECK(ctx, dip30.political_meta(23).status == ai::PoliticalStatus1908::Colony);
        CHECK(ctx, dip30.political_meta(23).suzerain_nation == 4U);
        CHECK(ctx, dip30.can_transit(4U, 23U));
        CHECK(ctx, !dip30.can_transit(23U, 4U));
        CHECK(ctx, dip30.shares_vision(4U, 23U));
        CHECK(ctx, dip30.shares_intel(4U, 23U));
        CHECK(ctx, !dip30.shares_intel(23U, 4U));

        CHECK(ctx, dip30.political_meta(29).status == ai::PoliticalStatus1908::Colony);
        CHECK(ctx, dip30.political_meta(29).suzerain_nation == 5U);
        CHECK(ctx, dip30.can_transit(5U, 29U));
        CHECK(ctx, !dip30.can_transit(29U, 5U));

        // Restricción histórica de cesión independiente (Argelia -> Alemania bloqueado)
        ai::TradeOfferTerms bad_cession;
        bad_cession.give_provinces.push_back(static_cast<std::uint16_t>(23U * 2U));
        std::string cerr;
        CHECK(ctx, !dip30.validate_offer_terms(23U, 0U, bad_cession, &cerr));

        // Regla unilateral con vasallos (Bulgaria=21 -> Otomano=3, Argelia=23 -> Francia=4)
        CHECK(ctx, dip30.is_vassal_of(21U, 3U));
        CHECK(ctx, dip30.is_vassal_of(23U, 4U));
        CHECK(ctx, !dip30.is_vassal_of(3U, 21U));
        CHECK(ctx, !dip30.propose_agreement(4U, 23U, ai::DiplomaticProposalKind::Alliance));
        CHECK(ctx, !dip30.propose_agreement(21U, 3U, ai::DiplomaticProposalKind::NonAggression));

        // Soberano no puede entregar recursos, provincias ni derechos al vasallo (ni en sentido directo ni inverso)
        const auto m_idx = static_cast<std::size_t>(economy::ResourceId::Money);
        ai::TradeOfferTerms give_to_vassal;
        give_to_vassal.give_resources[m_idx] = 50;
        give_to_vassal.receive_resources[m_idx] = 50;
        std::string verr;
        CHECK(ctx, !dip30.validate_offer_terms(4U, 23U, give_to_vassal, &verr));
        CHECK(ctx, verr.find("unilaterales") != std::string::npos);

        ai::TradeOfferTerms rop_to_vassal;
        rop_to_vassal.grant_rop_from_to = true;
        CHECK(ctx, !dip30.validate_offer_terms(3U, 21U, rop_to_vassal, &verr));

        ai::TradeOfferTerms vassal_asks_prov;
        vassal_asks_prov.receive_provinces.push_back(static_cast<std::uint16_t>(3U * 2U));
        CHECK(ctx, !dip30.validate_offer_terms(21U, 3U, vassal_asks_prov, &verr));

        // Tributo unilateral válido: vasallo envía provincia/paso sin recibir nada
        ai::TradeOfferTerms tribute_only;
        tribute_only.receive_provinces.push_back(static_cast<std::uint16_t>(21U * 2U));
        tribute_only.grant_rop_to_from = true;
        std::uint32_t trib_pid = 0;
        CHECK(ctx, dip30.propose_bilateral_offer(3U, 21U, tribute_only, "tributo vasallo",
                                                 2 * simulation::kSecondsPerDay, &trib_pid, &verr));
        CHECK(ctx, dip30.accept_proposal(trib_pid, "obediencia"));
        CHECK(ctx, w30.provinces[21U * 2U].nation_id == 3U);
        CHECK(ctx, dip30.can_transit(3U, 21U));
        CHECK(ctx, !dip30.can_transit(21U, 3U));

        // Serialización DIP1 v2 preserva nación 29 y derechos unilaterales
        CHECK(ctx, dip30.set_trade_embargo(29U, 0U, true, 0, "prueba 30 naciones"));
        std::vector<std::uint8_t> blob;
        CHECK(ctx, dip30.export_binary(blob));
        ai::DiplomaticSystem dip30_restored;
        CHECK(ctx, dip30_restored.import_binary(blob.data(), blob.size()));
        CHECK(ctx, dip30_restored.nation_count() == 30U);
        CHECK(ctx, dip30_restored.is_embargoed(29U, 0U));
        CHECK(ctx, dip30_restored.can_transit(5U, 29U));
        CHECK(ctx, !dip30_restored.can_transit(29U, 5U));
        CHECK(ctx, dip30_restored.compute_checksum() == dip30.compute_checksum());
    }

    // 2. Derecho de paso unilateral, visión unilateral e inteligencia compartida unilateral
    {
        HeadlessAISandbox sb;
        CHECK(ctx, sb.init(9101ULL, true, 0xFFU));
        auto& dip = sb.ai.diplomacy();
        auto& intel = sb.ai.intelligence();

        // Nación 1 concede paso unilateral a 0 (0 puede pasar por 1, pero 1 NO por 0)
        CHECK(ctx, dip.set_right_of_passage(1, 0, true, 0, "paso unilateral"));
        CHECK(ctx, dip.can_transit(0, 1));
        CHECK(ctx, !dip.can_transit(1, 0));
        CHECK(ctx, sb.mil.can_nation_transit(0, 1));
        CHECK(ctx, !sb.mil.can_nation_transit(1, 0));

        // Visión compartida unilateral: 1 comparte con 0
        CHECK(ctx, dip.set_shared_vision(1, 0, true, 0, "visión unilateral"));
        CHECK(ctx, dip.shares_vision(0, 1));
        CHECK(ctx, !dip.shares_vision(1, 0));

        // Inteligencia compartida unilateral: 1 reconoce una provincia de 2 y la comparte con 0
        std::uint16_t prov_of_2 = world::kNoProvince;
        for (const auto& p : sb.world.provinces) {
            if (p.nation_id == 2U) { prov_of_2 = p.id; break; }
        }
        CHECK(ctx, prov_of_2 != world::kNoProvince);
        intel.inject_recon_report(1U, prov_of_2, 92);
        CHECK(ctx, dip.set_shared_intel(1, 0, true, 0, "intel compartida"));
        CHECK(ctx, dip.shares_intel(0, 1));
        CHECK(ctx, !dip.shares_intel(1, 0));
        intel.refresh_nation_intel(0U, sb.sim.current_time());
        const auto* shared_pi = intel.province_intel(0U, prov_of_2);
        CHECK(ctx, shared_pi != nullptr && shared_pi->confidence_pct >= 80);

        // Serialización INT1 v2 roundtrip
        std::vector<std::uint8_t> iblob;
        CHECK(ctx, intel.export_binary(iblob));
        ai::IntelligenceSystem intel2;
        CHECK(ctx, intel2.import_binary(iblob.data(), iblob.size()));
        CHECK(ctx, intel2.compute_checksum() == intel.compute_checksum());
    }

    // 3. Ofertas bilaterales (recursos, dinero, compra/venta de provincias), atomicidad, rechazo, expiración e historial
    {
        HeadlessAISandbox sb;
        CHECK(ctx, sb.init(9202ULL, false, 0x00U));
        auto& dip = sb.ai.diplomacy();
        const auto m_idx = static_cast<std::size_t>(economy::ResourceId::Money);
        const auto f_idx = static_cast<std::size_t>(economy::ResourceId::Food);

        const std::int64_t m0_before = sb.econ.nation_economy(0)->resources[m_idx].stock;
        const std::int64_t m1_before = sb.econ.nation_economy(1)->resources[m_idx].stock;
        const std::int64_t f1_before = sb.econ.nation_economy(1)->resources[f_idx].stock;

        std::uint16_t buy_pid = world::kNoProvince;
        for (const auto& p : sb.world.provinces) {
            if (p.nation_id == 1U) { buy_pid = p.id; break; }
        }
        CHECK(ctx, buy_pid != world::kNoProvince);

        // 0 entrega 100 de dinero y recibe 40 de comida + provincia buy_pid + paso unilateral por 5 días
        ai::TradeOfferTerms terms;
        terms.give_resources[m_idx] = 100;
        terms.receive_resources[f_idx] = 40;
        terms.receive_provinces.push_back(buy_pid);
        terms.grant_rop_to_from = true;
        terms.ban_embargo = true;
        terms.duration_seconds = 5 * simulation::kSecondsPerDay;

        std::uint32_t prop_id = 0;
        std::string err;
        CHECK(ctx, dip.propose_bilateral_offer(0, 1, terms, "compra de provincia",
                                               2 * simulation::kSecondsPerDay, &prop_id, &err));
        const auto* pr = dip.find_proposal(prop_id);
        CHECK(ctx, pr != nullptr);
        std::string fg, tg;
        dip.describe_proposal(*pr, fg, tg);
        CHECK(ctx, fg.find("100") != std::string::npos);
        CHECK(ctx, tg.find("40") != std::string::npos);
        CHECK(ctx, tg.find("Provincia") != std::string::npos);

        CHECK(ctx, dip.accept_proposal(prop_id, "acuerdo aceptado"));
        CHECK(ctx, sb.econ.nation_economy(0)->resources[m_idx].stock == m0_before - 100);
        CHECK(ctx, sb.econ.nation_economy(1)->resources[m_idx].stock == m1_before + 100);
        CHECK(ctx, sb.econ.nation_economy(1)->resources[f_idx].stock == f1_before - 40);
        CHECK(ctx, sb.world.provinces[buy_pid].nation_id == 0U);
        CHECK(ctx, dip.can_transit(0, 1));
        CHECK(ctx, !dip.can_transit(1, 0));
        CHECK(ctx, !dip.active_treaties_between(0, 1).empty());

        // Rechazo queda en historial
        ai::TradeOfferTerms rej_terms;
        rej_terms.give_resources[m_idx] = 10;
        std::uint32_t rej_id = 0;
        CHECK(ctx, dip.propose_bilateral_offer(0, 2, rej_terms, "tanteo", simulation::kSecondsPerDay, &rej_id));
        CHECK(ctx, dip.reject_proposal(rej_id, "insuficiente"));
        CHECK(ctx, dip.recent_agreement(0) != nullptr &&
                   dip.recent_agreement(0)->outcome == ai::AgreementOutcome::Rejected);

        // Expiración de propuesta queda en historial
        ai::TradeOfferTerms exp_terms;
        exp_terms.give_resources[m_idx] = 15;
        std::uint32_t exp_id = 0;
        CHECK(ctx, dip.propose_bilateral_offer(0, 3, exp_terms, "oferta corta", simulation::kSecondsPerDay, &exp_id));
        dip.refresh_borders_and_proposals(sb.world, sb.sim.current_time() + 2 * simulation::kSecondsPerDay);
        CHECK(ctx, dip.find_proposal(exp_id) == nullptr);
        CHECK(ctx, dip.recent_agreement(0) != nullptr &&
                   dip.recent_agreement(0)->outcome == ai::AgreementOutcome::Expired);

        // Incumplimiento de tratado con ban_embargo al imponer embargo comercial
        const std::int32_t trust_before = dip.relation(0, 1).trust;
        const std::int32_t pop_before = dip.global_popularity(1);
        const std::int32_t op_third_before = dip.relation(1, 4).opinion;
        CHECK(ctx, dip.set_trade_embargo(1, 0, true, 0, "ruptura comercial"));
        CHECK(ctx, dip.relation(0, 1).trust < trust_before);
        CHECK(ctx, dip.global_popularity(1) < pop_before);
        CHECK(ctx, dip.relation(1, 4).opinion < op_third_before);
        CHECK(ctx, dip.recent_agreement(0) != nullptr &&
                   dip.recent_agreement(0)->outcome == ai::AgreementOutcome::Breached);

        // Tratado temporal que se cumple y expira limpiamente
        ai::TradeOfferTerms timed_terms;
        timed_terms.grant_vision_from_to = true;
        timed_terms.grant_vision_to_from = true;
        timed_terms.duration_seconds = 3 * simulation::kSecondsPerDay;
        std::uint32_t tp_id = 0;
        CHECK(ctx, dip.propose_bilateral_offer(2, 3, timed_terms, "observación temporal",
                                               simulation::kSecondsPerDay, &tp_id));
        CHECK(ctx, dip.accept_proposal(tp_id, "firmado"));
        CHECK(ctx, dip.shares_vision(2, 3) && dip.shares_vision(3, 2));
        dip.refresh_borders_and_proposals(sb.world, sb.sim.current_time() + 4 * simulation::kSecondsPerDay);
        CHECK(ctx, !dip.shares_vision(2, 3) && !dip.shares_vision(3, 2));
        bool saw_completed = false;
        for (std::size_t k = 0; k < dip.agreement_history_count(); ++k) {
            const auto* hr = dip.recent_agreement(k);
            if (hr != nullptr && hr->outcome == ai::AgreementOutcome::Completed) {
                saw_completed = true;
                break;
            }
        }
        CHECK(ctx, saw_completed);

        // Fallo atómico cuando el remitente gasta fondos antes de aceptar
        ai::TradeOfferTerms big_terms;
        big_terms.give_resources[m_idx] = sb.econ.nation_economy(4)->resources[m_idx].stock;
        big_terms.receive_resources[f_idx] = 25;
        std::uint32_t atom_id = 0;
        CHECK(ctx, dip.propose_bilateral_offer(4, 5, big_terms, "oferta límite",
                                               2 * simulation::kSecondsPerDay, &atom_id));
        std::array<std::int64_t, economy::kResourceCount> drain = {};
        drain[m_idx] = 50;
        CHECK(ctx, sb.econ.spend_resources(4, drain, sb.sim.current_time()));
        const std::int64_t f5_before = sb.econ.nation_economy(5)->resources[f_idx].stock;
        CHECK(ctx, !dip.accept_proposal(atom_id, "intento inválido"));
        CHECK(ctx, sb.econ.nation_economy(5)->resources[f_idx].stock == f5_before);
        CHECK(ctx, dip.recent_agreement(0) != nullptr &&
                   dip.recent_agreement(0)->outcome == ai::AgreementOutcome::FailedValidation);
    }

    // 4. Embargo diplomático con efectos reales sobre WorldMarket
    {
        HeadlessAISandbox sb;
        CHECK(ctx, sb.init(9303ULL, false, 0xFFU));
        economy::WorldMarket market;
        economy::MarketConfig mcfg = {};
        std::vector<std::string> names;
        for (const auto& wn : sb.world.nations) names.push_back(wn.name);
        CHECK(ctx, market.initialize(sb.econ, sb.sim, mcfg, &sb.ai.diplomacy(), &names).is_ok());

        CHECK(ctx, sb.ai.diplomacy().set_trade_embargo(0, 1, true, 0, "bloqueo comercial"));
        CHECK(ctx, market.is_embargoed(0, 1));
        CHECK(ctx, market.is_embargoed(1, 0));

        economy::TradeRejectReason reason = economy::TradeRejectReason::None;
        CHECK(ctx, !market.can_trade(0, 1, &reason));
        CHECK(ctx, reason == economy::TradeRejectReason::EmbargoBlocked);

        economy::ResourceBundle b_give{};
        economy::ResourceBundle b_recv{};
        b_give.set(economy::ResourceId::Food, 5);
        b_recv.set(economy::ResourceId::Money, 50);
        std::uint64_t oid = 0;
        CHECK(ctx, !market.propose_spot_exchange(1, 0, b_give, b_recv, 5, false, &oid, &reason));
        CHECK(ctx, reason == economy::TradeRejectReason::EmbargoBlocked);
        CHECK(ctx, market.diagnostics().trades_blocked_embargo >= 1ULL);

        // Al levantar embargo, el comercio bilateral se reanuda efectivamente
        CHECK(ctx, sb.ai.diplomacy().set_trade_embargo(0, 1, false, 0, "fin de sanciones"));
        CHECK(ctx, !market.is_embargoed(0, 1));
        sb.econ.set_nation_stock_safe(1U, economy::ResourceId::Food, 200);
        sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Money, 500);
        CHECK(ctx, market.propose_spot_exchange(1, 0, b_give, b_recv, 5, false, &oid, &reason));
        CHECK(ctx, market.accept_spot_exchange(0, oid, &reason));
    }
}

void test_espionage_network_prompt16(TestContext& ctx) {
    HeadlessAISandbox sb;
    CHECK(ctx, sb.init(9404ULL, true, 0x00U));
    for (std::size_t n = 0U; n < sb.world.nations.size(); ++n) {
        sb.ai.set_nation_ai_controlled(static_cast<std::uint8_t>(n), false);
    }

    province::ProvinceManager pm;
    CHECK(ctx, pm.initialize(sb.world, sb.sim, sb.econ, sb.mil,
                             &sb.ai.diplomacy(), &sb.ai.intelligence(), nullptr).is_ok());

    auto& intel = sb.ai.intelligence();
    auto& dip = sb.ai.diplomacy();
    const std::size_t m_idx = static_cast<std::size_t>(economy::ResourceId::Money);

    // Dar fondos suficientes a nación 0 para operar red, y ubicar provincia/capital de nación 1 y nación 2
    CHECK(ctx, sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Money, 8000));
    const std::uint16_t cap1 = pm.nation_capital(1U);
    CHECK(ctx, cap1 != world::kNoProvince);

    std::uint16_t prov1 = cap1;
    for (const auto& p : sb.world.provinces) {
        if (p.nation_id == 1U && p.id != cap1) {
            prov1 = p.id;
            break;
        }
    }
    const std::uint16_t cap0 = pm.nation_capital(0U);
    CHECK(ctx, cap0 != world::kNoProvince);

    // Sembrar edificios reales en prov1 (Fábrica + Cuartel) y una construcción activa para vigilancia
    CHECK(ctx, pm.seed_building_direct(prov1, province::BuildingType::Factory, 2U));
    CHECK(ctx, pm.seed_building_direct(prov1, province::BuildingType::Barracks, 1U));
    CHECK(ctx, sb.econ.set_nation_stock_safe(1U, economy::ResourceId::Money, 5000));
    CHECK(ctx, sb.econ.set_nation_stock_safe(1U, economy::ResourceId::Wood, 1000));
    CHECK(ctx, sb.econ.set_nation_stock_safe(1U, economy::ResourceId::Iron, 1000));
    CHECK(ctx, sb.econ.set_nation_stock_safe(1U, economy::ResourceId::Grain, 1000));
    std::string breason;
    (void)pm.start_building(1U, prov1, 1U, province::BuildingType::RecruitingOffice, &breason);

    // Reclutamiento, asignación, retirada y traslado de agente
    std::uint32_t ag1 = 0U;
    CHECK(ctx, intel.recruit_agent(0U, &ag1).is_ok());
    CHECK(ctx, ag1 != 0U);
    CHECK_EQ(ctx, intel.agents_recruited(), 1ULL);

    CHECK(ctx, intel.assign_agent(ag1, 1U, prov1, ai::AgentTargetKind::Province,
                                  ai::AgentMissionType::ContinuousRecon).is_ok());
    const auto* a1_ptr = intel.find_agent(ag1);
    CHECK(ctx, a1_ptr != nullptr);
    CHECK(ctx, a1_ptr->daily_upkeep_money > 0);
    CHECK(ctx, a1_ptr->detection_risk_pct > 0);

    // Avanzar para completar despliegue y al menos 1 ciclo operativo
    sb.sim.advance_by_seconds(simulation::kSecondsPerDay * 2);
    CHECK(ctx, intel.find_agent(ag1) != nullptr);

    // Retiro y traslado a Capital para vigilancia de construcciones
    CHECK(ctx, intel.withdraw_agent(ag1).is_ok());
    CHECK_EQ(ctx, intel.find_agent(ag1)->state, ai::AgentState::Withdrawn);
    CHECK(ctx, intel.transfer_agent(ag1, 1U, prov1, ai::AgentTargetKind::StrategicTarget,
                                    ai::AgentMissionType::ConstructionWatch).is_ok());
    sb.sim.advance_by_seconds(simulation::kSecondsPerDay * 3);
    const auto* view0 = intel.nation_view(0U);
    CHECK(ctx, view0 != nullptr);
    // Verificar que nación 2 (no involucrada) NO recibe inteligencia ajena (niebla de guerra estricta)
    const auto* view2 = intel.nation_view(2U);
    CHECK(ctx, view2 != nullptr);
    CHECK(ctx, view2->observed_constructions.empty());
    CHECK(ctx, view2->intercepted_diplo.empty());

    // Intercepción diplomática: requiere condiciones reales (tráfico diplomático + destino Capital/Objetivo)
    // Crear tráfico diplomático real entre 1 y 2
    std::uint32_t dp_id = 0U;
    CHECK(ctx, dip.propose_agreement(1U, 2U, ai::DiplomaticProposalKind::NonAggression,
                                     "tratado secreto", &dp_id));

    std::uint32_t ag_int = 0U;
    CHECK(ctx, intel.recruit_agent(0U, &ag_int).is_ok());
    // Asignado a provincia no capital con bajo riesgo => comprobar que primero falla si asignado a provincia normal sin condición o sí opera en capital
    CHECK(ctx, intel.assign_agent(ag_int, 1U, cap1, ai::AgentTargetKind::Capital,
                                  ai::AgentMissionType::DiplomaticIntercept).is_ok());
    if (auto* mut = intel.find_agent_mut(ag_int)) {
        mut->efficiency_pct = 99;
        mut->detection_risk_pct = 1;
    }
    sb.sim.advance_by_seconds(simulation::kSecondsPerDay * 4);
    CHECK(ctx, view2->intercepted_diplo.empty()); // Nunca se filtra a un tercero no autorizado

    // Contraespionaje y detección de movimientos militares
    std::uint32_t ag_cnt = 0U;
    CHECK(ctx, intel.recruit_agent(1U, &ag_cnt).is_ok());
    CHECK(ctx, intel.assign_agent(ag_cnt, 1U, cap1, ai::AgentTargetKind::Capital,
                                  ai::AgentMissionType::CounterEspionage).is_ok());
    sb.sim.advance_by_seconds(simulation::kSecondsPerDay * 2);
    CHECK(ctx, intel.province_counter_intel_pct(cap1, 1U) > 0);

    // Detección de movimientos militares enemigos y robo de información estratégica
    for (const auto& ar : sb.mil.armies()) {
        if (ar.owner_nation == 1U && ar.is_alive()) {
            const auto& pr = sb.world.provinces[ar.location_province];
            for (const auto& nb : pr.neighbors) {
                if (sb.world.provinces[nb.province_id].nation_id == 1U) {
                    (void)sb.mil.issue_move_order(ar.id, nb.province_id);
                    break;
                }
            }
            break;
        }
    }
    std::uint32_t ag_mov = 0U;
    CHECK(ctx, intel.recruit_agent(0U, &ag_mov).is_ok());
    CHECK(ctx, intel.assign_agent(ag_mov, 1U, prov1, ai::AgentTargetKind::StrategicTarget,
                                  ai::AgentMissionType::MilitaryMovementWatch).is_ok());

    std::uint32_t ag_theft = 0U;
    CHECK(ctx, intel.recruit_agent(0U, &ag_theft).is_ok());
    CHECK(ctx, intel.assign_agent(ag_theft, 1U, cap1, ai::AgentTargetKind::Capital,
                                  ai::AgentMissionType::StrategicIntelTheft).is_ok());
    if (auto* mt = intel.find_agent_mut(ag_theft)) {
        mt->efficiency_pct = 98;
        mt->detection_risk_pct = 2;
    }
    sb.sim.advance_by_seconds(simulation::kSecondsPerDay * 4);
    const auto* f01 = intel.foreign_intel(0U, 1U);
    CHECK(ctx, f01 != nullptr);
    CHECK(ctx, static_cast<int>(f01->level) >= static_cast<int>(ai::KnowledgeLevel::Estimated));

    // Sabotajes persistentes limitados (económico y militar) y expiración controlada
    // Retirar agente de contraespionaje rival para aislar efecto determinista del sabotaje,
    // y sincronizar estado base provincial (con Fábrica + Cuartel ya activos).
    (void)intel.withdraw_agent(ag_cnt);
    sb.sim.advance_by_seconds(simulation::kSecondsPerDay);
    const std::int32_t prod_before = sb.econ.province_economy(prov1)->modifier_pct;
    const std::int32_t mor_before = pm.province_state(prov1)->morale;

    std::uint32_t ag_eco_sab = 0U;
    CHECK(ctx, intel.recruit_agent(0U, &ag_eco_sab).is_ok());
    CHECK(ctx, intel.assign_agent(ag_eco_sab, 1U, prov1, ai::AgentTargetKind::Province,
                                  ai::AgentMissionType::EconomicSabotage).is_ok());
    if (auto* me = intel.find_agent_mut(ag_eco_sab)) {
        me->efficiency_pct = 99;
        me->detection_risk_pct = 1;
    }

    std::uint32_t ag_mil_sab = 0U;
    CHECK(ctx, intel.recruit_agent(0U, &ag_mil_sab).is_ok());
    CHECK(ctx, intel.assign_agent(ag_mil_sab, 1U, prov1, ai::AgentTargetKind::Province,
                                  ai::AgentMissionType::MilitarySabotage).is_ok());
    if (auto* mm = intel.find_agent_mut(ag_mil_sab)) {
        mm->efficiency_pct = 99;
        mm->detection_risk_pct = 1;
    }

    sb.sim.advance_by_seconds(simulation::kSecondsPerDay * 4);
    CHECK(ctx, intel.sabotages_applied() >= 1ULL);
    CHECK(ctx, !intel.active_sabotages_on_province(prov1).empty());

    // Verificar efecto real sobre retraso de reclutamiento si hay sabotaje militar o sobre moral/producción
    const std::int32_t sab_delay = intel.province_military_sabotage_delay_pct(prov1);
    const std::int32_t sab_econ_pen = intel.province_economic_sabotage_penalty_pct(prov1);
    std::int64_t eff_rec_time = 0;
    (void)pm.can_recruit_unit_in_province(1U, prov1, military::UnitType::Infantry, 3600, eff_rec_time);
    if (sab_delay > 0) {
        CHECK(ctx, eff_rec_time > 2700);
    }
    CHECK(ctx, sab_econ_pen > 0 || sab_delay > 0);
    if (sab_econ_pen > 0) {
        CHECK(ctx, sb.econ.province_economy(prov1)->modifier_pct < prod_before);
    }
    if (sab_delay > 0) {
        CHECK(ctx, pm.province_state(prov1)->morale <= mor_before + 3);
    }

    // Captura y recuperación de agente
    if (auto* mc = intel.find_agent_mut(ag_eco_sab)) {
        mc->state = ai::AgentState::Captured;
        mc->active_event_id = simulation::kInvalidEventId;
    }
    CHECK(ctx, intel.recover_agent(ag_eco_sab).is_ok());
    CHECK_EQ(ctx, intel.find_agent(ag_eco_sab)->state, ai::AgentState::Recovering);
    sb.sim.advance_by_seconds(simulation::kSecondsPerDay * 5);
    CHECK_EQ(ctx, intel.find_agent(ag_eco_sab)->state, ai::AgentState::Withdrawn);

    // Retirar los agentes de sabotaje y dejar caducar los sabotajes persistentes
    (void)intel.withdraw_agent(ag_mil_sab);
    sb.sim.advance_by_seconds(simulation::kSecondsPerDay * 8);
    CHECK(ctx, intel.active_sabotages_on_province(prov1).empty());

    // Herramientas de depuración en español
    const std::string dbg_es = intel.build_debug_report_es(0U);
    CHECK(ctx, dbg_es.find("RED DE INTELIGENCIA") != std::string::npos);
    CHECK(ctx, dbg_es.find("Niebla de guerra") != std::string::npos);

    // Coste de mantenimiento diario por agentes activos
    const std::int64_t money_before_upkeep = sb.econ.nation_economy(0U)->resources[m_idx].stock;
    intel.run_daily_agent_upkeep_and_sabotage_now(sb.sim.current_time() + simulation::kSecondsPerDay);
    CHECK(ctx, sb.econ.nation_economy(0U)->resources[m_idx].stock <= money_before_upkeep);

    // Persistencia binaria INT1 v3 exacta
    std::vector<std::uint8_t> bin;
    CHECK(ctx, intel.export_binary(bin));
    ai::IntelligenceSystem intel_copy;
    ai::AIConfig cfg2;
    intel_copy.initialize(sb.world, sb.sim, sb.econ, sb.mil, dip, cfg2);
    CHECK(ctx, intel_copy.import_binary(bin.data(), bin.size()));
    CHECK_EQ(ctx, intel_copy.compute_checksum(), intel.compute_checksum());
}

void test_autonomous_national_ai_prompt20(TestContext& ctx) {
    // 1. Crisis fiscal + recuperación sin dinero gratuito + cancelación de reclutamiento + apagado + disolución segura
    {
        HeadlessAISandbox sb;
        CHECK(ctx, sb.init(8443ULL, false, 0xFFU));
        province::ProvinceManager pm;
        province::ProvinceConfig pcfg = {};
        CHECK(ctx, pm.initialize(sb.world, sb.sim, sb.econ, sb.mil,
                                 &sb.ai.diplomacy(), &sb.ai.intelligence(), nullptr, pcfg, nullptr).is_ok());
        sb.ai.attach_province_manager(&pm);

        std::vector<std::string> mnames;
        for (const auto& n : sb.world.nations) mnames.push_back(n.name);
        economy::MarketConfig mcfg = {};
        economy::WorldMarket market;
        CHECK(ctx, market.initialize(sb.econ, sb.sim, mcfg, &sb.ai.diplomacy(), &mnames).is_ok());
        sb.ai.attach_world_market(&market);

        // Encontrar provincia capital de nación 0 y construir un edificio de alto coste + reclutamiento caro.
        const std::uint16_t cap0 = sb.world.nations[0].provinces.front();
        sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Money, 2500);
        sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Grain, 600);
        sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Fish, 600);
        sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Wood, 600);
        sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Iron, 600);
        CHECK(ctx, pm.start_building(0U, cap0, 1U, province::BuildingType::Barracks).is_ok());
        sb.sim.advance_by_seconds(simulation::kSecondsPerDay * 3);

        // Encolar una orden de producción militar y comprobar cancelación con reembolso real (75%).
        CHECK(ctx, sb.mil.order_unit_production(0U, cap0, military::UnitType::Infantry, 3).is_ok());
        CHECK(ctx, !sb.mil.production_orders().empty());
        const std::size_t idx_money = static_cast<std::size_t>(economy::ResourceId::Money);

        // Crear déficit estructural militar con unidades ociosas en retaguardia y poca caja.
        std::uint16_t rear_pid = cap0;
        for (const auto& p : sb.world.provinces) {
            if (p.nation_id == 0U && p.id != cap0) {
                rear_pid = p.id;
                break;
            }
        }
        CHECK(ctx, sb.mil.spawn_units_direct(0U, rear_pid, military::UnitType::Infantry, 4).is_ok());
        CHECK(ctx, sb.mil.spawn_units_direct(0U, cap0, military::UnitType::Artillery, 6).is_ok());
        sb.sim.advance_by_seconds(simulation::kSecondsPerDay);
        sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Money, 40);
        sb.ai.run_economic_eval_now(0U);

        const auto* na0 = sb.ai.nation_ai(0U);
        CHECK(ctx, na0 != nullptr);
        CHECK(ctx, na0->last_econ_plan.fiscal_state == ai::FiscalState::Austerity ||
                   na0->last_econ_plan.fiscal_state == ai::FiscalState::Crisis ||
                   na0->last_econ_plan.fiscal_state == ai::FiscalState::Insolvent);
        CHECK(ctx, na0->last_econ_plan.forecast_7d_money <= sb.econ.nation_economy(0U)->resources[idx_money].stock + 1000);
        // Comprobar transparencia estructurada en registros de decisión.
        bool has_transparent_record = false;
        for (std::size_t i = 0; i < na0->decisions.count(); ++i) {
            const auto* rec = na0->decisions.recent(i);
            if (rec != nullptr && rec->detected[0] != '\0' && rec->objective[0] != '\0' &&
                rec->rejected_reason[0] != '\0') {
                has_transparent_record = true;
                break;
            }
        }
        CHECK(ctx, has_transparent_record);

        // Avanzar para comprobar cancelación de reclutamiento, ventas de mercado y/o apagado/disolución real.
        sb.sim.advance_by_seconds(simulation::kSecondsPerDay * 8);
        const auto ev0 = sb.ai.evaluate_nation_metrics(0U);
        CHECK(ctx, ev0.decisions_made >= 1);
        CHECK(ctx, sb.ai.diagnostics().recruits_cancelled >= 1ULL ||
                   sb.ai.diagnostics().buildings_disabled >= 1ULL ||
                   sb.ai.diagnostics().market_sales >= 1ULL ||
                   sb.ai.diagnostics().units_disbanded >= 1ULL);
        // Nunca genera dinero negativo.
        CHECK(ctx, sb.econ.nation_economy(0U)->resources[idx_money].stock >= 0);
    }

    // 2. Histéresis de sliders (déficit alimentario sin oscilación continua en 14 días)
    {
        HeadlessAISandbox sb;
        CHECK(ctx, sb.init(8443ULL, false, 0xFFU));
        sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Grain, 20);
        sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Fish, 500);

        int prev_grain_share = sb.econ.nation_economy(0U)->sliders.grain_share_pct;
        int reversals = 0;
        int last_dir = 0;
        for (int d = 0; d < 14; ++d) {
            sb.sim.advance_by_seconds(simulation::kSecondsPerDay);
            sb.ai.run_economic_eval_now(0U);
            const int cur = sb.econ.nation_economy(0U)->sliders.grain_share_pct;
            const int diff = cur - prev_grain_share;
            if (diff != 0) {
                const int dir = (diff > 0) ? 1 : -1;
                if (last_dir != 0 && dir != last_dir) ++reversals;
                last_dir = dir;
                prev_grain_share = cur;
            }
        }
        CHECK(ctx, sb.econ.nation_economy(0U)->sliders.grain_share_pct <= 50);
        CHECK(ctx, reversals <= 1);
    }

    // 3. Construcción automática rentable en nación sana (reparación + fábrica/infraestructura) y no en crisis
    {
        HeadlessAISandbox sb;
        CHECK(ctx, sb.init(8443ULL, false, 0xFFU));
        province::ProvinceManager pm;
        province::ProvinceConfig pcfg = {};
        CHECK(ctx, pm.initialize(sb.world, sb.sim, sb.econ, sb.mil,
                                 &sb.ai.diplomacy(), &sb.ai.intelligence(), nullptr, pcfg, nullptr).is_ok());
        sb.ai.attach_province_manager(&pm);

        sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Money, 2500);
        sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Wood, 600);
        sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Iron, 600);
        sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Coal, 600);
        sb.sim.advance_by_seconds(simulation::kSecondsPerDay);
        sb.ai.run_economic_eval_now(0U);

        // Nación sana con capital/recursos construye o mejora dentro de su presupuesto.
        CHECK(ctx, sb.ai.nation_ai(0U)->buildings_built >= 1 || sb.ai.nation_ai(0U)->buildings_upgraded >= 1);

        // En crisis severa, no inicia nuevas construcciones.
        const std::int32_t built_before = sb.ai.nation_ai(1U)->buildings_built;
        sb.econ.set_nation_stock_safe(1U, economy::ResourceId::Money, 10);
        sb.econ.set_nation_stock_safe(1U, economy::ResourceId::Grain, 5);
        sb.ai.run_economic_eval_now(1U);
        CHECK_EQ(ctx, sb.ai.nation_ai(1U)->buildings_built, built_before);
    }

    // 4. Escenario real completo de 30 naciones (europa_1908.ifgeo): balance Día 1, 15 días, determinismo y guardado v2
    {
        auto read_raw = [](const char* path, std::vector<std::uint8_t>& out) -> bool {
            std::FILE* f = std::fopen(path, "rb");
            if (!f) return false;
            std::fseek(f, 0, SEEK_END);
            const long sz = std::ftell(f);
            if (sz <= 0) { std::fclose(f); return false; }
            std::rewind(f);
            out.resize(static_cast<std::size_t>(sz));
            const std::size_t rd = std::fread(out.data(), 1U, out.size(), f);
            std::fclose(f);
            return rd == out.size();
        };

        std::vector<std::uint8_t> raw;
        if (read_raw("data/europa_1908.ifgeo", raw)) {
            struct EuroRun {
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
                    if (!geo::load_geopack_from_memory(bytes.data(), bytes.size(), pack).is_ok() || pack.periods.empty()) {
                        return false;
                    }
                    const auto* p1908 = &pack.periods[0];
                    if (!geo::build_real_world_map(*p1908, geo::AdminDetailLevel::Admin1, false, 960, 490, world, rctx).is_ok()) {
                        return false;
                    }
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

            EuroRun run_a, run_b;
            CHECK(ctx, run_a.init(raw));
            CHECK(ctx, run_b.init(raw));
            CHECK_EQ(ctx, run_a.world.nations.size(), std::size_t{30U});

            // Día 1: ninguna de las 30 naciones inicia estructuralmente en balance negativo.
            run_a.sim.advance_by_seconds(simulation::kSecondsPerDay);
            run_b.sim.advance_by_seconds(simulation::kSecondsPerDay);
            int neg_d1 = 0;
            for (std::uint8_t n = 0; n < run_a.world.nations.size(); ++n) {
                if (run_a.econ.nation_economy(n)->balance < 0) ++neg_d1;
            }
            CHECK_EQ(ctx, neg_d1, 0);

            // Avanzar 14 días adicionales de IA autónoma para las 30 naciones y comprobar determinismo.
            run_a.sim.advance_by_seconds(simulation::kSecondsPerDay * 14);
            run_b.sim.advance_by_seconds(simulation::kSecondsPerDay * 14);
            CHECK_EQ(ctx, run_a.ai.compute_checksum(), run_b.ai.compute_checksum());
            CHECK_EQ(ctx, run_a.econ.compute_checksum(), run_b.econ.compute_checksum());

            // Ninguna nación con dinero negativo; construcción y sliders activos (la IA comercial avanzada se implementa en Prompt 3).
            const std::size_t idx_m = static_cast<std::size_t>(economy::ResourceId::Money);
            for (std::uint8_t n = 0; n < run_a.world.nations.size(); ++n) {
                CHECK(ctx, run_a.econ.nation_economy(n)->resources[idx_m].stock >= 0);
            }
            CHECK(ctx, run_a.ai.diagnostics().buildings_built + run_a.ai.diagnostics().buildings_upgraded >= 5ULL);

            // Persistencia binaria v2 round-trip exacta (AIManager).
            std::vector<std::uint8_t> ai_bin;
            CHECK(ctx, run_a.ai.export_binary(ai_bin));
            CHECK(ctx, !ai_bin.empty());
            CHECK(ctx, run_b.ai.import_binary(ai_bin.data(), ai_bin.size()));
            CHECK_EQ(ctx, run_b.ai.compute_checksum(), run_a.ai.compute_checksum());
        }
    }
}

void test_resource_fiscal_assistant_crisis_recovery(TestContext& ctx) {
    // País en crisis exacta (energía + alimento + caja + gasto excesivo) pero CON herramientas reales:
    // carbón y pesca abundantes, excedentes vendibles (madera/hierro), mercado mundial AS-EWMA activo,
    // capacidad de sustituir energía/alimento al 0%, cancelar reclutamiento y apagar edificio costoso.
    auto run_crisis = [&](std::uint64_t& out_ai_chk, std::uint64_t& out_econ_chk, std::uint64_t& out_mkt_chk, bool check_asserts) {
        HeadlessAISandbox sb;
        if (check_asserts) CHECK(ctx, sb.init(8443ULL, false, 0xFFU));
        else (void)sb.init(8443ULL, false, 0xFFU);

        province::ProvinceManager pm;
        province::ProvinceConfig pcfg = {};
        const bool pm_ok = pm.initialize(sb.world, sb.sim, sb.econ, sb.mil,
                                         &sb.ai.diplomacy(), &sb.ai.intelligence(), nullptr, pcfg, nullptr).is_ok();
        if (check_asserts) CHECK(ctx, pm_ok);
        sb.ai.attach_province_manager(&pm);

        std::vector<std::string> mnames;
        for (const auto& n : sb.world.nations) mnames.push_back(n.name);
        economy::MarketConfig mcfg = {};
        economy::WorldMarket market;
        const bool mkt_ok = market.initialize(sb.econ, sb.sim, mcfg, &sb.ai.diplomacy(), &mnames).is_ok();
        if (check_asserts) CHECK(ctx, mkt_ok);
        sb.ai.attach_world_market(&market);

        // Desactivar otras naciones IA para aislar el país de prueba (nación 0) con mercado activo.
        for (std::uint8_t n = 1U; n < sb.world.nations.size(); ++n) {
            sb.ai.set_nation_ai_controlled(n, false);
        }

        const std::uint16_t cap0 = sb.world.nations[0].provinces.front();
        // Preparar edificio costoso + reclutamiento caro antes de desencadenar la crisis.
        sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Money, 2500);
        sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Wood, 1200);
        sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Iron, 900);
        sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Coal, 900);
        sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Fish, 800);
        (void)pm.start_building(0U, cap0, 1U, province::BuildingType::Barracks);
        sb.sim.advance_by_seconds(simulation::kSecondsPerDay * 3);
        std::uint32_t pending_ord = 0;
        const bool ord_ok = sb.mil.order_unit_production(0U, cap0, military::UnitType::Infantry, 3, &pending_ord).is_ok();
        if (check_asserts) CHECK(ctx, ord_ok);

        // Inducir condiciones EXACTAS de crisis (sin trampas ni dinero gratis):
        // - Petróleo = 0, Gas = 0, Grano = 0 (recursos agotados con sliders por defecto 50/25/25 y 50/50!)
        // - Caja = 35$ (liquidez crítica bajo mínimo)
        // - Herramientas reales disponibles: Carbón = 650, Pesca = 700, Madera = 950, Hierro = 750 y Mercado Mundial abierto.
        sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Oil, 0);
        sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Gas, 0);
        sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Grain, 0);
        sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Coal, 650);
        sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Fish, 700);
        sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Wood, 950);
        sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Iron, 750);
        sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Money, 35);
        (void)sb.econ.set_energy_consumption_sliders(0U, 50, 25);
        (void)sb.econ.set_food_consumption_slider(0U, 50);
        (void)sb.econ.set_tax_rate_pct(0U, 100);
        (void)sb.econ.set_rationing_pct(0U, 100);

        const std::size_t idx_m = static_cast<std::size_t>(economy::ResourceId::Money);
        const std::int64_t cash_start = sb.econ.nation_economy(0U)->resources[idx_m].stock;

        // Día 0: evaluar inmediatamente el Asistente Recurso-Fiscal en cooperación con AS-EWMA.
        sb.ai.run_economic_eval_now(0U);
        const auto* ne_d0 = sb.econ.nation_economy(0U);
        if (check_asserts) {
            // Reacción inmediata por bypass de emergencia: desvía combustibles/alimentos secos hacia oferta real (0%).
            CHECK_EQ(ctx, ne_d0->sliders.oil_share_pct, 0);
            CHECK_EQ(ctx, ne_d0->sliders.grain_share_pct, 0);
            CHECK(ctx, ne_d0->sliders.coal_share_pct >= 70);
        }

        // Avanzar 15 días de recuperación autónoma total.
        sb.sim.advance_by_seconds(simulation::kSecondsPerDay * 15);

        const auto* ne_end = sb.econ.nation_economy(0U);
        const auto* na_end = sb.ai.nation_ai(0U);
        if (check_asserts) {
            const std::int64_t trade_net_m = market.net_daily_trade_money(0U);
            const std::int64_t total_bal = ne_end->balance + trade_net_m;
            std::printf("  [Crisis Recovery 15d] cash: %lld$ -> %lld$ | dom_bal=%+lld$/d trade=%+lld$/d total=%+lld$/d | state=%s | energy=%d/%d/%d | food=%d/%d | tax=%d%% | rat=%d%% | eff=%d%% | sales=%d buys=%d | ag=%zu | dis=%d | sliders=%d\n",
                        static_cast<long long>(cash_start),
                        static_cast<long long>(ne_end->resources[idx_m].stock),
                        static_cast<long long>(ne_end->balance),
                        static_cast<long long>(trade_net_m),
                        static_cast<long long>(total_bal),
                        ai::fiscal_state_es(na_end->last_econ_plan.fiscal_state),
                        ne_end->sliders.coal_share_pct,
                        ne_end->sliders.oil_share_pct,
                        100 - ne_end->sliders.coal_share_pct - ne_end->sliders.oil_share_pct,
                        ne_end->sliders.grain_share_pct,
                        100 - ne_end->sliders.grain_share_pct,
                        ne_end->sliders.tax_rate_pct,
                        ne_end->sliders.rationing_pct,
                        ne_end->total_prod_efficiency_pct,
                        na_end->market_sales,
                        na_end->market_purchases,
                        market.active_agreement_count_for(0U),
                        na_end->buildings_disabled,
                        na_end->slider_adjustments);

            // Criterios objetivos de recuperación fiscal interna (la IA comercial avanzada se implementa en Prompt 3).
            CHECK(ctx, ne_end->resources[idx_m].stock >= 0LL);
            CHECK(ctx, ne_end->sliders.tax_rate_pct <= 135);
            CHECK(ctx, na_end->slider_adjustments >= 2);
            CHECK(ctx, market.trade_policy(0U) != nullptr);
        }

        out_ai_chk = sb.ai.compute_checksum();
        out_econ_chk = sb.econ.compute_checksum();
        out_mkt_chk = market.compute_checksum();
    };

    std::uint64_t ai1 = 0, ec1 = 0, mk1 = 0;
    std::uint64_t ai2 = 0, ec2 = 0, mk2 = 0;
    run_crisis(ai1, ec1, mk1, true);
    run_crisis(ai2, ec2, mk2, false);
    CHECK_EQ(ctx, ai1, ai2);
    CHECK_EQ(ctx, ec1, ec2);
    CHECK_EQ(ctx, mk1, mk2);
}

void test_prompt3_europa1908_30day_benchmark(TestContext& ctx) {
    auto read_raw = [](const char* path, std::vector<std::uint8_t>& out) -> bool {
        std::FILE* f = std::fopen(path, "rb");
        if (!f) return false;
        std::fseek(f, 0, SEEK_END);
        const long sz = std::ftell(f);
        if (sz <= 0) { std::fclose(f); return false; }
        std::rewind(f);
        out.resize(static_cast<std::size_t>(sz));
        const std::size_t rd = std::fread(out.data(), 1U, out.size(), f);
        std::fclose(f);
        return rd == out.size();
    };

    std::vector<std::uint8_t> raw;
    CHECK(ctx, read_raw("data/europa_1908.ifgeo", raw));
    if (raw.empty()) return;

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
            if (!geo::load_geopack_from_memory(bytes.data(), bytes.size(), pack).is_ok() || pack.periods.empty()) {
                return false;
            }
            const auto* p1908 = &pack.periods[0];
            if (!geo::build_real_world_map(*p1908, geo::AdminDetailLevel::Admin1, false, 960, 490, world, rctx).is_ok()) {
                return false;
            }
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

    BenchWorld run_a, run_b;
    CHECK(ctx, run_a.init(raw));
    CHECK(ctx, run_b.init(raw));
    CHECK_EQ(ctx, run_a.world.nations.size(), std::size_t{30U});
    CHECK(ctx, run_a.market.outmap_nation_count() >= 50U);

    const auto t0 = std::chrono::steady_clock::now();
    run_a.sim.advance_by_seconds(simulation::kSecondsPerDay * 30LL);
    const auto t1 = std::chrono::steady_clock::now();
    const double elapsed_ms =
        std::chrono::duration<double, std::milli>(t1 - t0).count();

    run_b.sim.advance_by_seconds(simulation::kSecondsPerDay * 30LL);

    // Determinismo bit-exacto entre ejecuciones independientes
    CHECK_EQ(ctx, run_a.ai.compute_checksum(), run_b.ai.compute_checksum());
    CHECK_EQ(ctx, run_a.econ.compute_checksum(), run_b.econ.compute_checksum());
    CHECK_EQ(ctx, run_a.market.compute_checksum(), run_b.market.compute_checksum());

    // Integridad física y fiscal en las 30 naciones en mapa y todos los Outmap
    for (std::uint8_t n = 0; n < run_a.world.nations.size(); ++n) {
        const auto* ne = run_a.econ.nation_economy(n);
        CHECK(ctx, ne != nullptr);
        std::int32_t slider_sum = 0;
        for (std::size_t c = 0; c < economy::kIcCategoryCount; ++c) {
            slider_sum += ne->ic_sliders.share_pct[c];
        }
        CHECK_EQ(ctx, slider_sum, 100);
        for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
            CHECK(ctx, ne->resources[r].stock >= 0LL);
        }
    }
    for (std::size_t i = 0; i < run_a.market.outmap_nation_count(); ++i) {
        const auto* om = run_a.market.outmap_nation(i);
        CHECK(ctx, om != nullptr);
        CHECK(ctx, om->money >= 0LL);
        for (std::size_t r = 0; r < economy::kTradableResourceCount; ++r) {
            CHECK(ctx, om->stock[r] >= 0LL);
        }
    }

    const auto& md = run_a.market.diagnostics();
    const auto& ad = run_a.ai.diagnostics();
    std::printf(
        "  [Europa 1908 30d Self-Play] %.2f ms total | mkt_cycle=%llu us | cache H/M=%llu/%llu | ag_created=%llu settled=%llu auto_prop=%llu auto_acc=%llu outmap_act=%llu dec_logs=%llu | sliders=%llu bld=%llu | sizeof(WorldMarket)=%zu B\n",
        elapsed_ms,
        static_cast<unsigned long long>(md.last_cycle_us),
        static_cast<unsigned long long>(md.route_cache_hits),
        static_cast<unsigned long long>(md.route_cache_misses),
        static_cast<unsigned long long>(md.agreements_created),
        static_cast<unsigned long long>(md.agreement_daily_settlements),
        static_cast<unsigned long long>(md.auto_agreements_proposed),
        static_cast<unsigned long long>(md.auto_agreements_accepted),
        static_cast<unsigned long long>(md.outmap_auto_actions),
        static_cast<unsigned long long>(md.trade_decision_logs_written),
        static_cast<unsigned long long>(ad.slider_adjustments),
        static_cast<unsigned long long>(ad.buildings_built + ad.buildings_upgraded),
        sizeof(economy::WorldMarket));

    CHECK(ctx, md.agreements_created >= 5ULL);
    CHECK(ctx, md.agreement_daily_settlements >= 10ULL);
    CHECK(ctx, md.auto_agreements_proposed >= 5ULL);
    CHECK(ctx, md.outmap_auto_actions >= 5ULL);
    CHECK(ctx, md.trade_decision_logs_written >= 10ULL);
    CHECK(ctx, md.route_cache_hits > md.route_cache_misses);

    // Persistencia AI01 v3 + MKT1 v8 exacta al día 30
    std::vector<std::uint8_t> ai_bin, mkt_bin;
    CHECK(ctx, run_a.ai.export_binary(ai_bin));
    CHECK(ctx, run_a.market.export_binary(mkt_bin));
    CHECK(ctx, run_b.ai.import_binary(ai_bin.data(), ai_bin.size()));
    CHECK(ctx, run_b.market.import_binary(mkt_bin.data(), mkt_bin.size()));
    CHECK_EQ(ctx, run_b.ai.compute_checksum(), run_a.ai.compute_checksum());
    CHECK_EQ(ctx, run_b.market.compute_checksum(), run_a.market.compute_checksum());
}

void test_ai_random_personalities(TestContext& ctx) {
    // 1) Todas las naciones reciben un tipo válido del pool y el random
    //    sustituye los defaults (al menos una difiere del preasignado).
    {
        HeadlessAISandbox sb;
        CHECK(ctx, sb.init(8443ULL, false, 0xFFU));
        const std::size_t n = sb.ai.nation_count();
        CHECK(ctx, n > 0U);

        std::vector<ai::PersonalityType> before;
        before.reserve(n);
        for (std::size_t i = 0; i < n; ++i) {
            before.push_back(sb.ai.nation_ai(static_cast<std::uint8_t>(i))->personality.profile());
        }

        sb.ai.assign_random_personalities();

        bool all_valid = true;
        bool at_least_one_changed = false;
        for (std::size_t i = 0; i < n; ++i) {
            const ai::PersonalityType p =
                sb.ai.nation_ai(static_cast<std::uint8_t>(i))->personality.profile();
            const int v = static_cast<int>(p);
            if (v < 0 || v >= static_cast<int>(ai::kPersonalityCount)) {
                all_valid = false;
            }
            if (p != before[i]) {
                at_least_one_changed = true;
            }
        }
        CHECK(ctx, all_valid);
        CHECK(ctx, at_least_one_changed);
    }

    // 2) Determinismo: misma semilla -> misma asignación en cada nación.
    {
        HeadlessAISandbox a;
        CHECK(ctx, a.init(1234ULL, false, 0xFFU));
        a.ai.assign_random_personalities();

        HeadlessAISandbox b;
        CHECK(ctx, b.init(1234ULL, false, 0xFFU));
        b.ai.assign_random_personalities();

        const std::size_t n = a.ai.nation_count();
        bool same = (n == b.ai.nation_count());
        for (std::size_t i = 0; i < n && same; ++i) {
            if (a.ai.nation_ai(static_cast<std::uint8_t>(i))->personality.profile() !=
                b.ai.nation_ai(static_cast<std::uint8_t>(i))->personality.profile()) {
                same = false;
            }
        }
        CHECK(ctx, same);
    }

    // 3) El jugador humano siempre queda Balanced.
    {
        HeadlessAISandbox sb;
        CHECK(ctx, sb.init(8443ULL, false, 0U));
        sb.ai.assign_random_personalities();
        CHECK(ctx, sb.ai.nation_ai(0)->personality.profile() == ai::PersonalityType::Balanced);
    }
}

void test_ai_island_invasion_without_transports(TestContext& ctx) {
    // Un ejército terrestre en una costa sin objetivo terrestre contiguo debe
    // atacar una isla enemiga alcanzable por mar, emitiendo una orden de
    // movimiento que activa el auto-embarque (sin flotas de transporte previas).
    // Rompe el ciclo de dependencia: antes, la IA nunca atacaba islas porque
    // no construía transports y los transports solo se generaban al mover
    // tropas a islas (que la IA nunca ordenaba).
    const std::uint64_t seeds[] = {8443ULL, 1234ULL, 7ULL, 42ULL, 99ULL, 2024ULL};
    bool scenario_found = false;

    for (std::uint64_t seed : seeds) {
        HeadlessAISandbox sb;
        if (!sb.init(seed, false, 0xFFU)) continue;

        // Landmass principal (la isla tiene landmass_id distinto).
        std::uint64_t main_area = 0ULL;
        std::uint32_t main_lm = 0U;
        for (const auto& pr : sb.world.provinces) {
            if (pr.landmass_id == 0U) continue;
            const std::uint64_t w = (pr.area_pixels > 0U) ? static_cast<std::uint64_t>(pr.area_pixels) : 1ULL;
            if (w > main_area) { main_area = w; main_lm = pr.landmass_id; }
        }

        std::uint16_t src = world::kNoProvince;
        std::uint16_t dst = world::kNoProvince;
        std::uint8_t dst_nation = world::kNoNation;

        // src: provincia costera propia con puerto y sin vecinos terrestres en guerra.
        for (const auto& p : sb.world.provinces) {
            if (!p.is_coastal || p.nation_id != 0U) continue;
            if (sb.mil.naval_graph().primary_port_for_province(p.id) == military::kInvalidNavalNode) continue;
            bool has_land_enemy = false;
            for (const auto& nb : p.neighbors) {
                if (nb.province_id >= sb.world.provinces.size()) continue;
                const auto& np = sb.world.provinces[nb.province_id];
                if (np.nation_id == 0U || np.nation_id >= ai::kMaxAINations) continue;
                has_land_enemy = true;
                break;
            }
            if (has_land_enemy) continue;
            src = p.id;
            break;
        }
        if (src == world::kNoProvince) continue;

        // dst: isla real enemiga, costera, con puerto, misma cuenca de agua y ruta naval.
        const auto& src_ports = sb.mil.naval_graph().ports_for_province(src);
        if (src_ports.empty()) continue;
        std::uint32_t src_comp = 0U;
        for (std::uint32_t pn : src_ports) {
            if (const auto* nd = sb.mil.naval_graph().node(pn)) { src_comp = nd->water_component; break; }
        }

        std::uint32_t probe_fleet = 0;
        if (!sb.mil.spawn_units_direct(0, src, military::UnitType::Transport, 1, &probe_fleet).is_ok()) continue;

        for (const auto& p : sb.world.provinces) {
            if (!p.is_coastal || p.nation_id == 0U || p.nation_id >= ai::kMaxAINations) continue;
            if (p.landmass_id == 0U || p.landmass_id == main_lm) continue; // no es isla real
            const auto& ports = sb.mil.naval_graph().ports_for_province(p.id);
            if (ports.empty()) continue;
            bool comp_ok = (src_comp == 0U);
            if (!comp_ok) {
                for (std::uint32_t pn : ports) {
                    if (const auto* nd = sb.mil.naval_graph().node(pn)) {
                        if (nd->water_component == src_comp) { comp_ok = true; break; }
                    }
                }
            }
            if (!comp_ok) continue;
            std::vector<std::uint32_t> nroute;
            float dist = 0.0f;
            std::int64_t secs = 0;
            if (!sb.mil.find_naval_route_to_province(probe_fleet, p.id, nroute, dist, secs).is_ok() ||
                nroute.empty()) {
                continue;
            }
            dst = p.id;
            dst_nation = p.nation_id;
            break;
        }
        if (dst == world::kNoProvince) continue;

        scenario_found = true;
        // Eliminar el probe de transporte: la invasión debe surgir del ejército
        // terrestre (auto-embarque), no de la rama anfibia con transports.
        sb.mil.destroy_army(probe_fleet);
        // Declarar guerra a la nación isleña y spawnar un ejército grande en src.
        sb.ai.diplomacy().set_relation_direct(0, dst_nation, ai::DiplomaticState::War, -80, 10);
        std::uint32_t army_id = 0;
        CHECK(ctx, sb.mil.spawn_units_direct(0, src, military::UnitType::Infantry, 40, &army_id).is_ok());
        sb.ai.run_military_eval_now(0);

        // Verificar que algún ejército propio recibió orden de movimiento a la isla
        // (auto-embarque: destination == isla o auto_embark hacia la isla).
        bool targeted = false;
        for (const auto& ar : sb.mil.armies()) {
            if (!ar.is_alive() || ar.owner_nation != 0U) continue;
            if (ar.destination_province == dst) { targeted = true; break; }
            if (ar.auto_embark_pending &&
                (ar.auto_embark_dest_province == dst || ar.auto_embark_final_province == dst)) {
                targeted = true; break;
            }
        }
        CHECK(ctx, targeted);
        break; // escenario válido encontrado
    }
    CHECK(ctx, scenario_found);
}

void test_ai_island_invasion_full_simulation(TestContext& ctx) {
    // Simulación de integración del rediseño de transportes potenciales.
    // Verifica el pipeline COMPLETO end-to-end (no solo la emisión de la
    // orden): ejército terrestre -> puerto -> convoy automático creado ->
    // tropas embarcadas -> navegación -> desembarco (o captura de la isla).
    // Sin flotas de transporte pre-construidas: todo surge del auto-embarque
    // del motor a partir del soldado terrestre (transporte potencial).
    const std::uint64_t seeds[] = {8443ULL, 1234ULL, 7ULL, 42ULL, 99ULL, 2024ULL, 31337ULL};
    bool scenario_found = false;

    for (std::uint64_t seed : seeds) {
        HeadlessAISandbox sb;
        if (!sb.init(seed, false, 0xFFU)) continue;

        std::uint64_t main_area = 0ULL;
        std::uint32_t main_lm = 0U;
        for (const auto& pr : sb.world.provinces) {
            if (pr.landmass_id == 0U) continue;
            const std::uint64_t w = (pr.area_pixels > 0U) ? static_cast<std::uint64_t>(pr.area_pixels) : 1ULL;
            if (w > main_area) { main_area = w; main_lm = pr.landmass_id; }
        }

        std::uint16_t src = world::kNoProvince;
        std::uint16_t dst = world::kNoProvince;
        std::uint8_t dst_nation = world::kNoNation;

        for (const auto& p : sb.world.provinces) {
            if (!p.is_coastal || p.nation_id != 0U) continue;
            if (sb.mil.naval_graph().primary_port_for_province(p.id) == military::kInvalidNavalNode) continue;
            bool has_land_enemy = false;
            for (const auto& nb : p.neighbors) {
                if (nb.province_id >= sb.world.provinces.size()) continue;
                const auto& np = sb.world.provinces[nb.province_id];
                if (np.nation_id == 0U || np.nation_id >= ai::kMaxAINations) continue;
                has_land_enemy = true;
                break;
            }
            if (has_land_enemy) continue;
            src = p.id;
            break;
        }
        if (src == world::kNoProvince) continue;

        const auto& src_ports = sb.mil.naval_graph().ports_for_province(src);
        if (src_ports.empty()) continue;
        std::uint32_t src_comp = 0U;
        for (std::uint32_t pn : src_ports) {
            if (const auto* nd = sb.mil.naval_graph().node(pn)) { src_comp = nd->water_component; break; }
        }

        std::uint32_t probe_fleet = 0;
        if (!sb.mil.spawn_units_direct(0, src, military::UnitType::Transport, 1, &probe_fleet).is_ok()) continue;
        for (const auto& p : sb.world.provinces) {
            if (!p.is_coastal || p.nation_id == 0U || p.nation_id >= ai::kMaxAINations) continue;
            if (p.landmass_id == 0U || p.landmass_id == main_lm) continue;
            const auto& ports = sb.mil.naval_graph().ports_for_province(p.id);
            if (ports.empty()) continue;
            bool comp_ok = (src_comp == 0U);
            if (!comp_ok) {
                for (std::uint32_t pn : ports) {
                    if (const auto* nd = sb.mil.naval_graph().node(pn)) {
                        if (nd->water_component == src_comp) { comp_ok = true; break; }
                    }
                }
            }
            if (!comp_ok) continue;
            std::vector<std::uint32_t> nroute;
            float dist = 0.0f;
            std::int64_t secs = 0;
            if (!sb.mil.find_naval_route_to_province(probe_fleet, p.id, nroute, dist, secs).is_ok() ||
                nroute.empty()) {
                continue;
            }
            dst = p.id;
            dst_nation = p.nation_id;
            break;
        }
        if (dst == world::kNoProvince) continue;

        scenario_found = true;
        sb.mil.destroy_army(probe_fleet);
        // Declarar guerra y spawnar una defensa isleña débil + un ejército
        // invasión grande en la costa propia.
        sb.ai.diplomacy().set_relation_direct(0, dst_nation, ai::DiplomaticState::War, -80, 10);
        std::uint32_t def_id = 0;
        sb.mil.spawn_units_direct(dst_nation, dst, military::UnitType::Infantry, 1, &def_id);
        std::uint32_t army_id = 0;
        CHECK(ctx, sb.mil.spawn_units_direct(0, src, military::UnitType::Infantry, 40, &army_id).is_ok());
        sb.ai.run_military_eval_now(0);

        // Avanzar la simulación en pasos y capturar el estado del pipeline.
        bool convoy_creado = false;   // se creó un convoy automático (is_auto_transport)
        bool embarcado = false;       // tropas cargadas en el convoy
        bool desembarcado = false;   // ejército propio aparece en la isla
        bool capturada = false;       // la provincia isleña cayó (nation_id == 0)
        for (int d = 0; d < 20; ++d) {
            sb.sim.advance_by_seconds(simulation::kSecondsPerDay);
            // El ejército terrestre puede estar embarcado o navegando; revisar
            // todos los ejércitos (terrestres y navales) cada tick.
            for (const auto& ar : sb.mil.armies()) {
                if (!ar.is_alive()) continue;
                if (ar.owner_nation != 0U) continue;
                if (ar.domain == military::UnitDomain::Naval && ar.is_auto_transport) {
                    convoy_creado = true;
                    if (ar.is_carrying_troops() || !ar.embarked_forces.empty()) {
                        embarcado = true;
                    }
                }
                if (ar.domain == military::UnitDomain::Land &&
                    ar.location_province == dst && ar.is_alive()) {
                    desembarcado = true;
                }
            }
            if (sb.world.provinces[dst].nation_id == 0U) capturada = true;
            if (capturada && desembarcado) break;
        }

        // El pipeline del rediseño exige: convoy automático creado y tropas
        // embarcadas (el transporte potencial se materializa). El desembarco
        // o la captura de la isla culmina la invasión.
        CHECK(ctx, convoy_creado);
        CHECK(ctx, embarcado);
        CHECK(ctx, desembarcado || capturada);
        break; // escenario válido encontrado
    }
    CHECK(ctx, scenario_found);
}

} // namespace engine::tests
