#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "engine/ai/diplomacy_system.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/military/military_system.hpp"
#include "engine/politics/historical_politics_system.hpp"
#include "engine/politics/scenario_setup_1908.hpp"
#include "engine/province/province_manager.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/world/world_types.hpp"
#include "tests/test_harness.hpp"

namespace engine::tests {

namespace {

struct Europe1908Sandbox {
    world::WorldMap world;
    simulation::SimulationManager sim;
    economy::EconomySystem econ;
    military::MilitarySystem mil;
    ai::DiplomaticSystem diplo;
    politics::HistoricalPoliticsSystem politics;

    bool init(std::uint8_t player_nation = 1U) {
        static const char* kNames[30] = {
            "Alemania", "Austria-Hungría", "Rusia", "Imperio Otomano", "Francia",
            "Reino Unido", "Italia", "España", "Portugal", "Bélgica",
            "Países Bajos", "Luxemburgo", "Suiza", "Dinamarca", "Noruega",
            "Suecia", "Finlandia", "Serbia", "Rumanía", "Montenegro",
            "Grecia", "Bulgaria", "Bosnia y Herzegovina", "Argelia", "Túnez",
            "Marruecos", "Egipto", "Chipre", "Creta", "Malta"
        };

        world.nations.resize(30U);
        world.provinces.reserve(60U);
        for (std::size_t i = 0; i < 30U; ++i) {
            world.nations[i].id = static_cast<std::uint8_t>(i);
            world.nations[i].name = kNames[i];
            for (int k = 0; k < 2; ++k) {
                world::Province p;
                p.id = static_cast<std::uint16_t>(i * 2U + static_cast<std::size_t>(k));
                p.nation_id = static_cast<std::uint8_t>(i);
                p.name = std::string(kNames[i]) + (k == 0 ? " A" : " B");
                world.nations[i].provinces.push_back(p.id);
                world.provinces.push_back(p);
            }
        }

        simulation::SimulationConfig scfg = {};
        scfg.start_date = simulation::WorldDate{1908, 1, 1, 0, 0, 0};
        sim.initialize(scfg);

        if (econ.initialize(world, sim).code != core::ErrorCode::None) return false;
        if (mil.initialize(world, sim, econ).code != core::ErrorCode::None) return false;
        diplo.initialize(world, sim);
        diplo.attach_world_mut(&world);
        diplo.attach_economy(&econ);
        if (!diplo.apply_historical_1908_diplomacy()) return false;

        if (politics.initialize(world, sim, econ, mil, diplo, nullptr, player_nation, true).code != core::ErrorCode::None) {
            return false;
        }
        return true;
    }

    void give_money(std::uint8_t nation_id, std::int64_t amount) {
        std::array<std::int64_t, economy::kResourceCount> pkg = {};
        pkg[static_cast<std::size_t>(economy::ResourceId::Money)] = amount;
        econ.refund_resources(nation_id, pkg, sim.current_time(), economy::TransactionKind::Income);
    }

    std::int64_t money_of(std::uint8_t nation_id) const {
        const auto* ne = econ.nation_economy(nation_id);
        if (ne == nullptr) return 0;
        return ne->resources[static_cast<std::size_t>(economy::ResourceId::Money)].stock;
    }
};

} // namespace

void test_historical_politics_prompt14(TestContext& ctx) {
    // 1. Los 8 estatus políticos poseen arquetipos y efectos mecánicos distintos
    {
        const ai::PoliticalStatus1908 kStatuses[8] = {
            ai::PoliticalStatus1908::Empire,
            ai::PoliticalStatus1908::Monarchy,
            ai::PoliticalStatus1908::Republic,
            ai::PoliticalStatus1908::Colony,
            ai::PoliticalStatus1908::Protectorate,
            ai::PoliticalStatus1908::AutonomousState,
            ai::PoliticalStatus1908::Vassal,
            ai::PoliticalStatus1908::Occupied
        };
        for (int i = 0; i < 8; ++i) {
            const auto fx = politics::status_effects_for(kStatuses[i]);
            CHECK(ctx, fx.summary_es != nullptr && fx.summary_es[0] != '\0');
            CHECK(ctx, std::strlen(ai::political_status_es(kStatuses[i])) > 0U);
            if (i < 3) {
                CHECK(ctx, !fx.is_dependent);
                CHECK(ctx, fx.default_tribute_pct == 0);
            } else {
                CHECK(ctx, fx.is_dependent);
                CHECK(ctx, fx.default_tribute_pct > 0);
            }
        }
        CHECK(ctx, politics::status_effects_for(ai::PoliticalStatus1908::Empire).production_mod_pct >
                   politics::status_effects_for(ai::PoliticalStatus1908::Occupied).production_mod_pct);
        CHECK(ctx, politics::status_effects_for(ai::PoliticalStatus1908::Colony).default_tribute_pct >
                   politics::status_effects_for(ai::PoliticalStatus1908::AutonomousState).default_tribute_pct);
        CHECK(ctx, politics::status_effects_for(ai::PoliticalStatus1908::Occupied).unrest_daily_base_x10 >
                   politics::status_effects_for(ai::PoliticalStatus1908::AutonomousState).unrest_daily_base_x10);
    }

    // 2. Situación política histórica 1908 (30 entidades), estatus reales y efectos económicos
    {
        Europe1908Sandbox sb;
        CHECK(ctx, sb.init(1U)); // Austria-Hungría como jugador

        // Imperios
        CHECK(ctx, sb.politics.nation_politics(0).status == ai::PoliticalStatus1908::Empire);
        CHECK(ctx, sb.politics.nation_politics(1).status == ai::PoliticalStatus1908::Empire);
        CHECK(ctx, sb.politics.nation_politics(2).status == ai::PoliticalStatus1908::Empire);
        CHECK(ctx, sb.politics.nation_politics(3).status == ai::PoliticalStatus1908::Empire);
        // Repúblicas
        CHECK(ctx, sb.politics.nation_politics(4).status == ai::PoliticalStatus1908::Republic);
        CHECK(ctx, sb.politics.nation_politics(12).status == ai::PoliticalStatus1908::Republic);
        // Monarquías
        CHECK(ctx, sb.politics.nation_politics(5).status == ai::PoliticalStatus1908::Monarchy);
        CHECK(ctx, sb.politics.nation_politics(6).status == ai::PoliticalStatus1908::Monarchy);
        // Dependientes reales de 1908
        CHECK(ctx, sb.politics.nation_politics(21).status == ai::PoliticalStatus1908::Vassal);          // Bulgaria
        CHECK(ctx, sb.politics.nation_politics(21).suzerain_nation == 3U);                             // Imperio Otomano
        CHECK(ctx, sb.politics.nation_politics(22).status == ai::PoliticalStatus1908::Occupied);        // Bosnia
        CHECK(ctx, sb.politics.nation_politics(22).suzerain_nation == 1U);                             // Austria-Hungría
        CHECK(ctx, sb.politics.nation_politics(23).status == ai::PoliticalStatus1908::Colony);          // Argelia
        CHECK(ctx, sb.politics.nation_politics(23).suzerain_nation == 4U);                             // Francia
        CHECK(ctx, sb.politics.nation_politics(24).status == ai::PoliticalStatus1908::Protectorate);    // Túnez
        CHECK(ctx, sb.politics.nation_politics(28).status == ai::PoliticalStatus1908::AutonomousState); // Creta

        // Efectos económicos aplicados: corrupción extra distinta entre República y Territorio ocupado
        const auto* ne_fr = sb.econ.nation_economy(4);
        const auto* ne_ba = sb.econ.nation_economy(22);
        CHECK(ctx, ne_fr != nullptr && ne_ba != nullptr);
        CHECK(ctx, ne_ba->extra_corruption_pct > ne_fr->extra_corruption_pct);

        // Restricción de guerra ofensiva para colonia/ocupado, pero puede rebelarse contra metrópoli
        CHECK(ctx, !sb.diplo.declare_war(23, 0, "ataque no autorizado"));
        CHECK(ctx, sb.diplo.declare_war(23, 4, "rebelión anticolonial"));
        CHECK(ctx, sb.diplo.is_at_war(23, 4));
    }

    // 3. Flujo real de tributos, ajuste de autonomía/tributo y levantamiento independentista hipotético
    {
        Europe1908Sandbox sb;
        CHECK(ctx, sb.init(4U)); // Francia como jugador (metrópoli de Argelia=23)

        // Dar fondos e ingresos a Argelia para verificar transferencia monetaria real
        sb.give_money(23, 5000);
        const std::int64_t fr_before = sb.money_of(4);
        const std::int64_t dz_before = sb.money_of(23);
        sb.sim.step_one_day();
        const std::int64_t trib = sb.politics.nation_politics(23).last_daily_tribute_money;
        if (sb.econ.nation_economy(23)->income > 0 && dz_before > 200) {
            CHECK(ctx, trib > 0);
            CHECK(ctx, sb.money_of(4) >= fr_before);
            CHECK(ctx, sb.money_of(23) >= 200);
        } else {
            CHECK(ctx, trib >= 0);
        }

        // Controles de metrópoli: bajar autonomía y subir tributo aumenta agitación; suprimir reduce
        const std::int32_t unrest0 = sb.politics.nation_politics(23).independence_unrest_x10;
        CHECK(ctx, sb.politics.adjust_autonomy(4, 23, -10));
        CHECK(ctx, sb.politics.adjust_tribute(4, 23, +5));
        CHECK(ctx, sb.politics.nation_politics(23).independence_unrest_x10 > unrest0);
        CHECK(ctx, sb.politics.suppress_unrest(4, 23));

        // Agitación crítica >= 80% dispara evento dinámico [HIPOTÉTICO] de movimiento independentista
        CHECK(ctx, sb.politics.set_unrest_for_test(23, 88));
        for (int d = 0; d < 6; ++d) {
            sb.politics.run_daily_cycle_now(sb.sim.current_time() + static_cast<simulation::WorldTime>(d + 1) * simulation::kSecondsPerDay);
        }
        const auto* pend = sb.politics.active_pending_event();
        CHECK(ctx, pend != nullptr);
        if (pend != nullptr) {
            CHECK(ctx, pend->event_id == politics::HistoricalEventId::HypIndependenceUprising);
            const auto* def = politics::HistoricalPoliticsSystem::find_event_def(pend->event_id);
            CHECK(ctx, def != nullptr && def->origin == politics::EventOrigin::Hypothetical);
            // Opción 0: conceder independencia pacíficamente
            CHECK(ctx, sb.politics.resolve_pending_event(pend->event_id, 0, true));
            CHECK(ctx, sb.politics.nation_politics(23).suzerain_nation == world::kNoNation);
            CHECK(ctx, sb.politics.nation_politics(23).independence_achieved);
        }
    }

    // 4. Obligaciones militares: colonia leal entra en guerra; colonia desleal se niega
    {
        Europe1908Sandbox sb;
        CHECK(ctx, sb.init(5U)); // Reino Unido (metrópoli de Malta=29, oblig. Mandatory)
        CHECK(ctx, sb.politics.nation_politics(21).military_obligation == politics::MilitaryObligation::None);      // Bulgaria (vasallo autónomo 1908)
        CHECK(ctx, sb.politics.nation_politics(29).military_obligation == politics::MilitaryObligation::Mandatory); // Malta (colonia británica)

        // Caso leal (baja agitación, alta opinión)
        CHECK(ctx, sb.politics.set_unrest_for_test(29, 5));
        sb.diplo.adjust_opinion_and_trust(29, 5, +35, +10);
        CHECK(ctx, sb.diplo.declare_war(5, 6, "conflicto naval mediterráneo"));
        sb.politics.run_daily_cycle_now(sb.sim.current_time() + simulation::kSecondsPerDay);
        CHECK(ctx, sb.diplo.is_at_war(29, 6));
        CHECK(ctx, sb.politics.nation_politics(29).obligations_honored >= 1U);

        // Caso desleal con otra colonia: Francia=4, Argelia=23
        CHECK(ctx, sb.politics.set_unrest_for_test(23, 75));
        sb.diplo.adjust_opinion_and_trust(23, 4, -80, -40);
        const std::int32_t unrest_before = sb.politics.nation_politics(23).independence_unrest_x10;
        CHECK(ctx, sb.diplo.declare_war(4, 0, "crisis fronteriza"));
        sb.politics.run_daily_cycle_now(sb.sim.current_time() + simulation::kSecondsPerDay * 2);
        CHECK(ctx, !sb.diplo.is_at_war(23, 0));
        CHECK(ctx, sb.politics.nation_politics(23).obligations_refused >= 1U);
        CHECK(ctx, sb.politics.nation_politics(23).independence_unrest_x10 > unrest_before);
    }

    // 5. Catálogo histórico (1908-1914) vs hipotético y ramificación por decisiones del jugador
    {
        CHECK(ctx, politics::HistoricalPoliticsSystem::catalog_size() >= 20U);
        std::size_t hist_count = 0;
        std::size_t hyp_count = 0;
        for (std::size_t i = 0; i < politics::HistoricalPoliticsSystem::catalog_size(); ++i) {
            const auto* def = politics::HistoricalPoliticsSystem::catalog_at(i);
            CHECK(ctx, def != nullptr);
            if (def == nullptr) continue;
            CHECK(ctx, def->date_label != nullptr && def->date_label[0] != '\0');
            CHECK(ctx, def->source_citation != nullptr && def->source_citation[0] != '\0');
            CHECK(ctx, def->participants_label != nullptr && def->participants_label[0] != '\0');
            CHECK(ctx, def->conditions_label != nullptr && def->conditions_label[0] != '\0');
            CHECK(ctx, def->choice_count >= 2U && def->choice_count <= politics::kMaxHistoricalChoices);
            if (def->origin == politics::EventOrigin::HistoricalDocumented) ++hist_count;
            else ++hyp_count;
        }
        CHECK(ctx, hist_count >= 16U);
        CHECK(ctx, hyp_count >= 4U);

        // Ramificación alternativa 1: Austria-Hungría elige conferencia internacional en Crisis Bosnia
        Europe1908Sandbox sb;
        CHECK(ctx, sb.init(1U));
        CHECK(ctx, sb.politics.force_trigger_event_for_test(politics::HistoricalEventId::BosnianCrisis1908, sb.sim.current_time()));
        CHECK(ctx, sb.politics.resolve_pending_event(politics::HistoricalEventId::BosnianCrisis1908, 1, true)); // Conferencia
        CHECK(ctx, sb.politics.has_event_fired(politics::HistoricalEventId::BosnianCrisis1908));
        CHECK(ctx, sb.politics.event_outcome_choice(politics::HistoricalEventId::BosnianCrisis1908) == 1U);

        // Verificar que la crónica guarda origen y fuente
        CHECK(ctx, sb.politics.log_count() >= 1U);
        const auto* rec = sb.politics.recent_log(0);
        CHECK(ctx, rec != nullptr && rec->origin == politics::EventOrigin::HistoricalDocumented);
        CHECK(ctx, rec != nullptr && rec->resolved_by_player);

        // Ramificación alternativa 2: detener la movilización en Crisis de Julio evita la Gran Guerra
        CHECK(ctx, sb.politics.force_trigger_event_for_test(politics::HistoricalEventId::JulyCrisisWar1914, sb.sim.current_time()));
        CHECK(ctx, sb.politics.resolve_pending_event(politics::HistoricalEventId::JulyCrisisWar1914, 2, true)); // Detener movilización
        CHECK(ctx, !sb.diplo.is_at_war(1, 17)); // AH no entra en guerra contra Serbia
        CHECK(ctx, !sb.diplo.is_at_war(0, 2));  // Alemania no entra en guerra contra Rusia
    }

    // 6. Persistencia binaria HIS1 y DIP1 v2 preservan estatus extendidos, eventos y checksum
    {
        Europe1908Sandbox sb;
        CHECK(ctx, sb.init(1U));
        CHECK(ctx, sb.politics.force_trigger_event_for_test(politics::HistoricalEventId::BulgariaIndependence1908, sb.sim.current_time()));
        CHECK(ctx, sb.politics.force_trigger_event_for_test(politics::HistoricalEventId::BosnianCrisis1908, sb.sim.current_time()));
        CHECK(ctx, sb.politics.resolve_pending_event(politics::HistoricalEventId::BosnianCrisis1908, 0, true));

        std::vector<std::uint8_t> dip_blob;
        std::vector<std::uint8_t> his_blob;
        CHECK(ctx, sb.diplo.export_binary(dip_blob));
        CHECK(ctx, sb.politics.export_binary(his_blob));

        Europe1908Sandbox sb2;
        CHECK(ctx, sb2.init(1U));
        CHECK(ctx, sb2.diplo.import_binary(dip_blob.data(), dip_blob.size()));
        CHECK(ctx, sb2.politics.import_binary(his_blob.data(), his_blob.size()));

        CHECK(ctx, sb2.diplo.political_meta(0).status == ai::PoliticalStatus1908::Empire);
        CHECK(ctx, sb2.diplo.political_meta(4).status == ai::PoliticalStatus1908::Republic);
        CHECK(ctx, sb2.diplo.political_meta(5).status == ai::PoliticalStatus1908::Monarchy);
        CHECK(ctx, sb2.diplo.political_meta(21).status == ai::PoliticalStatus1908::Vassal);
        CHECK(ctx, sb2.politics.compute_checksum() == sb.politics.compute_checksum());
        CHECK(ctx, sb2.politics.log_count() == sb.politics.log_count());
        CHECK(ctx, sb2.politics.has_event_fired(politics::HistoricalEventId::BosnianCrisis1908));
        CHECK(ctx, sb2.politics.pending_event_count() == sb.politics.pending_event_count());
    }

    // 7. Setup extra de escenario 1908 (Default histórico asimétrico, Equilibrado y Personalizado)
    {
        auto make_setup_sandbox = [](Europe1908Sandbox& sb, province::ProvinceManager& pm) -> bool {
            if (!sb.init(0U)) return false;
            // Marcar algunas provincias como costeras para validar puertos y flotas
            sb.world.provinces[0].is_coastal = true;  // Alemania A
            sb.world.provinces[10].is_coastal = true; // Reino Unido A
            sb.world.provinces[38].is_coastal = true; // Montenegro A
            return pm.initialize(sb.world, sb.sim, sb.econ, sb.mil, &sb.diplo, nullptr, nullptr,
                                 province::ProvinceConfig{}, nullptr).code == core::ErrorCode::None;
        };

        auto total_units_of = [](const military::MilitarySystem& mil, std::uint8_t nid) -> int {
            int tot = 0;
            for (const auto& a : mil.armies()) {
                if (a.is_alive() && a.owner_nation == nid) tot += a.total_quantity();
            }
            return tot;
        };

        // 7a. Default 1908: potencias principales arrancan muy por delante de países menores
        {
            Europe1908Sandbox sb;
            province::ProvinceManager pm;
            CHECK(ctx, make_setup_sandbox(sb, pm));
            sb.give_money(0, 1000);
            sb.give_money(19, 1000); // Montenegro (menor)
            const std::int64_t de_money_before = sb.money_of(0);
            const std::int64_t me_money_before = sb.money_of(19);

            politics::ScenarioSetupConfig cfg;
            cfg.mode = politics::ScenarioPresetMode::HistoricalDefault1908;
            const auto sum = politics::apply_scenario_setup_1908(
                sb.world, sb.sim, sb.econ, sb.mil, pm, sb.politics, cfg);
            CHECK(ctx, sum.nations_configured == 30U);
            CHECK(ctx, sum.buildings_seeded > 0U);
            CHECK(ctx, sum.armies_reinforced > 0U);

            const std::uint16_t de_cap = pm.nation_capital(0);
            const std::uint16_t me_cap = pm.nation_capital(19);
            CHECK(ctx, pm.building_level(de_cap, province::BuildingType::Factory) >= 3U);
            CHECK(ctx, pm.building_level(de_cap, province::BuildingType::Railroad) >= 1U);
            CHECK(ctx, pm.building_level(me_cap, province::BuildingType::Factory) == 0U);
            CHECK(ctx, total_units_of(sb.mil, 0) > total_units_of(sb.mil, 19));
            CHECK(ctx, sb.money_of(0) > de_money_before);
            CHECK(ctx, sb.money_of(19) == me_money_before);
        }

        // 7b. Inicio equilibrado: todas las provincias vírgenes (0 edificios preconstruidos, sin ventajas iniciales)
        {
            Europe1908Sandbox sb;
            province::ProvinceManager pm;
            CHECK(ctx, make_setup_sandbox(sb, pm));
            const int de_units_before = total_units_of(sb.mil, 0);
            const int me_units_before = total_units_of(sb.mil, 19);
            politics::ScenarioSetupConfig cfg;
            cfg.mode = politics::ScenarioPresetMode::BalancedStart;
            const auto sum = politics::apply_scenario_setup_1908(sb.world, sb.sim, sb.econ, sb.mil, pm, sb.politics, cfg);

            CHECK(ctx, sum.buildings_seeded == 0U);
            CHECK(ctx, sum.armies_reinforced == 0U);
            CHECK(ctx, pm.building_level(pm.nation_capital(0), province::BuildingType::Factory) == 0U);
            CHECK(ctx, pm.building_level(pm.nation_capital(0), province::BuildingType::Railroad) == 0U);
            CHECK(ctx, pm.building_level(pm.nation_capital(0), province::BuildingType::Harbor) == 0U);
            CHECK(ctx, pm.building_level(pm.nation_capital(0), province::BuildingType::Fortress) == 0U);
            CHECK(ctx, pm.building_level(pm.nation_capital(0), province::BuildingType::Barracks) == 0U);
            CHECK(ctx, pm.building_level(pm.nation_capital(0), province::BuildingType::RecruitingOffice) == 0U);
            CHECK(ctx, pm.building_level(pm.nation_capital(19), province::BuildingType::Factory) == 0U);
            CHECK(ctx, pm.building_level(pm.nation_capital(19), province::BuildingType::Railroad) == 0U);
            CHECK(ctx, total_units_of(sb.mil, 0) == de_units_before);
            CHECK(ctx, total_units_of(sb.mil, 19) == me_units_before);
        }

        // 7c. Personalizado: permite cambiar estatus político y ventajas a cualquier país
        {
            Europe1908Sandbox sb;
            province::ProvinceManager pm;
            CHECK(ctx, make_setup_sandbox(sb, pm));
            politics::ScenarioSetupConfig cfg;
            cfg.mode = politics::ScenarioPresetMode::Custom;
            auto& ov = cfg.overrides[19]; // Montenegro
            ov.status_overridden = true;
            ov.custom_status = ai::PoliticalStatus1908::Republic;
            ov.industry_delta = 3;
            ov.infra_delta = 2;
            ov.military_delta = 2;
            ov.resource_delta_pct = 50;
            ov.morale_delta = 10;
            CHECK(ctx, cfg.modified_count() == 1U);

            const auto sum = politics::apply_scenario_setup_1908(
                sb.world, sb.sim, sb.econ, sb.mil, pm, sb.politics, cfg);
            CHECK(ctx, sum.statuses_overridden == 1U);
            CHECK(ctx, sb.politics.nation_politics(19).status == ai::PoliticalStatus1908::Republic);
            CHECK(ctx, pm.building_level(pm.nation_capital(19), province::BuildingType::Factory) >= 3U);
            CHECK(ctx, pm.building_level(pm.nation_capital(19), province::BuildingType::Railroad) >= 1U);
            CHECK(ctx, total_units_of(sb.mil, 19) >= 16);

            cfg.reset_nation(19);
            CHECK(ctx, cfg.modified_count() == 0U);
        }
    }
}

} // namespace engine::tests
