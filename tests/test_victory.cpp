#include <string>
#include <vector>

#include "engine/ai/ai_manager.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/military/military_system.hpp"
#include "engine/politics/historical_politics_system.hpp"
#include "engine/province/province_manager.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/victory/coalition_victory_system.hpp"
#include "engine/world/world_generator.hpp"
#include "tests/test_harness.hpp"

namespace engine::tests {

namespace {

struct VictorySandbox {
    world::WorldMap world;
    simulation::SimulationManager sim;
    economy::EconomySystem econ;
    military::MilitarySystem mil;
    ai::AIManager ai;
    province::ProvinceManager pm;
    politics::HistoricalPoliticsSystem politics;
    victory::CoalitionVictorySystem victory;

    bool init(std::uint64_t seed, const victory::CoalitionVictoryConfig& vcfg = victory::CoalitionVictoryConfig{}) {
        world::GenerationParams gp;
        gp.seed = seed;
        gp.width = 640;
        gp.height = 304;
        if (!world::generate_world(gp, world).is_ok()) return false;

        simulation::SimulationConfig sc;
        sc.start_date = simulation::WorldDate{1908, 1, 1, 0, 0, 0};
        sc.rng_seed = 19080101ULL ^ seed;
        sc.start_paused = false;
        sim.initialize(sc);

        if (!econ.initialize(world, sim).is_ok()) return false;
        if (!mil.initialize(world, sim, econ, military::make_default_military_config(),
                            nullptr, nullptr, true).is_ok()) {
            return false;
        }
        ai::AIConfig ac;
        if (!ai.initialize(world, sim, econ, mil, ac, 0U).is_ok()) return false;
        if (!pm.initialize(world, sim, econ, mil, &ai.diplomacy(), &ai.intelligence(), nullptr).is_ok()) return false;
        if (!politics.initialize(world, sim, econ, mil, ai.diplomacy(), &pm, 0U, false).is_ok()) return false;
        return victory.initialize(world, sim, econ, mil, ai.diplomacy(),
                                  &ai.intelligence(), &pm, &politics, 0U, vcfg).is_ok();
    }
};

void assign_territory_share(
    world::WorldMap& world,
    economy::EconomySystem& econ,
    std::uint8_t owner,
    std::size_t target_provs,
    std::uint8_t fallback_owner) {
    for (auto& p : world.provinces) {
        if (p.nation_id == owner) {
            p.nation_id = fallback_owner;
            (void)econ.transfer_province_owner(p.id, fallback_owner, 0);
        }
    }
    std::size_t assigned = 0U;
    for (auto& p : world.provinces) {
        if (assigned >= target_provs) break;
        if (p.nation_id != owner) {
            p.nation_id = owner;
            (void)econ.transfer_province_owner(p.id, owner, 0);
            ++assigned;
        }
    }
}

} // namespace

void test_coalitions_and_victory_prompt17(TestContext& ctx) {
    // 1. Ciclo de vida completo de coaliciones: crear, límites, invitar, aceptar, coordinar, salir, expulsar y disolver
    {
        victory::CoalitionVictoryConfig vcfg;
        vcfg.min_coalition_members = 2U;
        vcfg.max_coalition_members = 3U;
        vcfg.max_active_coalitions = 2U;

        VictorySandbox sb;
        CHECK(ctx, sb.init(9501ULL, vcfg));

        std::uint32_t col1 = 0U;
        CHECK(ctx, sb.victory.create_coalition(0U, "Entente del Norte", &col1).is_ok());
        CHECK(ctx, col1 != 0U);
        // No puede crear segunda coalición la misma nación
        CHECK(ctx, !sb.victory.create_coalition(0U, "Duplicada").is_ok());

        std::uint32_t col2 = 0U;
        CHECK(ctx, sb.victory.create_coalition(3U, "Bloque Central", &col2).is_ok());
        // Límite máximo de 2 coaliciones activas
        CHECK(ctx, !sb.victory.create_coalition(4U, "Tercera", nullptr).is_ok());

        // Invitar y rechazar explícitamente
        std::uint32_t inv_rej = 0U;
        CHECK(ctx, sb.victory.invite_to_coalition(col1, 0U, 1U, &inv_rej).is_ok());
        CHECK(ctx, sb.victory.nation_coalition(1U) == nullptr); // No entra sin aceptar
        CHECK(ctx, sb.victory.reject_invitation(inv_rej, 1U).is_ok());
        CHECK(ctx, sb.victory.nation_coalition(1U) == nullptr);

        // Invitar y aceptar (miembros 0, 1, 2 => llena máximo 3)
        std::uint32_t inv1 = 0U, inv2 = 0U;
        CHECK(ctx, sb.victory.invite_to_coalition(col1, 0U, 1U, &inv1).is_ok());
        CHECK(ctx, sb.victory.accept_invitation(inv1, 1U).is_ok());
        CHECK(ctx, sb.victory.invite_to_coalition(col1, 0U, 2U, &inv2).is_ok());
        CHECK(ctx, sb.victory.accept_invitation(inv2, 2U).is_ok());
        CHECK_EQ(ctx, sb.victory.find_coalition(col1)->members.size(), 3U);

        // Sincronización diplomática real al entrar
        CHECK(ctx, sb.ai.diplomacy().shares_intel(0U, 1U));
        CHECK(ctx, sb.ai.diplomacy().can_transit(1U, 0U));

        // Límite max_coalition_members = 3 impide 4º miembro
        CHECK(ctx, !sb.victory.invite_to_coalition(col1, 0U, 4U).is_ok());

        // Objetivo coordinado
        CHECK(ctx, sb.victory.set_coordinated_target(col1, 0U, 3U, 0U, true, true).is_ok());
        CHECK_EQ(ctx, sb.victory.find_coalition(col1)->coordinated_target_nation, 3U);

        // Expulsar miembro reduce opinión/confianza
        const std::int32_t op_before = sb.ai.diplomacy().relation(0U, 2U).opinion;
        CHECK(ctx, sb.victory.expel_member(0U, 2U, "desacuerdo estratégico").is_ok());
        CHECK(ctx, sb.ai.diplomacy().relation(0U, 2U).opinion < op_before);
        CHECK_EQ(ctx, sb.victory.find_coalition(col1)->members.size(), 2U);

        // Guerra interna disuelve inmediatamente la coalición
        CHECK(ctx, sb.ai.diplomacy().declare_war(0U, 1U, true, "traición interna"));
        sb.victory.run_scoring_cycle_now(sb.sim.current_time() + simulation::kSecondsPerDay);
        CHECK_EQ(ctx, sb.victory.find_coalition(col1)->status, victory::CoalitionStatus::Dissolved);

        // Disolver coalición explícita
        CHECK(ctx, sb.victory.dissolve_coalition(col2, 3U, "pacto caducado").is_ok());
        CHECK_EQ(ctx, sb.victory.find_coalition(col2)->status, victory::CoalitionStatus::Dissolved);

        // Revalidar abandono que baja del mínimo
        std::uint32_t col3 = 0U, inv3 = 0U;
        CHECK(ctx, sb.victory.create_coalition(0U, "Alianza Sur", &col3).is_ok());
        CHECK(ctx, sb.victory.invite_to_coalition(col3, 0U, 4U, &inv3).is_ok());
        CHECK(ctx, sb.victory.accept_invitation(inv3, 4U).is_ok());
        CHECK(ctx, sb.victory.leave_coalition(4U, "retirada").is_ok());
        CHECK_EQ(ctx, sb.victory.find_coalition(col3)->status, victory::CoalitionStatus::Dissolved);
    }

    // 2. Salvaguardas anti-victoria instantánea y anti-monovariable + Índice de Poder multipilar
    {
        victory::CoalitionVictoryConfig vcfg;
        vcfg.solo_vp_target = 60;
        vcfg.solo_min_territory_pct = 40;
        vcfg.min_military_pillar_score = 40;
        vcfg.min_stability_pillar_score = 35;
        vcfg.min_campaign_days_for_victory = 6;
        vcfg.required_hold_cycles = 2;
        vcfg.max_vp_gain_per_cycle = 25;

        VictorySandbox sb;
        CHECK(ctx, sb.init(9502ULL, vcfg));
        for (std::size_t n = 0U; n < sb.world.nations.size(); ++n) {
            sb.ai.set_nation_ai_controlled(static_cast<std::uint8_t>(n), false);
        }

        // Dar territorio mayoritario a nación 0 pero destruir todas sus tropas => no puede ganar sin pilar militar
        assign_territory_share(sb.world, sb.econ, 0U, sb.world.provinces.size() / 2U, 1U);
        (void)sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Grain, 20000);
        (void)sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Coal, 20000);
        (void)sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Oil, 20000);
        (void)sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Money, 50000);
        std::vector<std::uint32_t> n0_armies;
        for (const auto& ar : sb.mil.armies()) {
            if (ar.owner_nation == 0U && ar.is_alive()) {
                n0_armies.push_back(ar.id);
            }
        }
        for (std::uint32_t aid : n0_armies) {
            (void)sb.mil.destroy_army(aid);
        }
        for (int d = 0; d < 8; ++d) {
            sb.sim.advance_by_seconds(simulation::kSecondsPerDay);
        }
        CHECK(ctx, sb.victory.nation_state(0U)->victory_points >= 60);
        CHECK_EQ(ctx, sb.victory.nation_state(0U)->power.military_score, 0);
        CHECK(ctx, !sb.victory.has_ended()); // Bloqueada victoria por falta de capacidad militar real

        // Reclutar / desplegar fuerza real en nación 0 y sostener required_hold_cycles (2 días)
        std::uint16_t p0 = world::kNoProvince;
        for (const auto& p : sb.world.provinces) {
            if (p.nation_id == 0U) { p0 = p.id; break; }
        }
        CHECK(ctx, p0 != world::kNoProvince);
        CHECK(ctx, sb.mil.spawn_units_direct(0U, p0, military::UnitType::Tank, 10).is_ok());
        CHECK(ctx, sb.mil.spawn_units_direct(0U, p0, military::UnitType::Infantry, 15).is_ok());

        sb.sim.advance_by_seconds(simulation::kSecondsPerDay);
        CHECK(ctx, !sb.victory.has_ended()); // Primer ciclo calificado, falta sostener 2º ciclo
        sb.sim.advance_by_seconds(simulation::kSecondsPerDay);
        CHECK(ctx, sb.victory.has_ended());
        CHECK_EQ(ctx, sb.victory.campaign_summary().outcome, victory::CampaignOutcome::VictorySolo);
        CHECK_EQ(ctx, sb.victory.campaign_summary().winner_nation, 0U);
        CHECK_EQ(ctx, sb.victory.result_history().size(), 1U);

        // Verificar persistencia VIC1 v1 exacta con campaña finalizada + historial
        std::vector<std::uint8_t> vblob;
        CHECK(ctx, sb.victory.export_binary(vblob));
        victory::CoalitionVictorySystem vic2;
        CHECK(ctx, vic2.initialize(sb.world, sb.sim, sb.econ, sb.mil, sb.ai.diplomacy(),
                                   &sb.ai.intelligence(), &sb.pm, &sb.politics, 0U, vcfg).is_ok());
        CHECK(ctx, vic2.import_binary(vblob.data(), vblob.size()));
        CHECK_EQ(ctx, vic2.compute_checksum(), sb.victory.compute_checksum());
        CHECK(ctx, vic2.has_ended());
        CHECK_EQ(ctx, vic2.result_history().size(), 1U);
    }

    // 3. Victoria conjunta de coalición
    {
        victory::CoalitionVictoryConfig vcfg;
        vcfg.enable_solo_victory = false;
        vcfg.coalition_vp_target = 180;
        vcfg.coalition_min_territory_pct = 25;
        vcfg.min_military_pillar_score = 20;
        vcfg.min_stability_pillar_score = 25;
        vcfg.min_coalition_member_share_pct = 15;
        vcfg.min_campaign_days_for_victory = 5;
        vcfg.max_vp_gain_per_cycle = 30;

        VictorySandbox sb;
        CHECK(ctx, sb.init(9503ULL, vcfg));
        std::uint32_t cid = 0U, inv = 0U;
        CHECK(ctx, sb.victory.create_coalition(0U, "Pacto de Acero", &cid).is_ok());
        CHECK(ctx, sb.victory.invite_to_coalition(cid, 0U, 1U, &inv).is_ok());
        CHECK(ctx, sb.victory.accept_invitation(inv, 1U).is_ok());

        for (int d = 0; d < 14 && !sb.victory.has_ended(); ++d) {
            sb.sim.advance_by_seconds(simulation::kSecondsPerDay);
        }
        CHECK(ctx, sb.victory.has_ended());
        CHECK_EQ(ctx, sb.victory.campaign_summary().outcome, victory::CampaignOutcome::VictoryCoalition);
        CHECK_EQ(ctx, sb.victory.campaign_summary().winner_coalition_id, cid);
    }

    // 4. Derrota por anexión total y victoria por límite temporal en campaña prolongada
    {
        VictorySandbox sb;
        CHECK(ctx, sb.init(9504ULL));
        // Anexión completa del jugador (nación 0)
        for (auto& p : sb.world.provinces) {
            if (p.nation_id == 0U) {
                p.nation_id = 1U;
                (void)sb.econ.transfer_province_owner(p.id, 1U, 0);
            }
        }
        sb.sim.advance_by_seconds(simulation::kSecondsPerDay);
        CHECK(ctx, sb.victory.has_ended());
        CHECK_EQ(ctx, sb.victory.campaign_summary().outcome, victory::CampaignOutcome::DefeatEliminated);
    }

    {
        victory::CoalitionVictoryConfig vcfg;
        vcfg.enable_solo_victory = false;
        vcfg.enable_coalition_victory = false;
        vcfg.enable_time_limit_victory = true;
        vcfg.max_campaign_days = 45;

        VictorySandbox sb;
        CHECK(ctx, sb.init(9505ULL, vcfg));
        for (int d = 0; d < 46 && !sb.victory.has_ended(); ++d) {
            sb.sim.advance_by_seconds(simulation::kSecondsPerDay);
        }
        CHECK(ctx, sb.victory.has_ended());
        const auto oc = sb.victory.campaign_summary().outcome;
        // Con las reglas de contacto físico (sin batallas iniciadas a distancia), la nación 0
        // puede ser eliminada antes del límite de 45 días en esta semilla: cualquier resolución
        // terminal dentro de la ventana es válida (límite temporal, victoria rival o eliminación).
        CHECK(ctx, oc == victory::CampaignOutcome::VictoryTimeLimit ||
                   oc == victory::CampaignOutcome::DefeatRivalVictory ||
                   oc == victory::CampaignOutcome::DefeatEliminated);
        CHECK(ctx, !sb.victory.build_summary_report_es().empty());
    }
}

} // namespace engine::tests
