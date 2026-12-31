#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "engine/ai/ai_manager.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/economy/world_market.hpp"
#include "engine/geo/scenario_save.hpp"
#include "engine/military/military_system.hpp"
#include "engine/newspaper/newspaper_system.hpp"
#include "engine/politics/historical_politics_system.hpp"
#include "engine/province/province_manager.hpp"
#include "engine/runtime/feedback_system.hpp"
#include "engine/runtime/lasso_selection.hpp"
#define ENGINE_LOD_NO_SDL 1
#include "engine/runtime/lod_renderer.hpp"
#undef ENGINE_LOD_NO_SDL
#include "engine/simulation/simulation_manager.hpp"
#include "engine/victory/coalition_victory_system.hpp"
#include "engine/world/world_generator.hpp"
#include "tests/test_harness.hpp"

namespace engine::tests {

namespace {

struct NewspaperSandbox {
    world::WorldMap world;
    simulation::SimulationManager sim;
    economy::EconomySystem econ;
    economy::WorldMarket market;
    military::MilitarySystem mil;
    ai::AIManager ai;
    province::ProvinceManager pm;
    politics::HistoricalPoliticsSystem politics;
    victory::CoalitionVictorySystem victory;
    newspaper::NewspaperSystem news;

    bool init(std::uint64_t seed, const newspaper::NewspaperConfig& ncfg = newspaper::NewspaperConfig{}) {
        world::GenerationParams gp;
        gp.seed = seed;
        gp.width = 640;
        gp.height = 304;
        if (!world::generate_world(gp, world).is_ok()) return false;

        simulation::SimulationConfig sc;
        sc.start_date = simulation::WorldDate{1908, 1, 1, 0, 0, 0};
        sc.rng_seed = 19080801ULL ^ seed;
        sc.start_paused = false;
        sim.initialize(sc);

        if (!econ.initialize(world, sim).is_ok()) return false;
        if (!mil.initialize(world, sim, econ, military::make_default_military_config(),
                            nullptr, nullptr, true).is_ok()) {
            return false;
        }
        ai::AIConfig ac;
        if (!ai.initialize(world, sim, econ, mil, ac, 0U).is_ok()) return false;
        for (std::size_t n = 0U; n < world.nations.size(); ++n) {
            ai.set_nation_ai_controlled(static_cast<std::uint8_t>(n), false);
        }
        if (!pm.initialize(world, sim, econ, mil, &ai.diplomacy(), &ai.intelligence(), nullptr).is_ok()) {
            return false;
        }
        std::vector<std::string> names;
        names.reserve(world.nations.size());
        for (const auto& nat : world.nations) {
            names.push_back(nat.name);
        }
        economy::MarketConfig mcfg;
        if (!market.initialize(econ, sim, mcfg, &ai.diplomacy(), &names).is_ok()) return false;
        market.set_geography(&world, &pm);

        if (!politics.initialize(world, sim, econ, mil, ai.diplomacy(), &pm, 0U, false).is_ok()) {
            return false;
        }
        if (!victory.initialize(world, sim, econ, mil, ai.diplomacy(),
                                &ai.intelligence(), &pm, &politics, 0U).is_ok()) {
            return false;
        }
        if (!news.initialize(world, sim, &econ, &mil, &ai.diplomacy(),
                             &ai.intelligence(), &pm, &politics, &victory, 0U, ncfg).is_ok()) {
            return false;
        }
        news.set_world_market(&market);
        return true;
    }
};

std::uint16_t first_province_of(const world::WorldMap& world, std::uint8_t nation_id) {
    for (const auto& p : world.provinces) {
        if (p.nation_id == nation_id) return p.id;
    }
    return world::kNoProvince;
}

bool find_adjacent_enemy_pair(
    const world::WorldMap& world,
    std::uint8_t nat_a,
    std::uint8_t& out_nat_b,
    std::uint16_t& out_pa,
    std::uint16_t& out_pb) {
    for (const auto& p : world.provinces) {
        if (p.nation_id != nat_a) continue;
        for (const auto& nb : p.neighbors) {
            if (nb.province_id < world.provinces.size() &&
                world.provinces[nb.province_id].nation_id != nat_a) {
                out_nat_b = world.provinces[nb.province_id].nation_id;
                out_pa = p.id;
                out_pb = nb.province_id;
                return true;
            }
        }
    }
    return false;
}

bool find_adjacent_pair_between(
    const world::WorldMap& world,
    std::uint8_t nat_a,
    std::uint8_t nat_b,
    std::uint16_t& out_pa,
    std::uint16_t& out_pb) {
    for (const auto& p : world.provinces) {
        if (p.nation_id != nat_a) continue;
        for (const auto& nb : p.neighbors) {
            if (nb.province_id < world.provinces.size() &&
                world.provinces[nb.province_id].nation_id == nat_b) {
                out_pa = p.id;
                out_pb = nb.province_id;
                return true;
            }
        }
    }
    return false;
}

void clear_armies_in_province(NewspaperSandbox& sb, std::uint16_t pid) {
    std::vector<std::uint32_t> ids;
    for (const auto& ar : sb.mil.armies()) {
        if (ar.location_province == pid && ar.is_alive()) {
            ids.push_back(ar.id);
        }
    }
    for (std::uint32_t aid : ids) {
        (void)sb.mil.destroy_army(aid);
    }
}

void grant_abundant_stocks(NewspaperSandbox& sb) {
    for (std::size_t n = 0U; n < sb.world.nations.size(); ++n) {
        const auto nid = static_cast<std::uint8_t>(n);
        (void)sb.econ.set_nation_stock_safe(nid, economy::ResourceId::Money, 50000);
        (void)sb.econ.set_nation_stock_safe(nid, economy::ResourceId::Iron, 5000);
        (void)sb.econ.set_nation_stock_safe(nid, economy::ResourceId::Wood, 5000);
        (void)sb.econ.set_nation_stock_safe(nid, economy::ResourceId::Coal, 5000);
        (void)sb.econ.set_nation_stock_safe(nid, economy::ResourceId::Grain, 5000);
        (void)sb.econ.set_nation_stock_safe(nid, economy::ResourceId::Fish, 5000);
        (void)sb.econ.set_nation_stock_safe(nid, economy::ResourceId::Oil, 5000);
        (void)sb.econ.set_nation_stock_safe(nid, economy::ResourceId::Gas, 5000);
    }
    sb.econ.recalculate_national_aggregates();
}

bool has_topic(const newspaper::NewspaperSystem& news, newspaper::NewsTopic topic) {
    for (const auto& a : news.all_articles()) {
        if (a.topic == topic) return true;
    }
    return false;
}

bool contains_raw_engine_markers(const char* text) {
    if (text == nullptr) return false;
    return (std::strstr(text, "(Ejército #") != nullptr) ||
           (std::strstr(text, "(Batalla #") != nullptr) ||
           (std::strstr(text, "(cambio #") != nullptr) ||
           (std::strstr(text, "En el ciclo #") != nullptr);
}

void verify_all_article_invariants(TestContext& ctx, const newspaper::NewspaperSystem& news) {
    for (const auto& a : news.all_articles()) {
        CHECK(ctx, a.article_id > 0U);
        CHECK(ctx, a.edition_number > 0U);
        CHECK(ctx, a.date.year >= 1908);
        CHECK(ctx, a.headline[0] != '\0');
        CHECK(ctx, a.body[0] != '\0');
        CHECK(ctx, a.participants_label[0] != '\0');
        CHECK(ctx, a.event_ref.code[0] != '\0');
        CHECK_EQ(ctx, a.category, newspaper::news_topic_category(a.topic));
        CHECK(ctx, a.publish_newspaper || a.is_player_alert);
        CHECK(ctx, !contains_raw_engine_markers(a.headline));
        CHECK(ctx, !contains_raw_engine_markers(a.body));
        CHECK(ctx, !contains_raw_engine_markers(a.display_alert_headline()));
        CHECK(ctx, !contains_raw_engine_markers(a.display_alert_body()));
    }
}

void trigger_rich_campaign_events(TestContext& ctx, NewspaperSandbox& sb) {
    grant_abundant_stocks(sb);

    // 1. Tratado aceptado y movimiento diplomático (rechazo + embargo)
    std::uint32_t pr_acc = 0U;
    CHECK(ctx, sb.ai.diplomacy().propose_agreement(
        0U, 2U, ai::DiplomaticProposalKind::NonAggression, "pacto defensivo", &pr_acc));
    CHECK(ctx, sb.ai.diplomacy().accept_proposal(pr_acc, "ratificado"));

    std::uint32_t pr_rej = 0U;
    CHECK(ctx, sb.ai.diplomacy().propose_agreement(
        0U, 3U, ai::DiplomaticProposalKind::Alliance, "solicitud de alianza", &pr_rej));
    CHECK(ctx, sb.ai.diplomacy().reject_proposal(pr_rej, "rechazado por cancillería"));

    CHECK(ctx, sb.ai.diplomacy().set_trade_embargo(0U, 3U, true, 0, "embargo de prueba"));

    // 2. Declaración de guerra formal y por sorpresa
    std::uint8_t enemy = 1U;
    std::uint16_t pa = world::kNoProvince;
    std::uint16_t pb = world::kNoProvince;
    CHECK(ctx, find_adjacent_enemy_pair(sb.world, 0U, enemy, pa, pb));
    CHECK(ctx, sb.ai.diplomacy().declare_war(0U, enemy, true, "conflicto fronterizo"));
    const std::uint8_t surprise_target = (enemy == 3U) ? 4U : 3U;
    CHECK(ctx, sb.ai.diplomacy().declare_war(0U, surprise_target, false, "ataque sin aviso"));

    // 3. Batalla real y conquista del jugador sobre enemy
    clear_armies_in_province(sb, pb);
    std::uint32_t atk_id = military::kInvalidMilitaryId;
    std::uint32_t def_id = military::kInvalidMilitaryId;
    CHECK(ctx, sb.mil.spawn_units_direct(0U, pa, military::UnitType::Infantry, 12, &atk_id).is_ok());
    CHECK(ctx, sb.mil.spawn_units_direct(enemy, pb, military::UnitType::Infantry, 1, &def_id).is_ok());
    CHECK(ctx, sb.mil.issue_attack_move_order(atk_id, pb).is_ok());

    // 3b. Pérdida real de una provincia propia del jugador (alerta crítica + TerritorialLoss)
    std::uint16_t player_border = world::kNoProvince;
    std::uint16_t enemy_src = world::kNoProvince;
    CHECK(ctx, find_adjacent_pair_between(sb.world, 0U, enemy, player_border, enemy_src));
    if (player_border == sb.pm.nation_capital(0U)) {
        for (const auto& p : sb.world.provinces) {
            if (p.nation_id == 0U && p.id != sb.pm.nation_capital(0U)) {
                player_border = p.id;
                break;
            }
        }
    }
    clear_armies_in_province(sb, player_border);
    std::uint32_t inv_id = military::kInvalidMilitaryId;
    std::uint32_t pdef_id = military::kInvalidMilitaryId;
    CHECK(ctx, sb.mil.spawn_units_direct(enemy, enemy_src, military::UnitType::Infantry, 14, &inv_id).is_ok());
    CHECK(ctx, sb.mil.spawn_units_direct(0U, player_border, military::UnitType::Infantry, 1, &pdef_id).is_ok());
    CHECK(ctx, sb.mil.issue_attack_move_order(inv_id, player_border).is_ok());

    // 4. Caída de capital (captura real de la capital de enemy por el jugador)
    const std::uint16_t enemy_cap = sb.pm.nation_capital(enemy);
    CHECK(ctx, enemy_cap != world::kNoProvince);
    sb.world.provinces[enemy_cap].nation_id = 0U;
    (void)sb.econ.transfer_province_owner(enemy_cap, 0U, sb.sim.current_time());
    sb.pm.on_province_captured(enemy_cap, enemy, 0U, sb.sim.current_time());

    // 5. Crisis económica real en nación 4 (la de nación 0 se aplica tras iniciar la fábrica)
    (void)sb.econ.set_nation_stock_safe(4U, economy::ResourceId::Grain, 0);
    (void)sb.econ.set_nation_stock_safe(4U, economy::ResourceId::Coal, 0);
    (void)sb.econ.set_nation_stock_safe(4U, economy::ResourceId::Oil, 0);
    (void)sb.econ.set_nation_stock_safe(4U, economy::ResourceId::Money, 0);

    // 6. Revuelta provincial real
    std::uint16_t revolt_pid = world::kNoProvince;
    std::uint8_t revolt_nb_nat = 0U;
    std::uint16_t revolt_nb_pid = world::kNoProvince;
    CHECK(ctx, find_adjacent_enemy_pair(sb.world, 2U, revolt_nb_nat, revolt_pid, revolt_nb_pid));
    clear_armies_in_province(sb, revolt_pid);

    // 7. Construcción importante real (Fábrica en una provincia propia de nación 0)
    const std::uint16_t build_pid = first_province_of(sb.world, 0U);
    CHECK(ctx, build_pid != world::kNoProvince);
    std::string build_reason;
    bool started_build = false;
    for (std::uint8_t parcel = 1U; parcel <= 7U; ++parcel) {
        if (sb.pm.start_building(0U, build_pid, parcel, province::BuildingType::Factory, &build_reason).is_ok()) {
            started_build = true;
            break;
        }
    }
    CHECK(ctx, started_build);

    // 7b. Ahora sí provocar escasez de carbón en el jugador para verificar alerta económica real
    (void)sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Coal, 0);

    // 8. Eventos históricos e hipotéticos reales
    CHECK(ctx, sb.politics.force_trigger_event_for_test(
        politics::HistoricalEventId::BosnianCrisis1908, sb.sim.current_time()));
    CHECK(ctx, sb.politics.resolve_pending_event(
        politics::HistoricalEventId::BosnianCrisis1908, 0U, true));
    CHECK(ctx, sb.politics.force_trigger_event_for_test(
        politics::HistoricalEventId::HypDanubianFederation1911, sb.sim.current_time()));
    CHECK(ctx, sb.politics.resolve_pending_event(
        politics::HistoricalEventId::HypDanubianFederation1911, 0U, true));

    // 9. Operaciones reales de espionaje (algunas detectadas, otras encubiertas)
    const std::uint16_t target_pid = first_province_of(sb.world, 5U);
    if (target_pid != world::kNoProvince) {
        for (int k = 0; k < 12; ++k) {
            (void)sb.ai.intelligence().launch_espionage_op(
                0U, 5U, target_pid,
                (k % 2 == 0) ? ai::EspionageOpType::Sabotage : ai::EspionageOpType::EconomicIntel);
        }
    }

    // 10. Acuerdo comercial bilateral suspendido por embargo/conflicto (respaldado por excedente real)
    for (const auto& p : sb.world.provinces) {
        if (p.nation_id == 0U || p.nation_id == 2U) {
            (void)sb.econ.set_province_modifier_pct(p.id, 600);
        }
    }
    sb.econ.recalculate_national_aggregates();
    economy::ResourceId trade_res = economy::ResourceId::Iron;
    for (std::size_t r = 0U; r < economy::kTradableResourceCount; ++r) {
        const auto rid = static_cast<economy::ResourceId>(r);
        if (sb.market.available_daily_export_surplus(0U, rid) >= 5) {
            trade_res = rid;
            break;
        }
    }
    (void)sb.market.set_resource_trade_rule(0U, trade_res, true, true, false, false);
    (void)sb.market.set_resource_trade_rule(2U, trade_res, true, true, false, false);
    economy::ResourceBundle a_gives{};
    economy::ResourceBundle b_gives{};
    a_gives.set(trade_res, 2);
    b_gives.set(economy::ResourceId::Money, 20);
    std::uint64_t ag_id = 0U;
    if (sb.market.propose_trade_agreement(0U, 2U, a_gives, b_gives, 1, 0, 3, false, false, false, &ag_id)) {
        if (sb.market.accept_trade_agreement(2U, ag_id)) {
            (void)sb.market.suspend_trade_agreement(0U, ag_id, economy::ContractState::SuspendedEmbargo, "Embargo naval");
        }
    }

    // Con recuperación horaria de moral (paso 30/día), pinchar una vez al día ya no basta
    // para sostener la moral bajo el umbral: se repina cada hora (supresión sostenida).
    for (int d = 0; d < 10; ++d) {
        for (int h = 0; h < 24; ++h) {
            if (sb.pm.diagnostics().revolts_triggered == 0U && revolt_pid != world::kNoProvince) {
                if (h == 0) {
                    CHECK(ctx, sb.pm.set_province_morale_for_test(revolt_pid, 10));
                } else {
                    (void)sb.pm.set_province_morale_for_test(revolt_pid, 10);
                }
            }
            sb.sim.advance_by_seconds(simulation::kSecondsPerHour);
        }
    }
    (void)sb.news.compile_daily_edition(sb.sim.current_time());
}

void verify_mandatory_editorial_scenarios(TestContext& ctx) {
    // Caso 1: Construcción de cuartel en provincia extranjera -> suprimida de periódico y alertas
    {
        NewspaperSandbox sb;
        CHECK(ctx, sb.init(9901ULL));
        grant_abundant_stocks(sb);
        const std::uint16_t foreign_pid = first_province_of(sb.world, 2U);
        CHECK(ctx, foreign_pid != world::kNoProvince);
        std::string reason;
        bool built_barracks = false;
        for (std::uint8_t parcel = 1U; parcel <= 7U; ++parcel) {
            if (sb.pm.start_building(2U, foreign_pid, parcel, province::BuildingType::Barracks, &reason).is_ok()) {
                built_barracks = true;
                break;
            }
        }
        CHECK(ctx, built_barracks);
        for (int d = 0; d < 4; ++d) {
            sb.sim.advance_by_seconds(simulation::kSecondsPerDay);
        }
        (void)sb.news.collect_events_now(sb.sim.current_time());
        for (const auto& a : sb.news.all_articles()) {
            CHECK(ctx, a.topic != newspaper::NewsTopic::MajorConstruction);
            CHECK(ctx, std::strstr(a.headline, "cuartel") == nullptr);
            CHECK(ctx, std::strstr(a.headline, "Cuartel") == nullptr);
        }
        CHECK_EQ(ctx, sb.news.unread_alert_count(), 0U);
    }

    // Caso 2: Inicio de guerra importante contra el jugador -> periódico + alerta Crítica
    {
        NewspaperSandbox sb;
        CHECK(ctx, sb.init(9902ULL));
        CHECK(ctx, sb.ai.diplomacy().declare_war(1U, 0U, true, "escalada diplomática"));
        (void)sb.news.compile_daily_edition(sb.sim.current_time());
        bool found_war = false;
        for (const auto& a : sb.news.all_articles()) {
            if (a.topic == newspaper::NewsTopic::WarDeclaration) {
                found_war = true;
                CHECK(ctx, a.publish_newspaper);
                CHECK(ctx, a.is_player_alert);
                CHECK_EQ(ctx, a.tier, newspaper::AlertTier::Critical);
                CHECK(ctx, std::strcmp(a.headline, a.display_alert_headline()) != 0);
            }
        }
        CHECK(ctx, found_war);
    }

    // Caso 3: Pérdida de provincia propia -> alerta Crítica + periódico (TerritorialLoss)
    {
        NewspaperSandbox sb;
        CHECK(ctx, sb.init(9903ULL));
        grant_abundant_stocks(sb);
        std::uint8_t enemy = 1U;
        std::uint16_t pa = world::kNoProvince;
        std::uint16_t pb = world::kNoProvince;
        CHECK(ctx, find_adjacent_enemy_pair(sb.world, 0U, enemy, pa, pb));
        if (pa == sb.pm.nation_capital(0U)) {
            for (const auto& p : sb.world.provinces) {
                if (p.nation_id == 0U && p.id != sb.pm.nation_capital(0U)) {
                    for (const auto& nb : p.neighbors) {
                        if (nb.province_id < sb.world.provinces.size() &&
                            sb.world.provinces[nb.province_id].nation_id != 0U) {
                            pa = p.id;
                            pb = nb.province_id;
                            enemy = sb.world.provinces[pb].nation_id;
                            break;
                        }
                    }
                    if (pa != sb.pm.nation_capital(0U)) break;
                }
            }
        }
        CHECK(ctx, sb.ai.diplomacy().declare_war(enemy, 0U, true, "invasión"));
        clear_armies_in_province(sb, pa);
        std::uint32_t inv = military::kInvalidMilitaryId;
        std::uint32_t def = military::kInvalidMilitaryId;
        CHECK(ctx, sb.mil.spawn_units_direct(enemy, pb, military::UnitType::Infantry, 14, &inv).is_ok());
        CHECK(ctx, sb.mil.spawn_units_direct(0U, pa, military::UnitType::Infantry, 1, &def).is_ok());
        CHECK(ctx, sb.mil.issue_attack_move_order(inv, pa).is_ok());
        for (int d = 0; d < 6; ++d) {
            sb.sim.advance_by_seconds(simulation::kSecondsPerDay);
        }
        (void)sb.news.compile_daily_edition(sb.sim.current_time());
        bool found_loss = false;
        for (const auto& a : sb.news.all_articles()) {
            if (a.topic == newspaper::NewsTopic::TerritorialLoss) {
                found_loss = true;
                CHECK(ctx, a.publish_newspaper);
                CHECK(ctx, a.is_player_alert);
                CHECK_EQ(ctx, a.tier, newspaper::AlertTier::Critical);
                CHECK(ctx, a.intervention_needed);
            }
        }
        CHECK(ctx, found_loss);
    }

    // Caso 4: Batalla menor extranjera sin captura -> suprimida de periódico y alertas
    {
        NewspaperSandbox sb;
        CHECK(ctx, sb.init(9904ULL));
        grant_abundant_stocks(sb);
        std::uint8_t nat_a = 1U;
        std::uint8_t nat_b = 2U;
        std::uint16_t pa = world::kNoProvince;
        std::uint16_t pb = world::kNoProvince;
        bool found_pair = false;
        for (std::uint8_t a = 1U; a < sb.world.nations.size() && !found_pair; ++a) {
            for (std::uint8_t b = static_cast<std::uint8_t>(a + 1U); b < sb.world.nations.size(); ++b) {
                if (find_adjacent_pair_between(sb.world, a, b, pa, pb)) {
                    nat_a = a;
                    nat_b = b;
                    found_pair = true;
                    break;
                }
            }
        }
        CHECK(ctx, found_pair);
        CHECK(ctx, sb.ai.diplomacy().declare_war(nat_a, nat_b, true, "escaramuza"));
        clear_armies_in_province(sb, pb);
        std::uint32_t atk = military::kInvalidMilitaryId;
        std::uint32_t def = military::kInvalidMilitaryId;
        // Atacante pequeño frente a defensa suficiente -> escaramuza menor sin conquista
        CHECK(ctx, sb.mil.spawn_units_direct(nat_a, pa, military::UnitType::Infantry, 1, &atk).is_ok());
        CHECK(ctx, sb.mil.spawn_units_direct(nat_b, pb, military::UnitType::Infantry, 6, &def).is_ok());
        CHECK(ctx, sb.mil.issue_attack_move_order(atk, pb).is_ok());
        for (int d = 0; d < 5; ++d) {
            sb.sim.advance_by_seconds(simulation::kSecondsPerDay);
        }
        (void)sb.news.collect_events_now(sb.sim.current_time());
        for (const auto& a : sb.news.all_articles()) {
            CHECK(ctx, a.topic != newspaper::NewsTopic::Battle);
            CHECK(ctx, a.topic != newspaper::NewsTopic::TerritorialLoss);
            if (a.is_player_alert) {
                CHECK(ctx, a.topic != newspaper::NewsTopic::WarDeclaration);
            }
        }
    }

    // Caso 5: Destrucción de un ejército propio -> alerta Crítica (ArmyDestroyed)
    {
        NewspaperSandbox sb;
        CHECK(ctx, sb.init(9905ULL));
        grant_abundant_stocks(sb);
        std::uint8_t enemy = 1U;
        std::uint16_t pa = world::kNoProvince;
        std::uint16_t pb = world::kNoProvince;
        CHECK(ctx, find_adjacent_enemy_pair(sb.world, 0U, enemy, pa, pb));
        CHECK(ctx, sb.ai.diplomacy().declare_war(enemy, 0U, true, "ofensiva"));
        clear_armies_in_province(sb, pa);
        std::uint32_t p_army = military::kInvalidMilitaryId;
        std::uint32_t e_army = military::kInvalidMilitaryId;
        CHECK(ctx, sb.mil.spawn_units_direct(0U, pa, military::UnitType::Infantry, 1, &p_army).is_ok());
        CHECK(ctx, sb.mil.spawn_units_direct(enemy, pb, military::UnitType::Infantry, 15, &e_army).is_ok());
        CHECK(ctx, sb.mil.issue_attack_move_order(e_army, pa).is_ok());
        for (int d = 0; d < 5; ++d) {
            sb.sim.advance_by_seconds(simulation::kSecondsPerDay);
        }
        (void)sb.news.collect_events_now(sb.sim.current_time());
        bool found_destroyed = false;
        for (const auto& a : sb.news.all_articles()) {
            if (a.topic == newspaper::NewsTopic::ArmyDestroyed) {
                found_destroyed = true;
                CHECK(ctx, a.is_player_alert);
                CHECK_EQ(ctx, a.tier, newspaper::AlertTier::Critical);
            }
        }
        CHECK(ctx, found_destroyed);
    }

    // Caso 6: Crisis económica grave del jugador -> periódico + alerta Crítica/Importante
    {
        NewspaperSandbox sb;
        CHECK(ctx, sb.init(9906ULL));
        (void)sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Grain, 0);
        (void)sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Coal, 0);
        (void)sb.econ.set_nation_stock_safe(0U, economy::ResourceId::Money, 0);
        for (int d = 0; d < 3; ++d) {
            sb.sim.advance_by_seconds(simulation::kSecondsPerDay);
        }
        (void)sb.news.compile_daily_edition(sb.sim.current_time());
        bool found_crisis = false;
        for (const auto& a : sb.news.all_articles()) {
            if (a.topic == newspaper::NewsTopic::EconomicCrisis) {
                found_crisis = true;
                CHECK(ctx, a.is_player_alert);
                CHECK(ctx, a.tier == newspaper::AlertTier::Critical ||
                           a.tier == newspaper::AlertTier::Important);
            }
        }
        CHECK(ctx, found_crisis);
    }

    // Caso 7: Tratado comercial suspendido/incumplido -> alerta TradeDisruption (+ periódico si embargo/guerra)
    {
        NewspaperSandbox sb;
        CHECK(ctx, sb.init(9907ULL));
        grant_abundant_stocks(sb);
        for (const auto& p : sb.world.provinces) {
            if (p.nation_id == 0U || p.nation_id == 2U) {
                (void)sb.econ.set_province_modifier_pct(p.id, 600);
            }
        }
        sb.econ.recalculate_national_aggregates();
        economy::ResourceId trade_res = economy::ResourceId::Iron;
        for (std::size_t r = 0U; r < economy::kTradableResourceCount; ++r) {
            const auto rid = static_cast<economy::ResourceId>(r);
            if (sb.market.available_daily_export_surplus(0U, rid) >= 5) {
                trade_res = rid;
                break;
            }
        }
        (void)sb.market.set_resource_trade_rule(0U, trade_res, true, true, false, false);
        (void)sb.market.set_resource_trade_rule(2U, trade_res, true, true, false, false);
        economy::ResourceBundle a_gives{};
        economy::ResourceBundle b_gives{};
        a_gives.set(trade_res, 2);
        b_gives.set(economy::ResourceId::Money, 20);
        std::uint64_t ag_id = 0U;
        CHECK(ctx, sb.market.propose_trade_agreement(0U, 2U, a_gives, b_gives, 1, 0, 3, false, false, false, &ag_id));
        CHECK(ctx, sb.market.accept_trade_agreement(2U, ag_id));
        CHECK(ctx, sb.market.suspend_trade_agreement(0U, ag_id, economy::ContractState::SuspendedEmbargo, "Embargo"));
        (void)sb.news.collect_events_now(sb.sim.current_time());
        bool found_trade = false;
        for (const auto& a : sb.news.all_articles()) {
            if (a.topic == newspaper::NewsTopic::TradeDisruption) {
                found_trade = true;
                CHECK(ctx, a.is_player_alert);
                CHECK(ctx, a.publish_newspaper);
                CHECK(ctx, a.tier == newspaper::AlertTier::Critical ||
                           a.tier == newspaper::AlertTier::Important);
            }
        }
        CHECK(ctx, found_trade);
    }

    // Caso 8: Conquista de capital importante -> alerta Crítica + periódico (CapitalFall)
    {
        NewspaperSandbox sb;
        CHECK(ctx, sb.init(9908ULL));
        const std::uint16_t enemy_cap = sb.pm.nation_capital(1U);
        CHECK(ctx, enemy_cap != world::kNoProvince);
        sb.world.provinces[enemy_cap].nation_id = 0U;
        (void)sb.econ.transfer_province_owner(enemy_cap, 0U, sb.sim.current_time());
        sb.pm.on_province_captured(enemy_cap, 1U, 0U, sb.sim.current_time());
        (void)sb.news.compile_daily_edition(sb.sim.current_time());
        bool found_cap = false;
        for (const auto& a : sb.news.all_articles()) {
            if (a.topic == newspaper::NewsTopic::CapitalFall) {
                found_cap = true;
                CHECK(ctx, a.publish_newspaper);
                CHECK(ctx, a.is_player_alert);
                CHECK_EQ(ctx, a.tier, newspaper::AlertTier::Critical);
            }
        }
        CHECK(ctx, found_cap);
    }
}

void verify_feedback_manager_headless(TestContext& ctx) {
    runtime::FeedbackManager fb;

    // 1. Ciclo de vida diferenciado: confirmación caduca, rechazo persiste y guarda causa/sugerencia
    const std::uint32_t ok_id = fb.push(
        runtime::FeedbackLifecycle::Executed,
        runtime::FeedbackTone::Success,
        runtime::FeedbackCategory::UI,
        "Ajuste aplicado",
        "Cambio inmediato.",
        runtime::AudioEventKind::Confirm);
    CHECK(ctx, ok_id > 0U);
    CHECK_EQ(ctx, fb.active_toasts().size(), 1U);
    CHECK(ctx, !fb.active_toasts().back().persistent);

    const std::uint32_t err_id = fb.push_rejection(
        runtime::FeedbackCategory::Military,
        "Orden rechazada",
        "Ruta bloqueada por neutral.",
        "Solicite derecho de paso.",
        true,
        4U);
    CHECK(ctx, err_id > ok_id);
    CHECK_EQ(ctx, fb.active_toasts().size(), 2U);
    CHECK(ctx, fb.active_toasts().back().persistent);
    CHECK_EQ(ctx, fb.active_toasts().back().lifecycle, runtime::FeedbackLifecycle::Rejected);
    CHECK(ctx, fb.active_toasts().back().detail.find("neutral") != std::string::npos);
    CHECK(ctx, fb.active_toasts().back().hint.find("paso") != std::string::npos);

    // Tras 5 s (en pasos de 0.25 s), la confirmación se cierra pero el rechazo permanece visible
    for (int i = 0; i < 20; ++i) fb.update(0.25);
    CHECK_EQ(ctx, fb.active_toasts().size(), 1U);
    CHECK_EQ(ctx, fb.active_toasts().front().id, err_id);
    CHECK(ctx, fb.dismiss_toast(err_id));
    CHECK(ctx, fb.active_toasts().empty());

    // 2. Delta explícito "anterior -> nuevo" y diferencia inmediato vs próximo ciclo
    (void)fb.push_value_change(
        runtime::FeedbackCategory::Economy,
        "Impuestos",
        "100%",
        "110%",
        false,
        runtime::AudioEventKind::Confirm);
    CHECK_EQ(ctx, fb.active_toasts().size(), 1U);
    CHECK(ctx, fb.active_toasts().back().delta_text == "100% -> 110%");
    CHECK(ctx, !fb.active_toasts().back().immediate_effect);

    // 3. Pulsos de provincia e historial
    fb.trigger_province_pulse(7U, runtime::FeedbackTone::Critical, 1.5);
    CHECK_EQ(ctx, fb.province_pulses().size(), 1U);
    for (int i = 0; i < 8; ++i) fb.update(0.25);
    CHECK(ctx, fb.province_pulses().empty());
    CHECK(ctx, fb.history().size() >= 3U);

    // 4. Arbitraje de audio: prioridad, enfriamiento, modo silencioso y volúmenes
    runtime::AudioSettings s;
    s.enabled = true;
    s.silent_mode = false;
    s.master_volume = 0.5f;
    s.sfx_volume = 0.8f;
    s.alerts_volume = 1.0f;
    fb.set_audio_settings(s);
    CHECK(ctx, s.effective_volume_for(runtime::AudioEventKind::CriticalAlert) >
               s.effective_volume_for(runtime::AudioEventKind::Select));

    runtime::FeedbackManager aud;
    aud.set_audio_settings(s);
    CHECK(ctx, aud.play_sound(runtime::AudioEventKind::Select));
    // Mismo evento dentro de su enfriamiento -> suprimido
    CHECK(ctx, !aud.play_sound(runtime::AudioEventKind::Select));
    // Evento de prioridad crítica -> interrumpe/supera al de selección
    CHECK(ctx, aud.play_sound(runtime::AudioEventKind::CriticalAlert));
    CHECK_EQ(ctx, aud.last_sound_played(), runtime::AudioEventKind::CriticalAlert);
    // Evento menor durante alerta crítica -> suprimido
    CHECK(ctx, !aud.play_sound(runtime::AudioEventKind::Confirm));
    CHECK(ctx, aud.sounds_suppressed() >= 2U);

    // Modo silencioso bloquea cualquier señal
    s.silent_mode = true;
    aud.set_audio_settings(s);
    for (int i = 0; i < 20; ++i) aud.update(0.25);
    CHECK(ctx, !aud.play_sound(runtime::AudioEventKind::CriticalAlert));

    // Desactivado bloquea igualmente
    s.silent_mode = false;
    s.enabled = false;
    aud.set_audio_settings(s);
    CHECK(ctx, !aud.play_sound(runtime::AudioEventKind::TerritoryLost));
    CHECK_EQ(ctx, s.effective_volume_for(runtime::AudioEventKind::CriticalAlert), 0.0f);
}

} // namespace

void test_newspaper_daily_alerts_prompt18(TestContext& ctx) {
    // 1. Cobertura completa de sucesos reales, clasificación editorial, niebla de guerra y trazabilidad
    NewspaperSandbox sb1;
    CHECK(ctx, sb1.init(9801ULL));
    trigger_rich_campaign_events(ctx, sb1);

    CHECK(ctx, sb1.news.edition_count() >= 2U);
    CHECK(ctx, sb1.news.article_count() > 10U);
    verify_all_article_invariants(ctx, sb1.news);

    CHECK(ctx, has_topic(sb1.news, newspaper::NewsTopic::WarDeclaration));
    CHECK(ctx, has_topic(sb1.news, newspaper::NewsTopic::Treaty));
    CHECK(ctx, has_topic(sb1.news, newspaper::NewsTopic::DiplomaticMove));
    CHECK(ctx, has_topic(sb1.news, newspaper::NewsTopic::Battle));
    CHECK(ctx, has_topic(sb1.news, newspaper::NewsTopic::Conquest));
    CHECK(ctx, has_topic(sb1.news, newspaper::NewsTopic::TerritorialLoss));
    CHECK(ctx, has_topic(sb1.news, newspaper::NewsTopic::CapitalFall));
    CHECK(ctx, has_topic(sb1.news, newspaper::NewsTopic::EconomicCrisis));
    CHECK(ctx, has_topic(sb1.news, newspaper::NewsTopic::Revolt));
    CHECK(ctx, has_topic(sb1.news, newspaper::NewsTopic::MajorConstruction));
    CHECK(ctx, has_topic(sb1.news, newspaper::NewsTopic::RankingUpdate));
    CHECK(ctx, has_topic(sb1.news, newspaper::NewsTopic::HistoricalEvent));
    CHECK(ctx, has_topic(sb1.news, newspaper::NewsTopic::TradeDisruption));

    // Verificar etiqueta explícita de evento hipotético
    bool saw_hyp = false;
    for (const auto& a : sb1.news.all_articles()) {
        if (a.topic == newspaper::NewsTopic::HistoricalEvent && a.is_hypothetical) {
            saw_hyp = (std::strstr(a.headline, "HIPOT") != nullptr);
            break;
        }
    }
    CHECK(ctx, saw_hyp);

    // Regla estricta de niebla de guerra en espionaje
    std::size_t detected_in_intel = 0U;
    std::size_t undetected_in_intel = 0U;
    for (std::size_t i = 0U; i < sb1.ai.intelligence().event_count(); ++i) {
        const auto* ev = sb1.ai.intelligence().recent_event(i);
        if (ev == nullptr) continue;
        if (ev->detected) ++detected_in_intel;
        else ++undetected_in_intel;
    }
    std::size_t esp_articles = 0U;
    for (const auto& a : sb1.news.all_articles()) {
        if (a.topic == newspaper::NewsTopic::EspionageDiscovered) {
            ++esp_articles;
            CHECK(ctx, std::strstr(a.headline, "descubierto") != nullptr);
        }
    }
    CHECK(ctx, esp_articles <= detected_in_intel);
    if (detected_in_intel > 0U) {
        CHECK(ctx, esp_articles > 0U);
    }
    if (undetected_in_intel > 0U) {
        CHECK(ctx, esp_articles < (detected_in_intel + undetected_in_intel));
    }

    // 2. Idempotencia de recolección (sin duplicados)
    const std::size_t count_before = sb1.news.article_count();
    const std::size_t added_repeat = sb1.news.collect_events_now(sb1.sim.current_time());
    CHECK_EQ(ctx, added_repeat, 0U);
    CHECK_EQ(ctx, sb1.news.article_count(), count_before);

    // 3. Centro de Alertas: solo alertas del jugador, 3 niveles y gestión de lectura
    const auto all_alerts = sb1.news.query_alerts(false, newspaper::AlertCategory::Military, false);
    CHECK(ctx, !all_alerts.empty());
    for (const auto* a : all_alerts) {
        CHECK(ctx, a->is_player_alert);
    }
    CHECK(ctx, sb1.news.unread_count_for_tier(newspaper::AlertTier::Critical) > 0U);
    const auto crit_alerts = sb1.news.query_alerts_by_tier(
        false, newspaper::AlertCategory::Military, true, newspaper::AlertTier::Critical, true);
    CHECK(ctx, !crit_alerts.empty());
    for (const auto* a : crit_alerts) {
        CHECK_EQ(ctx, a->tier, newspaper::AlertTier::Critical);
    }

    const newspaper::AlertCategory cats[5] = {
        newspaper::AlertCategory::Economy,
        newspaper::AlertCategory::Politics,
        newspaper::AlertCategory::Diplomacy,
        newspaper::AlertCategory::Military,
        newspaper::AlertCategory::Intelligence
    };
    for (const auto cat : cats) {
        const auto list = sb1.news.query_alerts(true, cat, false);
        for (const auto* a : list) {
            CHECK_EQ(ctx, a->category, cat);
            CHECK(ctx, a->is_player_alert);
        }
        if (cat != newspaper::AlertCategory::Intelligence || esp_articles > 0U) {
            CHECK(ctx, !list.empty());
        }
    }

    const std::size_t unread_initial = sb1.news.unread_alert_count();
    CHECK(ctx, unread_initial > 0U);
    const std::uint32_t first_alert_id = all_alerts.front()->article_id;
    CHECK(ctx, sb1.news.mark_article_read(first_alert_id));
    CHECK_EQ(ctx, sb1.news.unread_alert_count(), unread_initial - 1U);

    const std::size_t mil_unread_before = sb1.news.unread_count_for_category(newspaper::AlertCategory::Military);
    CHECK(ctx, mil_unread_before > 0U);
    const std::size_t mil_marked = sb1.news.mark_category_read(newspaper::AlertCategory::Military);
    CHECK_EQ(ctx, mil_marked, mil_unread_before);
    CHECK_EQ(ctx, sb1.news.unread_count_for_category(newspaper::AlertCategory::Military), 0U);
    CHECK(ctx, sb1.news.query_alerts(true, newspaper::AlertCategory::Military, true).empty());

    const std::size_t marked_rest = sb1.news.mark_all_read();
    CHECK(ctx, marked_rest > 0U);
    CHECK_EQ(ctx, sb1.news.unread_alert_count(), 0U);

    // 4. Determinismo estricto entre dos simulaciones idénticas
    NewspaperSandbox sb_a;
    NewspaperSandbox sb_b;
    CHECK(ctx, sb_a.init(9802ULL));
    CHECK(ctx, sb_b.init(9802ULL));
    trigger_rich_campaign_events(ctx, sb_a);
    trigger_rich_campaign_events(ctx, sb_b);

    CHECK_EQ(ctx, sb_a.news.compute_checksum(), sb_b.news.compute_checksum());
    CHECK_EQ(ctx, sb_a.news.edition_count(), sb_b.news.edition_count());
    CHECK_EQ(ctx, sb_a.news.article_count(), sb_b.news.article_count());
    for (std::size_t i = 0U; i < sb_a.news.article_count(); ++i) {
        CHECK(ctx, std::strcmp(sb_a.news.all_articles()[i].headline,
                               sb_b.news.all_articles()[i].headline) == 0);
    }

    // 5. Compactación de archivo y consulta de ediciones anteriores
    {
        newspaper::NewspaperConfig compact_cfg;
        compact_cfg.max_archived_articles = 20U;
        compact_cfg.max_archived_editions = 4U;

        NewspaperSandbox sb_c;
        CHECK(ctx, sb_c.init(9803ULL, compact_cfg));
        trigger_rich_campaign_events(ctx, sb_c);

        CHECK(ctx, sb_c.news.article_count() <= 20U);
        CHECK(ctx, sb_c.news.edition_count() <= 4U);
        CHECK(ctx, sb_c.news.diagnostics().articles_compacted > 0U);
        CHECK(ctx, sb_c.news.diagnostics().editions_compacted > 0U);

        const auto* oldest = sb_c.news.edition_at(0U);
        CHECK(ctx, oldest != nullptr);
        if (oldest != nullptr) {
            const std::string rep = sb_c.news.build_edition_report_es(oldest->edition_number);
            CHECK(ctx, !rep.empty());
        }
    }

    // 6. Persistencia binaria directa NEW1 v2 + contenedor IFSAV001 v3 con news_blob
    {
        std::vector<std::uint8_t> news_blob;
        CHECK(ctx, sb1.news.export_binary(news_blob));
        CHECK(ctx, !news_blob.empty());

        NewspaperSandbox sb_loaded;
        CHECK(ctx, sb_loaded.init(9801ULL));
        CHECK(ctx, sb_loaded.news.import_binary(news_blob.data(), news_blob.size()));
        CHECK_EQ(ctx, sb_loaded.news.compute_checksum(), sb1.news.compute_checksum());
        CHECK_EQ(ctx, sb_loaded.news.edition_count(), sb1.news.edition_count());
        CHECK_EQ(ctx, sb_loaded.news.article_count(), sb1.news.article_count());
        CHECK_EQ(ctx, sb_loaded.news.unread_alert_count(), 0U);

        geo::ScenarioSaveData sd;
        sd.scenario_year = 1908;
        sd.detail_level = geo::AdminDetailLevel::Admin1;
        sd.current_world_time = sb1.sim.current_time();
        CHECK(ctx, sb1.sim.export_binary(sd.sim_blob));
        CHECK(ctx, sb1.econ.export_binary(sd.econ_blob));
        CHECK(ctx, sb1.mil.export_binary(sd.mil_blob));
        CHECK(ctx, sb1.pm.export_binary(sd.prov_blob));
        CHECK(ctx, sb1.ai.diplomacy().export_binary(sd.diplomacy_blob));
        CHECK(ctx, sb1.ai.intelligence().export_binary(sd.intel_blob));
        CHECK(ctx, sb1.ai.export_binary(sd.ai_blob));
        CHECK(ctx, sb1.politics.export_binary(sd.history_blob));
        CHECK(ctx, sb1.victory.export_binary(sd.victory_blob));
        CHECK(ctx, sb1.news.export_binary(sd.news_blob));

        std::vector<std::uint8_t> file_bytes;
        CHECK(ctx, geo::save_scenario_to_memory(sd, file_bytes).is_ok());

        geo::ScenarioSaveData loaded_sd;
        CHECK(ctx, geo::load_scenario_from_memory(file_bytes.data(), file_bytes.size(), loaded_sd).is_ok());
        CHECK_EQ(ctx, loaded_sd.news_blob.size(), sd.news_blob.size());

        NewspaperSandbox sb_from_save;
        CHECK(ctx, sb_from_save.init(9801ULL));
        CHECK(ctx, sb_from_save.news.import_binary(loaded_sd.news_blob.data(), loaded_sd.news_blob.size()));
        CHECK_EQ(ctx, sb_from_save.news.compute_checksum(), sb1.news.compute_checksum());
    }

    // 7. Los 8 escenarios obligatorios de clasificación editorial y alertas
    verify_mandatory_editorial_scenarios(ctx);

    // 8. Pruebas sin interfaz gráfica del gestor de feedback visual y auditivo
    verify_feedback_manager_headless(ctx);

    // 9. Filtro de personalización de notificaciones e informes (temas, categorías, umbral, presets, v3)
    {
        NewspaperSandbox sb_f;
        CHECK(ctx, sb_f.init(9804ULL));
        trigger_rich_campaign_events(ctx, sb_f);

        const std::size_t total_unread_raw = sb_f.news.unread_alert_count();
        CHECK(ctx, total_unread_raw > 3U);
        CHECK_EQ(ctx, sb_f.news.filtered_unread_alert_count(), total_unread_raw);
        CHECK(ctx, sb_f.news.notification_preferences().is_default_all());

        // Desactivar un tema específico (p. ej. Obras estratégicas y Tratados) manteniendo Guerra y Crisis
        auto& prefs = sb_f.news.mutable_notification_preferences();
        prefs.set_topic_enabled(newspaper::NewsTopic::MajorConstruction, false);
        prefs.set_topic_enabled(newspaper::NewsTopic::Treaty, false);
        CHECK(ctx, !prefs.is_default_all());
        CHECK_EQ(ctx, prefs.enabled_topic_count(), newspaper::kNewsTopicCount - 2U);

        const auto filtered_list = sb_f.news.query_alerts_filtered(
            false, newspaper::AlertCategory::Politics, false, true);
        CHECK(ctx, filtered_list.size() <= total_unread_raw);
        for (const auto* a : filtered_list) {
            CHECK(ctx, a->topic != newspaper::NewsTopic::MajorConstruction);
            CHECK(ctx, a->topic != newspaper::NewsTopic::Treaty);
            CHECK(ctx, sb_f.news.should_notify_toast(*a));
        }

        // Activar solo categoría Militar y verificar que el resto queda silenciado en avisos y lista filtrada
        for (std::size_t c = 0U; c < newspaper::kAlertCategoryCount; ++c) {
            prefs.set_category_enabled(static_cast<newspaper::AlertCategory>(c), false);
        }
        prefs.set_category_enabled(newspaper::AlertCategory::Military, true);
        CHECK(ctx, prefs.is_category_all_enabled(newspaper::AlertCategory::Military));
        CHECK(ctx, !prefs.is_category_any_enabled(newspaper::AlertCategory::Economy));

        const auto mil_only = sb_f.news.query_alerts_filtered(
            false, newspaper::AlertCategory::Politics, false, true);
        CHECK(ctx, !mil_only.empty());
        for (const auto* a : mil_only) {
            CHECK_EQ(ctx, a->category, newspaper::AlertCategory::Military);
        }
        CHECK_EQ(ctx, sb_f.news.filtered_unread_count_for_category(newspaper::AlertCategory::Economy), 0U);
        CHECK_EQ(ctx, sb_f.news.filtered_unread_alert_count(),
                 sb_f.news.filtered_unread_count_for_category(newspaper::AlertCategory::Military));

        // Umbral mínimo Solo Críticas
        prefs.apply_preset(newspaper::NotificationPreset::CriticalOnly);
        CHECK_EQ(ctx, prefs.min_tier, newspaper::AlertTier::Critical);
        CHECK(ctx, !prefs.notify_world_headlines);
        const auto crit_only = sb_f.news.query_alerts_filtered(
            false, newspaper::AlertCategory::Politics, false, true);
        CHECK(ctx, !crit_only.empty());
        for (const auto* a : crit_only) {
            CHECK_EQ(ctx, a->tier, newspaper::AlertTier::Critical);
        }

        // Si se desactiva aplicar filtro a la lista/campana, el historial completo vuelve a listarse
        // pero los avisos emergentes (toasts) siguen respetando las preferencias del jugador
        prefs.apply_preset(newspaper::NotificationPreset::MilitaryAndCrises);
        prefs.play_sound = false;
        prefs.show_province_pulse = false;
        prefs.apply_filter_to_center = false;
        CHECK_EQ(ctx, sb_f.news.filtered_unread_alert_count(), total_unread_raw);

        newspaper::NewsArticle synthetic_treaty;
        synthetic_treaty.topic = newspaper::NewsTopic::Treaty;
        synthetic_treaty.category = newspaper::AlertCategory::Diplomacy;
        synthetic_treaty.tier = newspaper::AlertTier::Important;
        synthetic_treaty.is_player_alert = true;
        synthetic_treaty.publish_newspaper = true;
        CHECK(ctx, !sb_f.news.should_notify_toast(synthetic_treaty));

        newspaper::NewsArticle synthetic_world;
        synthetic_world.topic = newspaper::NewsTopic::WarDeclaration;
        synthetic_world.category = newspaper::AlertCategory::Diplomacy;
        synthetic_world.tier = newspaper::AlertTier::Informative;
        synthetic_world.is_player_alert = false;
        synthetic_world.publish_newspaper = true;
        synthetic_world.strategic_score = 92U;
        CHECK(ctx, !sb_f.news.should_notify_toast(synthetic_world));

        // Persistencia NEW1 v3 conserva todas las preferencias personalizadas
        prefs.apply_filter_to_center = true;
        std::vector<std::uint8_t> v3_blob;
        CHECK(ctx, sb_f.news.export_binary(v3_blob));

        NewspaperSandbox sb_f2;
        CHECK(ctx, sb_f2.init(9804ULL));
        CHECK(ctx, sb_f2.news.import_binary(v3_blob.data(), v3_blob.size()));
        const auto& p2 = sb_f2.news.notification_preferences();
        CHECK_EQ(ctx, p2.min_tier, newspaper::AlertTier::Important);
        CHECK(ctx, !p2.notify_world_headlines);
        CHECK(ctx, !p2.play_sound);
        CHECK(ctx, !p2.show_province_pulse);
        CHECK(ctx, p2.apply_filter_to_center);
        CHECK(ctx, p2.is_topic_enabled(newspaper::NewsTopic::WarDeclaration));
        CHECK(ctx, !p2.is_topic_enabled(newspaper::NewsTopic::MajorConstruction));
        CHECK_EQ(ctx, sb_f2.news.unread_alert_count(), total_unread_raw);

        // Restablecer "Todo" recupera inmediatamente todas las alertas archivadas sin pérdidas
        sb_f2.news.reset_notification_preferences();
        CHECK_EQ(ctx, sb_f2.news.filtered_unread_alert_count(), total_unread_raw);
    }
}

void test_lasso_selection_polygon_and_fill(TestContext& ctx) {
    // 1. Polígono cóncavo en forma de U invertida (debe capturar brazos y excluir el hueco central)
    const std::vector<runtime::LassoPoint> u_poly{
        {100, 100}, {200, 100}, {200, 200}, {170, 200},
        {170, 130}, {130, 130}, {130, 200}, {100, 200}
    };
    CHECK(ctx, runtime::point_in_lasso_polygon(150, 115, u_poly));
    CHECK(ctx, runtime::point_in_lasso_polygon(115, 170, u_poly));
    CHECK(ctx, runtime::point_in_lasso_polygon(185, 170, u_poly));
    CHECK(ctx, !runtime::point_in_lasso_polygon(150, 170, u_poly)); // Hueco central de la U
    CHECK(ctx, !runtime::point_in_lasso_polygon(80, 150, u_poly));  // Exterior

    // 2. Franjas horizontales del relleno por líneas de barrido (y=115: 1 franja; y=170: 2 franjas)
    std::vector<runtime::LassoSpan> spans;
    runtime::build_lasso_fill_spans(u_poly, 34, 523, 0, 959, spans);
    CHECK(ctx, !spans.empty());
    int count_y115 = 0;
    int count_y170 = 0;
    for (const auto& sp : spans) {
        CHECK(ctx, sp.y >= 34 && sp.y <= 523);
        CHECK(ctx, sp.x0 >= 0 && sp.x1 <= 959 && sp.x0 <= sp.x1);
        if (sp.y == 115) ++count_y115;
        if (sp.y == 170) ++count_y170;
    }
    CHECK_EQ(ctx, count_y115, 1);
    CHECK_EQ(ctx, count_y170, 2);

    // 3. Captura de ficha 24x24: interior, contacto con el borde y exclusión lejana
    CHECK(ctx, runtime::marker_captured_by_lasso(115, 170, u_poly, 7));
    CHECK(ctx, runtime::marker_captured_by_lasso(96, 150, u_poly, 7));   // Borde del trazo a 4 px del centro
    CHECK(ctx, !runtime::marker_captured_by_lasso(150, 170, u_poly, 7)); // Centro del hueco libre
    CHECK(ctx, !runtime::marker_captured_by_lasso(60, 150, u_poly, 7));

    // 4. Lazo autointersecante (pajarita / reloj de arena)
    const std::vector<runtime::LassoPoint> bowtie{
        {300, 100}, {380, 180}, {380, 100}, {300, 180}
    };
    CHECK(ctx, runtime::point_in_lasso_polygon(310, 140, bowtie));
    CHECK(ctx, runtime::point_in_lasso_polygon(370, 140, bowtie));
    CHECK(ctx, !runtime::point_in_lasso_polygon(340, 105, bowtie));

    // 5. Trazo recto mínimo de 2 puntos y recorte estricto al viewport del mapa
    const std::vector<runtime::LassoPoint> line2{{400, 200}, {460, 200}};
    CHECK(ctx, runtime::marker_captured_by_lasso(430, 206, line2, 7));
    CHECK(ctx, !runtime::marker_captured_by_lasso(430, 230, line2, 7));

    const std::vector<runtime::LassoPoint> clipped_poly{{-20, 10}, {40, 10}, {40, 60}, {-20, 60}};
    runtime::build_lasso_fill_spans(clipped_poly, 34, 523, 0, 959, spans);
    CHECK(ctx, !spans.empty());
    for (const auto& sp : spans) {
        CHECK(ctx, sp.y >= 34 && sp.y <= 60);
        CHECK_EQ(ctx, sp.x0, 0);
        CHECK_EQ(ctx, sp.x1, 40);
    }
}

void test_lod_rendering_levels_clustering_and_culling(TestContext& ctx) {
    // 1. Mapeo exacto de niveles de zoom (1..6) a los 5 niveles LOD
    CHECK(ctx, runtime::lod_for_zoom(1) == runtime::LodLevel::Lod4_Continental);
    CHECK(ctx, runtime::lod_for_zoom(2) == runtime::LodLevel::Lod3_Far);
    CHECK(ctx, runtime::lod_for_zoom(3) == runtime::LodLevel::Lod2_Medium);
    CHECK(ctx, runtime::lod_for_zoom(4) == runtime::LodLevel::Lod1_Close);
    CHECK(ctx, runtime::lod_for_zoom(5) == runtime::LodLevel::Lod0_VeryClose);
    CHECK(ctx, runtime::lod_for_zoom(6) == runtime::LodLevel::Lod0_VeryClose);

    // 2. Curvas progresivas de opacidad (Definitive Edition: países se atenúan al acercarse al máximo)
    CHECK_EQ(ctx, static_cast<int>(runtime::country_label_alpha(1.0f)), 220);
    CHECK_EQ(ctx, static_cast<int>(runtime::country_label_alpha(2.2f)), 220);
    CHECK(ctx, runtime::country_label_alpha(2.7f) > 0 && runtime::country_label_alpha(2.7f) < 220);
    CHECK_EQ(ctx, static_cast<int>(runtime::country_label_alpha(3.2f)), 0);
    CHECK_EQ(ctx, static_cast<int>(runtime::country_label_alpha(6.0f)), 0);

    CHECK_EQ(ctx, static_cast<int>(runtime::province_label_alpha(1.0f)), 0);
    CHECK(ctx, runtime::province_label_alpha(2.5f) > 0 && runtime::province_label_alpha(2.5f) < 255);
    CHECK_EQ(ctx, static_cast<int>(runtime::province_label_alpha(3.0f)), 255);

    CHECK_EQ(ctx, static_cast<int>(runtime::secondary_city_alpha(2.0f)), 0);
    CHECK(ctx, runtime::secondary_city_alpha(3.3f) > 0 && runtime::secondary_city_alpha(3.3f) < 255);
    CHECK_EQ(ctx, static_cast<int>(runtime::secondary_city_alpha(3.8f)), 255);

    CHECK_EQ(ctx, static_cast<int>(runtime::building_detail_alpha(2.5f)), 0);
    CHECK(ctx, runtime::building_detail_alpha(3.1f) > 0 && runtime::building_detail_alpha(3.1f) < 255);
    CHECK_EQ(ctx, static_cast<int>(runtime::building_detail_alpha(3.6f)), 255);

    CHECK_EQ(ctx, static_cast<int>(runtime::road_network_alpha(1.0f)), 0);
    CHECK_EQ(ctx, static_cast<int>(runtime::road_network_alpha(3.0f)), 0);
    CHECK(ctx, runtime::road_network_alpha(4.2f) > 0 && runtime::road_network_alpha(4.2f) < 28);
    CHECK_EQ(ctx, static_cast<int>(runtime::road_network_alpha(5.0f)), 28);

    // 3. Traducción fiel de subtipo de recurso provincial al icono del HUD/estadísticas
    CHECK(ctx, runtime::effective_map_resource(economy::ResourceId::Grain, economy::ResourceSubtype::Fish) ==
                   economy::ResourceId::Fish);
    CHECK(ctx, runtime::effective_map_resource(economy::ResourceId::Wood, economy::ResourceSubtype::Timber) ==
                   economy::ResourceId::Wood);
    CHECK(ctx, runtime::effective_map_resource(economy::ResourceId::Iron, economy::ResourceSubtype::IronOre) ==
                   economy::ResourceId::Iron);
    CHECK(ctx, runtime::effective_map_resource(economy::ResourceId::Oil, economy::ResourceSubtype::Gas) ==
                   economy::ResourceId::Gas);
    CHECK(ctx, runtime::effective_map_resource(economy::ResourceId::Money, economy::ResourceSubtype::Commerce) ==
                   economy::ResourceId::Money);

    // 4. Unidad más poderosa, resumen de blindaje y etiquetas por cada nivel LOD
    military::Army mix;
    mix.owner_nation = 1U;
    mix.domain = military::UnitDomain::Land;
    military::UnitGroup g_inf{};
    g_inf.type = military::UnitType::Infantry;
    g_inf.quantity = 12;
    g_inf.hp_total = 1200;
    military::UnitGroup g_art{};
    g_art.type = military::UnitType::Artillery;
    g_art.quantity = 3;
    g_art.hp_total = 300;
    military::UnitGroup g_tank{};
    g_tank.type = military::UnitType::Tank;
    g_tank.quantity = 2;
    g_tank.hp_total = 400;
    mix.units.push_back(g_inf);
    mix.units.push_back(g_art);
    mix.units.push_back(g_tank);

    CHECK(ctx, runtime::strongest_unit_type(mix) == military::UnitType::Tank);
    const runtime::ArmorCategorySummary sum = runtime::summarize_armor_categories(mix);
    CHECK_EQ(ctx, sum.total, 17);
    CHECK_EQ(ctx, sum.inf_light, 12);
    CHECK_EQ(ctx, sum.heavy_fire, 3);
    CHECK_EQ(ctx, sum.armored_mech, 2);

    char lbl[96] = {};
    runtime::format_lod_army_label(mix, runtime::LodLevel::Lod4_Continental, lbl, sizeof(lbl));
    CHECK(ctx, std::strcmp(lbl, "17") == 0);
    runtime::format_lod_army_label(mix, runtime::LodLevel::Lod3_Far, lbl, sizeof(lbl));
    CHECK(ctx, std::strcmp(lbl, "17") == 0);
    runtime::format_lod_army_label(mix, runtime::LodLevel::Lod2_Medium, lbl, sizeof(lbl));
    CHECK(ctx, std::strcmp(lbl, "17 [12L 2B 3P]") == 0);
    runtime::format_lod_army_label(mix, runtime::LodLevel::Lod1_Close, lbl, sizeof(lbl));
    CHECK(ctx, std::strcmp(lbl, "12Inf 3Art+") == 0);
    runtime::format_lod_army_label(mix, runtime::LodLevel::Lod0_VeryClose, lbl, sizeof(lbl));
    CHECK(ctx, std::strcmp(lbl, "12Inf 3Art 2Tan") == 0);

    // 5. Agrupación visual continental (LOD 4): combina mismo país+dominio cercanos, separa otros países/dominios
    std::vector<runtime::LodArmyInput> inputs{
        {101U, 1U, military::UnitDomain::Land, military::UnitType::Infantry, 200, 150, 10, 0, false, false, false, false},
        {102U, 1U, military::UnitDomain::Land, military::UnitType::Tank,     210, 158,  5, 0, true,  false, true,  false},
        {103U, 1U, military::UnitDomain::Land, military::UnitType::Cavalry,  360, 150,  8, 0, false, false, false, false},
        {104U, 2U, military::UnitDomain::Land, military::UnitType::Infantry, 205, 152, 12, 0, false, true,  false, false},
        {105U, 1U, military::UnitDomain::Naval, military::UnitType::Battleship, 208, 155, 2, 4, false, false, false, true}
    };
    std::vector<runtime::ContinentalArmyCluster> clusters;
    runtime::build_continental_army_clusters(inputs, 26, clusters);
    CHECK_EQ(ctx, static_cast<int>(clusters.size()), 4);
    CHECK_EQ(ctx, static_cast<int>(clusters[0].army_ids.size()), 2);
    CHECK_EQ(ctx, clusters[0].army_ids[0], 101U);
    CHECK_EQ(ctx, clusters[0].army_ids[1], 102U);
    CHECK_EQ(ctx, clusters[0].total_units, 15);
    CHECK(ctx, clusters[0].strongest_type == military::UnitType::Tank);
    CHECK(ctx, clusters[0].any_selected);
    CHECK(ctx, clusters[0].any_moving);
    CHECK_EQ(ctx, clusters[3].total_embarked, 4);
    CHECK(ctx, clusters[3].any_forced_march);

    // 6. Recorte espacial (frustum culling) en espacio mundo
    const graphics::RectF vis{100.0f, 80.0f, 200.0f, 150.0f};
    CHECK(ctx, runtime::world_bbox_visible(150.0f, 120.0f, 180.0f, 140.0f, vis, 16.0f));
    CHECK(ctx, runtime::world_bbox_visible(90.0f, 85.0f, 96.0f, 90.0f, vis, 16.0f));
    CHECK(ctx, !runtime::world_bbox_visible(20.0f, 20.0f, 60.0f, 60.0f, vis, 16.0f));
    CHECK(ctx, !runtime::world_bbox_visible(350.0f, 300.0f, 400.0f, 340.0f, vis, 16.0f));

    // 7. Etiquetas cartográficas HOI4 interiorizadas (LOD4)
    {
        world::WorldMap wm;
        wm.width = 240;
        wm.height = 140;
        wm.province_map.assign(static_cast<std::size_t>(wm.width * wm.height), world::kNoProvince);
        wm.provinces.resize(3U);
        wm.nations.resize(3U);
        for (std::uint8_t i = 0U; i < 3U; ++i) {
            wm.provinces[i].id = i;
            wm.provinces[i].nation_id = i;
            wm.nations[i].id = i;
            wm.nations[i].provinces.push_back(i);
        }
        wm.nations[0].name = "Imperio de Prueba";
        wm.nations[1].name = "Reino Alargado";
        wm.nations[2].name = "Islote";

        // Nación 0: rectángulo ancho y grande en la zona superior izquierda
        for (int y = 16; y < 76; ++y) {
            for (int x = 16; x < 126; ++x) {
                wm.province_map[static_cast<std::size_t>(y * wm.width + x)] = 0U;
            }
        }
        // Nación 1: banda diagonal alargada
        for (int y = 20; y < 125; ++y) {
            for (int x = 120; x < 230; ++x) {
                const int diag = (x - 125) - (y - 25);
                if (diag >= -16 && diag <= 16) {
                    wm.province_map[static_cast<std::size_t>(y * wm.width + x)] = 1U;
                }
            }
        }
        // Nación 2: microestado diminuto (4x4 px) que debe omitirse
        for (int y = 120; y < 124; ++y) {
            for (int x = 20; x < 24; ++x) {
                wm.province_map[static_cast<std::size_t>(y * wm.width + x)] = 2U;
            }
        }

        std::vector<runtime::Hoi4CountryLabelLayout> layouts;
        runtime::compute_hoi4_country_labels(wm, layouts);
        CHECK_EQ(ctx, static_cast<int>(layouts.size()), 3);
        CHECK(ctx, layouts[0].valid && !layouts[0].glyphs.empty());
        CHECK(ctx, layouts[0].font_scale >= 0.48f);
        for (const auto& g : layouts[0].glyphs) {
            const int gx = static_cast<int>(g.cx);
            const int gy = static_cast<int>(g.cy);
            CHECK(ctx, gx >= 16 && gx < 126 && gy >= 16 && gy < 76);
        }
        CHECK(ctx, layouts[1].valid && !layouts[1].glyphs.empty());
        CHECK(ctx, layouts[1].axis_angle_deg > 10.0f && layouts[1].axis_angle_deg < 70.0f);
        CHECK(ctx, !layouts[2].valid);
    }
}

} // namespace engine::tests

