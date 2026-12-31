#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "engine/ai/diplomacy_system.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/economy/world_market.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/world/world_types.hpp"
#include "tests/test_harness.hpp"

namespace engine::tests {

namespace {

struct BilateralRig {
    world::WorldMap world;
    simulation::SimulationManager sim;
    economy::EconomySystem econ;
    ai::DiplomaticSystem diplo;
    economy::WorldMarket market;
    std::vector<std::string> names = {"Albion", "Varenia", "Nordia", "Ostralia"};

    std::size_t provs_per_nation = 7;

    bool init(std::size_t nation_count = 3, bool enable_outmap = true, std::int64_t base_prod = 60) {
        world = world::WorldMap{};
        world.width = 40;
        world.height = 40;
        world.nations.resize(nation_count);
        world.provinces.resize(nation_count * provs_per_nation);
        std::vector<economy::ProvinceEconomy> overrides(nation_count * provs_per_nation);

        for (std::size_t i = 0; i < nation_count; ++i) {
            world.nations[i].id = static_cast<std::uint8_t>(i);
            world.nations[i].name = names[i];
            for (std::size_t k = 0; k < provs_per_nation; ++k) {
                const std::uint16_t pid = static_cast<std::uint16_t>(i * provs_per_nation + k);
                world.nations[i].provinces.push_back(pid);

                auto& p = world.provinces[pid];
                p.id = pid;
                p.name = names[i] + " P" + std::to_string(k);
                p.nation_id = static_cast<std::uint8_t>(i);
                p.is_coastal = true;
                p.area_pixels = 250;
                p.center_x = 10.0f + static_cast<float>(i) * 8.0f + static_cast<float>(k) * 0.5f;
                p.center_y = 20.0f;

                auto& pe = overrides[pid];
                pe.province_id = pid;
                pe.nation_id = static_cast<std::uint8_t>(i);
                pe.primary_resource = static_cast<economy::ResourceId>(k % economy::kTradableResourceCount);
                pe.base_production = base_prod;
                pe.modifier_pct = 100;
                pe.effective_production = base_prod;
                pe.tax_income = 200;
                pe.tax_modifier_pct = 100;
            }
        }
        // Enlazar fronteras terrestres entre todas las naciones para rutas directas de prueba.
        for (std::size_t i = 0; i < nation_count; ++i) {
            for (std::size_t j = 0; j < nation_count; ++j) {
                if (i == j) continue;
                world::ProvinceNeighbor nb{};
                nb.province_id = static_cast<std::uint16_t>(j * provs_per_nation);
                nb.border_length = 10;
                world.provinces[i * provs_per_nation].neighbors.push_back(nb);
            }
        }

        sim.initialize(simulation::SimulationConfig{});
        if (econ.initialize_with_provinces(world, sim, economy::EconomyConfig{}, overrides)) return false;
        diplo.initialize(world, sim, ai::AIConfig{});
        diplo.attach_economy(&econ);

        economy::MarketConfig mcfg{};
        mcfg.enable_outmap_nations = enable_outmap;
        std::vector<std::string> nlist(names.begin(), names.begin() + static_cast<std::ptrdiff_t>(nation_count));
        if (market.initialize(econ, sim, mcfg, &diplo, &nlist)) return false;
        market.set_diplomacy_mut(&diplo);
        market.set_geography(&world, nullptr);
        return true;
    }

    void set_res_prod_pct(std::uint8_t nid, economy::ResourceId r, std::int32_t pct) {
        const std::size_t ridx = static_cast<std::size_t>(r);
        if (ridx >= economy::kTradableResourceCount) return;
        const std::uint16_t pid = static_cast<std::uint16_t>(static_cast<std::size_t>(nid) * provs_per_nation + ridx);
        (void)econ.set_province_modifier_pct(pid, pct);
    }

    void set_stock_all(std::uint8_t nid, std::int64_t phys, std::int64_t money) {
        for (std::size_t r = 0; r < economy::kTradableResourceCount; ++r) {
            econ.set_nation_stock_safe(nid, static_cast<economy::ResourceId>(r), phys);
        }
        econ.set_nation_stock_safe(nid, economy::ResourceId::Money, money);
    }

    std::int64_t total_physical_onmap(economy::ResourceId r) const {
        std::int64_t sum = 0;
        for (std::size_t i = 0; i < econ.nation_count(); ++i) {
            sum += market.actor_stock(static_cast<std::uint16_t>(i), r);
        }
        return sum;
    }

    std::int64_t total_money_onmap() const {
        std::int64_t sum = 0;
        for (std::size_t i = 0; i < econ.nation_count(); ++i) {
            sum += market.actor_money(static_cast<std::uint16_t>(i));
        }
        return sum;
    }
};

void append_u32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<std::uint8_t>((v >> (i * 8)) & 0xFFU));
}

void append_u64(std::vector<std::uint8_t>& out, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<std::uint8_t>((v >> (i * 8)) & 0xFFU));
}

void append_i64(std::vector<std::uint8_t>& out, std::int64_t v) {
    std::uint64_t u = 0;
    std::memcpy(&u, &v, sizeof(u));
    append_u64(out, u);
}

void append_i32(std::vector<std::uint8_t>& out, std::int32_t v) {
    std::uint32_t u = 0;
    std::memcpy(&u, &v, sizeof(u));
    append_u32(out, u);
}

} // namespace

// Escenarios 1, 2, 3 y 4: Recurso por dinero, trueque puro, acuerdo permanente multi-recurso e intercambio puntual atómico.
void test_market_bilateral_barter_and_agreements(TestContext& ctx) {
    BilateralRig rig;
    CHECK(ctx, rig.init(3, false));

    // 1. Recurso por dinero (acuerdo diario con flujo neto positivo)
    rig.set_stock_all(0, 500, 1000);
    rig.set_stock_all(1, 500, 1000);
    const std::int64_t iron_0_before = rig.market.actor_stock(0, economy::ResourceId::Iron);
    const std::int64_t iron_1_before = rig.market.actor_stock(1, economy::ResourceId::Iron);
    const std::int64_t cash_0_before = rig.market.actor_money(0);
    const std::int64_t cash_1_before = rig.market.actor_money(1);

    economy::ResourceBundle a_gives{}, b_gives{};
    a_gives.set(economy::ResourceId::Iron, 10);
    b_gives.set(economy::ResourceId::Money, 150);
    std::uint64_t ag_id = 0;
    economy::TradeRejectReason rr = economy::TradeRejectReason::None;
    CHECK(ctx, rig.market.propose_trade_agreement(0, 1, a_gives, b_gives, 1, 10, 3, false, false, false, &ag_id, &rr));
    // El proponente NO puede auto-aceptar su propia oferta.
    CHECK(ctx, !rig.market.accept_trade_agreement(0, ag_id, &rr));
    CHECK(ctx, rr == economy::TradeRejectReason::NotRecipient);
    // El destinatario acepta explícitamente.
    CHECK(ctx, rig.market.accept_trade_agreement(1, ag_id, &rr));

    // Ejecutar un ciclo comercial manual (ruta 100% eficiente -> conservación exacta).
    rig.market.run_cycle_now(simulation::kSecondsPerDay);
    const std::int64_t d_iron_0 = iron_0_before - rig.market.actor_stock(0, economy::ResourceId::Iron);
    const std::int64_t d_iron_1 = rig.market.actor_stock(1, economy::ResourceId::Iron) - iron_1_before;
    const std::int64_t d_cash_0 = rig.market.actor_money(0) - cash_0_before;
    const std::int64_t d_cash_1 = cash_1_before - rig.market.actor_money(1);
    CHECK_EQ(ctx, d_iron_0, 10);
    CHECK_EQ(ctx, d_iron_1, (10LL * rig.market.compute_trade_efficiency_pct(0, 1) + 50LL) / 100LL);
    CHECK(ctx, d_iron_1 <= d_iron_0);
    CHECK_EQ(ctx, d_cash_0, 150);
    CHECK_EQ(ctx, d_cash_1, 150);      // Conservación monetaria exacta
    CHECK(ctx, rig.market.cancel_trade_agreement(0, ag_id));

    // 2. Recurso por recurso (trueque puro puntual, dinero = 0)
    economy::ResourceBundle barter_a{}, barter_b{};
    barter_a.set(economy::ResourceId::Grain, 20);
    barter_b.set(economy::ResourceId::Coal, 16);
    CHECK_EQ(ctx, barter_a.money(), 0);
    CHECK_EQ(ctx, barter_b.money(), 0);
    const std::int64_t tot_g_before = rig.total_physical_onmap(economy::ResourceId::Grain);
    const std::int64_t tot_c_before = rig.total_physical_onmap(economy::ResourceId::Coal);
    const std::int64_t tot_m_before = rig.total_money_onmap();
    std::uint64_t spot_barter_id = 0;
    CHECK(ctx, rig.market.propose_spot_exchange(0, 1, barter_a, barter_b, 5, false, &spot_barter_id, &rr));
    CHECK(ctx, rig.market.accept_spot_exchange(1, spot_barter_id, &rr));
    CHECK_EQ(ctx, rig.total_physical_onmap(economy::ResourceId::Grain), tot_g_before);
    CHECK_EQ(ctx, rig.total_physical_onmap(economy::ResourceId::Coal), tot_c_before);
    CHECK_EQ(ctx, rig.total_money_onmap(), tot_m_before);

    // 3. Acuerdo diario multi-recurso (10 Hierro <-> 5 Carbón + 100 Dinero)
    economy::ResourceBundle mr_a{}, mr_b{};
    mr_a.set(economy::ResourceId::Iron, 10);
    mr_b.set(economy::ResourceId::Coal, 5);
    mr_b.set(economy::ResourceId::Money, 100);
    const std::int64_t tot_i_b = rig.total_physical_onmap(economy::ResourceId::Iron);
    const std::int64_t tot_c_b = rig.total_physical_onmap(economy::ResourceId::Coal);
    const std::int64_t tot_m_b = rig.total_money_onmap();
    std::uint64_t mr_id = 0;
    CHECK(ctx, rig.market.propose_trade_agreement(0, 1, mr_a, mr_b, 1, 0, 4, false, false, false, &mr_id, &rr));
    CHECK(ctx, rig.market.accept_trade_agreement(1, mr_id, &rr));
    rig.market.run_cycle_now(simulation::kSecondsPerDay * 2);
    CHECK(ctx, rig.total_physical_onmap(economy::ResourceId::Iron) <= tot_i_b);
    CHECK(ctx, rig.total_physical_onmap(economy::ResourceId::Coal) <= tot_c_b);
    CHECK_EQ(ctx, rig.total_money_onmap(), tot_m_b);

    // 4. Intercambio puntual multi-recurso atómico
    economy::ResourceBundle sp_a{}, sp_b{};
    sp_a.set(economy::ResourceId::Wood, 25);
    sp_a.set(economy::ResourceId::Fish, 15);
    sp_b.set(economy::ResourceId::Oil, 10);
    sp_b.set(economy::ResourceId::Money, 120);
    std::uint64_t sp_id = 0;
    CHECK(ctx, rig.market.propose_spot_exchange(0, 1, sp_a, sp_b, 5, false, &sp_id, &rr));
    CHECK(ctx, rig.market.accept_spot_exchange(1, sp_id, &rr));
    const auto* sp_rec = rig.market.find_spot_offer(sp_id);
    CHECK(ctx, sp_rec != nullptr && sp_rec->state == economy::SpotExchangeState::Executed);
}

// Escenarios 5, 6 y 7: Sin stock puntual, sin dinero (atomicidad), doble compromiso y suspensión por pérdida de excedente diario.
void test_market_shortage_atomicity_and_critical_reserves(TestContext& ctx) {
    BilateralRig rig;
    CHECK(ctx, rig.init(3, false));
    rig.set_stock_all(0, 500, 1000);
    rig.set_stock_all(1, 500, 1000);

    economy::TradeRejectReason rr = economy::TradeRejectReason::None;

    // 5. Exportador sin existencias suficientes en intercambio puntual (protege reserva crítica)
    rig.econ.set_nation_stock_safe(0, economy::ResourceId::Iron, 20);
    economy::ResourceBundle too_much{}, ret_m{};
    too_much.set(economy::ResourceId::Iron, 50);
    ret_m.set(economy::ResourceId::Money, 500);
    std::uint64_t bad_id = 0;
    CHECK(ctx, !rig.market.propose_spot_exchange(0, 1, too_much, ret_m, 5, false, &bad_id, &rr));
    CHECK(ctx, rr == economy::TradeRejectReason::InsufficientStock ||
               rr == economy::TradeRejectReason::CriticalReserveProtected);

    // 6. Importador sin dinero -> operación atómica rechazada sin transferencia parcial
    rig.econ.set_nation_stock_safe(0, economy::ResourceId::Iron, 500);
    rig.econ.set_nation_stock_safe(1, economy::ResourceId::Money, 500);
    economy::ResourceBundle give_i{}, pay_m{};
    give_i.set(economy::ResourceId::Iron, 10);
    pay_m.set(economy::ResourceId::Money, 300);
    std::uint64_t at_id = 0;
    CHECK(ctx, rig.market.propose_spot_exchange(0, 1, give_i, pay_m, 5, false, &at_id, &rr));
    // Vaciar la caja de la nación 1 antes de aceptar
    rig.econ.set_nation_stock_safe(1, economy::ResourceId::Money, 20);
    const std::int64_t i0_pre = rig.market.actor_stock(0, economy::ResourceId::Iron);
    const std::int64_t i1_pre = rig.market.actor_stock(1, economy::ResourceId::Iron);
    const std::int64_t m0_pre = rig.market.actor_money(0);
    const std::int64_t m1_pre = rig.market.actor_money(1);
    CHECK(ctx, !rig.market.accept_spot_exchange(1, at_id, &rr));
    CHECK(ctx, rr == economy::TradeRejectReason::InsufficientFunds);
    CHECK_EQ(ctx, rig.market.actor_stock(0, economy::ResourceId::Iron), i0_pre);
    CHECK_EQ(ctx, rig.market.actor_stock(1, economy::ResourceId::Iron), i1_pre);
    CHECK_EQ(ctx, rig.market.actor_money(0), m0_pre);
    CHECK_EQ(ctx, rig.market.actor_money(1), m1_pre);

    // 7. Prevención de doble compromiso del excedente diario y suspensión automática al caer el flujo
    rig.set_stock_all(0, 50000, 1000);
    rig.set_stock_all(1, 400, 1000);
    rig.set_stock_all(2, 400, 1000);
    const std::int64_t sur_i = rig.market.available_daily_export_surplus(0, economy::ResourceId::Iron);
    CHECK(ctx, sur_i >= 20);
    // Comprometer casi todo el excedente diario (dejando menos de 15 disponibles)
    const std::int64_t first_amt = sur_i - 5;
    economy::ResourceBundle c1{}, c1_ret{};
    c1.set(economy::ResourceId::Iron, first_amt);
    c1_ret.set(economy::ResourceId::Money, 150);
    std::uint64_t id_c1 = 0, id_c2 = 0;
    CHECK(ctx, rig.market.propose_trade_agreement(0, 1, c1, c1_ret, 1, 0, 3, false, false, false, &id_c1, &rr));
    CHECK(ctx, rig.market.accept_trade_agreement(1, id_c1, &rr));

    // Intentar comprometer otros 15/día falla por excedente diario insuficiente (aunque haya 50.000 en stockpile).
    economy::ResourceBundle c2{};
    c2.set(economy::ResourceId::Iron, 15);
    CHECK(ctx, !rig.market.propose_trade_agreement(0, 2, c2, c1_ret, 1, 0, 3, false, false, false, &id_c2, &rr));
    CHECK(ctx, rr == economy::TradeRejectReason::InsufficientDailySurplus);

    // Si la nación pierde su producción diaria después, el contrato se suspende SIN drenar el stockpile de 50.000
    rig.set_res_prod_pct(0, economy::ResourceId::Iron, 0);
    const std::int64_t i1_before_miss = rig.market.actor_stock(1, economy::ResourceId::Iron);
    const std::int64_t i0_before_miss = rig.market.actor_stock(0, economy::ResourceId::Iron);
    rig.market.run_cycle_now(simulation::kSecondsPerDay * 2);
    CHECK_EQ(ctx, rig.market.actor_stock(1, economy::ResourceId::Iron), i1_before_miss);
    CHECK_EQ(ctx, rig.market.actor_stock(0, economy::ResourceId::Iron), i0_before_miss);
    const auto* ag = rig.market.find_agreement(id_c1);
    CHECK(ctx, ag != nullptr && ag->cycles_missed >= 1U);
    CHECK(ctx, ag->state == economy::ContractState::SuspendedShortage);
}

// Escenarios 8, 9, 10, 11 y 12: Eficiencia reducida, bloqueo marítimo, embargo, guerra y ciclo de vida completo.
void test_market_efficiency_restrictions_and_lifecycle(TestContext& ctx) {
    BilateralRig rig;
    CHECK(ctx, rig.init(3, true));
    rig.set_stock_all(0, 800, 2000);
    rig.set_stock_all(1, 800, 2000);
    rig.set_stock_all(2, 800, 2000);

    economy::TradeRejectReason rr = economy::TradeRejectReason::None;

    // 8. Eficiencia reducida por restricción comercial: exportador entrega 20/d completos, importador recibe según eficiencia (sin crear recursos).
    economy::ResourceBundle ga{}, gb{};
    ga.set(economy::ResourceId::Coal, 20);
    gb.set(economy::ResourceId::Money, 200);
    std::uint64_t ag_eff = 0;
    CHECK(ctx, rig.market.propose_trade_agreement(0, 1, ga, gb, 1, 0, 3, false, false, false, &ag_eff, &rr));
    CHECK(ctx, rig.market.accept_trade_agreement(1, ag_eff, &rr));
    CHECK(ctx, rig.market.set_trade_restriction(0, 1, true));
    const std::int32_t eff_r = rig.market.compute_trade_efficiency_pct(0, 1);
    CHECK(ctx, eff_r > 0 && eff_r < 100);
    const std::int64_t c0_b = rig.market.actor_stock(0, economy::ResourceId::Coal);
    const std::int64_t c1_b = rig.market.actor_stock(1, economy::ResourceId::Coal);
    rig.market.run_cycle_now(simulation::kSecondsPerDay);
    const std::int64_t shipped = c0_b - rig.market.actor_stock(0, economy::ResourceId::Coal);
    const std::int64_t received = rig.market.actor_stock(1, economy::ResourceId::Coal) - c1_b;
    CHECK_EQ(ctx, shipped, 20);
    CHECK_EQ(ctx, received, (20LL * eff_r + 50LL) / 100LL);
    CHECK(ctx, received > 0 && received < shipped);
    CHECK(ctx, rig.market.set_trade_restriction(0, 1, false));

    // 9. Bloqueo marítimo contra país Outmap (solo marítimo) -> suspende contrato
    const auto* om0 = rig.market.outmap_nation(0);
    CHECK(ctx, om0 != nullptr && om0->is_maritime_only);
    const std::uint16_t om_actor = om0->actor_id;
    rig.market.set_outmap_stock_safe(0, economy::ResourceId::Grain, 600);
    rig.market.set_outmap_money_safe(0, 2000);
    economy::ResourceBundle om_buy{}, om_pay{};
    om_buy.set(economy::ResourceId::Money, 120);
    om_pay.set(economy::ResourceId::Grain, 8);
    std::uint64_t ag_om = 0;
    CHECK(ctx, rig.market.propose_trade_agreement(0, om_actor, om_buy, om_pay, 1, 0, 3, false, false, false, &ag_om, &rr));
    CHECK(ctx, rig.market.accept_trade_agreement(om_actor, ag_om, &rr));
    CHECK(ctx, rig.market.set_maritime_blockade(0, om_actor, true));
    CHECK(ctx, rig.market.find_agreement(ag_om) != nullptr &&
               rig.market.find_agreement(ag_om)->state == economy::ContractState::SuspendedBlockade);
    CHECK(ctx, rig.market.restriction_between(0, om_actor) == economy::TradeRestrictionKind::MaritimeBlockade);
    CHECK(ctx, rig.market.set_maritime_blockade(0, om_actor, false));
    CHECK(ctx, rig.market.resume_trade_agreement(0, ag_om, &rr));

    // 10. Embargo bilateral -> suspende contrato y bloquea nuevas propuestas
    CHECK(ctx, rig.market.set_embargo(0, 1, true));
    CHECK(ctx, rig.market.find_agreement(ag_eff)->state == economy::ContractState::SuspendedEmbargo);
    CHECK(ctx, !rig.market.propose_spot_exchange(0, 1, ga, gb, 5, false, nullptr, &rr));
    CHECK(ctx, rr == economy::TradeRejectReason::EmbargoBlocked);
    CHECK(ctx, rig.market.set_embargo(0, 1, false));
    CHECK(ctx, rig.market.resume_trade_agreement(0, ag_eff, &rr));

    // 11. Guerra entre socios -> suspensión por guerra sincronizada con DiplomaticSystem
    rig.diplo.declare_war(0, 1, true, "crisis fronteriza");
    rig.market.run_cycle_now(simulation::kSecondsPerDay * 2);
    CHECK(ctx, rig.market.find_agreement(ag_eff)->state == economy::ContractState::SuspendedWar);
    CHECK(ctx, rig.market.is_war_blocked(0, 1));
    std::uint32_t peace_pid = 0;
    CHECK(ctx, rig.diplo.propose_agreement(0, 1, ai::DiplomaticProposalKind::Peace, "armisticio", &peace_pid));
    CHECK(ctx, rig.diplo.accept_proposal(peace_pid, "armisticio firmado"));
    CHECK(ctx, rig.market.resume_trade_agreement(0, ag_eff, &rr));

    // 12. Ciclo de vida completo: modificar (renegociar), suspender, reanudar, rechazar, cancelar y expirar
    economy::ResourceBundle mod_a{}, mod_b{};
    mod_a.set(economy::ResourceId::Coal, 12);
    mod_b.set(economy::ResourceId::Money, 140);
    std::uint64_t mod_id = 0;
    CHECK(ctx, rig.market.modify_trade_agreement(0, ag_eff, mod_a, mod_b, 1, 2, 5, &mod_id, &rr));
    CHECK(ctx, rig.market.accept_trade_agreement(1, mod_id, &rr));
    CHECK(ctx, rig.market.find_agreement(ag_eff)->state == economy::ContractState::Modified);
    CHECK(ctx, rig.market.find_agreement(mod_id)->state == economy::ContractState::Active);
    CHECK(ctx, rig.market.suspend_trade_agreement(0, mod_id, economy::ContractState::SuspendedLogistics, "pausa"));
    CHECK(ctx, rig.market.find_agreement(mod_id)->state == economy::ContractState::SuspendedLogistics);
    CHECK(ctx, rig.market.resume_trade_agreement(0, mod_id, &rr));
    // Expirar tras 2 días
    rig.market.run_cycle_now(rig.market.find_agreement(mod_id)->expires_at + simulation::kSecondsPerDay);
    CHECK(ctx, rig.market.find_agreement(mod_id)->state == economy::ContractState::Expired);
    // Rechazar propuesta
    std::uint64_t rej_id = 0;
    CHECK(ctx, rig.market.propose_trade_agreement(0, 2, ga, gb, 1, 0, 2, false, false, false, &rej_id, &rr));
    CHECK(ctx, rig.market.reject_trade_agreement(2, rej_id, "desfavorable"));
    CHECK(ctx, rig.market.find_agreement(rej_id)->state == economy::ContractState::Rejected);
}

// Escenarios 13, 14 y 15: Outmap exportador/importador con reservas finitas + prioridad y múltiples operaciones simultáneas.
void test_market_outmap_and_multi_simultaneous(TestContext& ctx) {
    BilateralRig rig;
    CHECK(ctx, rig.init(3, true));
    rig.set_stock_all(0, 500, 3000);
    rig.set_stock_all(1, 500, 3000);
    rig.set_stock_all(2, 500, 3000);

    const auto* om = rig.market.outmap_nation(0);
    CHECK(ctx, om != nullptr);
    const std::uint16_t om_actor = om->actor_id;

    // 13. Outmap como exportador (reservas finitas)
    rig.market.set_outmap_stock_safe(0, economy::ResourceId::Oil, 200);
    rig.market.set_outmap_money_safe(0, 500);
    const std::int64_t om_oil_0 = rig.market.actor_stock(om_actor, economy::ResourceId::Oil);
    const std::int64_t n0_oil_0 = rig.market.actor_stock(0, economy::ResourceId::Oil);
    economy::ResourceBundle pay0{}, get_oil{};
    pay0.set(economy::ResourceId::Money, 200);
    get_oil.set(economy::ResourceId::Oil, 10);
    std::uint64_t sp_exp = 0;
    economy::TradeRejectReason rr = economy::TradeRejectReason::None;
    CHECK(ctx, rig.market.propose_spot_exchange(0, om_actor, pay0, get_oil, 5, false, &sp_exp, &rr));
    CHECK(ctx, rig.market.accept_spot_exchange(om_actor, sp_exp, &rr));
    const std::int32_t om_eff = rig.market.compute_trade_efficiency_pct(0, om_actor);
    CHECK(ctx, rig.market.actor_stock(0, economy::ResourceId::Oil) > n0_oil_0);
    CHECK_EQ(ctx, om_oil_0 - rig.market.actor_stock(om_actor, economy::ResourceId::Oil),
             (10LL * om_eff + 50LL) / 100LL);

    // 14. Outmap como importador (reservas finitas)
    const std::int64_t om_money_pre = rig.market.actor_money(om_actor);
    const std::int64_t n1_money_pre = rig.market.actor_money(1);
    economy::ResourceBundle sell_iron{}, om_pays{};
    sell_iron.set(economy::ResourceId::Iron, 10);
    om_pays.set(economy::ResourceId::Money, 150);
    std::uint64_t sp_imp = 0;
    CHECK(ctx, rig.market.propose_spot_exchange(1, om_actor, sell_iron, om_pays, 5, false, &sp_imp, &rr));
    CHECK(ctx, rig.market.accept_spot_exchange(om_actor, sp_imp, &rr));
    CHECK_EQ(ctx, om_money_pre - rig.market.actor_money(om_actor), 150);
    CHECK_EQ(ctx, rig.market.actor_money(1) - n1_money_pre, 150);

    // 15. Múltiples operaciones simultáneas con orden determinista por prioridad y conservación global
    rig.set_stock_all(0, 600, 3000);
    rig.set_stock_all(1, 600, 3000);
    rig.set_stock_all(2, 600, 3000);
    const std::int64_t tot_w_b = rig.total_physical_onmap(economy::ResourceId::Wood);
    const std::int64_t tot_g_b = rig.total_physical_onmap(economy::ResourceId::Grain);
    const std::int64_t tot_m_b = rig.total_money_onmap();

    economy::ResourceBundle w10{}, m100{}, g12{}, m120{};
    w10.set(economy::ResourceId::Wood, 10);
    m100.set(economy::ResourceId::Money, 100);
    g12.set(economy::ResourceId::Grain, 12);
    m120.set(economy::ResourceId::Money, 120);

    std::uint64_t a_low = 0, a_high = 0, a_barter = 0;
    CHECK(ctx, rig.market.propose_trade_agreement(0, 1, w10, m100, 1, 0, 1, false, false, false, &a_low, &rr));
    CHECK(ctx, rig.market.accept_trade_agreement(1, a_low, &rr));
    CHECK(ctx, rig.market.propose_trade_agreement(0, 2, g12, m120, 1, 0, 5, false, false, false, &a_high, &rr));
    CHECK(ctx, rig.market.accept_trade_agreement(2, a_high, &rr));
    CHECK(ctx, rig.market.propose_trade_agreement(1, 2, w10, g12, 1, 0, 3, false, false, false, &a_barter, &rr));
    CHECK(ctx, rig.market.accept_trade_agreement(2, a_barter, &rr));

    rig.market.run_cycle_now(simulation::kSecondsPerDay);
    CHECK(ctx, rig.total_physical_onmap(economy::ResourceId::Wood) <= tot_w_b);
    CHECK(ctx, rig.total_physical_onmap(economy::ResourceId::Grain) <= tot_g_b);
    CHECK_EQ(ctx, rig.total_money_onmap(), tot_m_b);
    CHECK(ctx, rig.market.delivery_log_count() >= 3U);
}

// Escenario 16: Persistencia binaria MKT1 v8 round-trip exacta + migración segura desde v6 heredado.
void test_market_persistence_v7_and_v6_migration(TestContext& ctx) {
    BilateralRig rig_a, rig_b;
    CHECK(ctx, rig_a.init(3, true));
    CHECK(ctx, rig_b.init(3, true));

    rig_a.set_stock_all(0, 500, 1500);
    rig_a.set_stock_all(1, 500, 1500);
    economy::ResourceBundle ga{}, gb{};
    ga.set(economy::ResourceId::Iron, 10);
    gb.set(economy::ResourceId::Coal, 5);
    gb.set(economy::ResourceId::Money, 100);
    std::uint64_t ag_id = 0;
    CHECK(ctx, rig_a.market.propose_trade_agreement(0, 1, ga, gb, 1, 30, 4, false, false, false, &ag_id));
    CHECK(ctx, rig_a.market.accept_trade_agreement(1, ag_id));
    CHECK(ctx, rig_a.market.set_trade_restriction(0, 2, true));
    rig_a.market.run_cycle_now(simulation::kSecondsPerDay);

    std::vector<std::uint8_t> blob;
    CHECK(ctx, rig_a.market.export_binary(blob));
    CHECK(ctx, !blob.empty());
    CHECK(ctx, rig_b.market.import_binary(blob.data(), blob.size()));
    CHECK_EQ(ctx, rig_b.market.compute_checksum(), rig_a.market.compute_checksum());
    CHECK(ctx, rig_b.market.is_restricted(0, 2));
    CHECK_EQ(ctx, rig_b.market.active_agreement_count_for(0), rig_a.market.active_agreement_count_for(0));

    // Migración segura desde esquema heredado v6 (bolsa antigua): conserva naciones y borra órdenes/banco neutro.
    std::vector<std::uint8_t> v6;
    append_u32(v6, 0x31544B4DU); // "MKT1"
    append_u32(v6, 6U);          // versión heredada
    append_u32(v6, 3U);          // onmap_count
    append_u64(v6, 5ULL);        // last_applied_cycle
    append_u64(v6, 6ULL);        // next_cycle_number
    append_u64(v6, 10ULL);       // next_order_id (descartado)
    append_u64(v6, 20ULL);       // next_trade_id
    append_u32(v6, 0U);          // order_count
    append_u32(v6, 0U);          // trade_count
    append_u32(v6, 0U);          // alert_count
    append_i64(v6, 0);           // neutral_cash (descartado)
    for (std::size_t r = 0; r < economy::kTradableResourceCount; ++r) {
        append_i64(v6, 12);      // price_state antiguo
        append_i64(v6, 0);
        append_i64(v6, 0);
        append_i64(v6, 0);
        append_i64(v6, 0);
        append_i64(v6, 0);
        append_i32(v6, 0);
        append_i32(v6, 0);
        append_i32(v6, 0);
    }
    BilateralRig rig_mig;
    CHECK(ctx, rig_mig.init(3, true));
    CHECK(ctx, rig_mig.market.import_binary(v6.data(), v6.size()));
    CHECK_EQ(ctx, rig_mig.market.agreements().size(), 0U);
    CHECK_EQ(ctx, rig_mig.market.spot_offers().size(), 0U);
}

// Prueba adicional: evaluación diplomática y de valor (no auto-acepta ofertas ruinosas).
void test_market_evaluation_and_no_auto_accept(TestContext& ctx) {
    BilateralRig rig;
    CHECK(ctx, rig.init(3, true));
    rig.set_stock_all(0, 600, 2000);
    rig.set_stock_all(1, 600, 2000);

    economy::ResourceBundle unfair_give{}, unfair_recv{};
    unfair_give.set(economy::ResourceId::Grain, 1);
    unfair_recv.set(economy::ResourceId::Oil, 50);
    const auto ev_bad = rig.market.evaluate_proposal(1, 0, unfair_recv, unfair_give, false, 1);
    CHECK(ctx, !ev_bad.acceptable);
    CHECK(ctx, ev_bad.score < 0);

    // Con immediate_ai_eval = true, el destinatario rechaza automáticamente la oferta ruinosa.
    std::uint64_t oid = 0;
    economy::TradeRejectReason rr = economy::TradeRejectReason::None;
    CHECK(ctx, !rig.market.propose_spot_exchange(0, 1, unfair_give, unfair_recv, 5, true, &oid, &rr));
    CHECK(ctx, rr == economy::TradeRejectReason::PartnerDeclined);

    // En propuesta manual (immediate_ai_eval = false), queda en estado Proposed esperando decisión explícita.
    CHECK(ctx, rig.market.propose_spot_exchange(0, 1, unfair_give, unfair_recv, 5, false, &oid, &rr));
    CHECK(ctx, rig.market.find_spot_offer(oid)->state == economy::SpotExchangeState::Proposed);
}

// Prompt 3: 12 escenarios completos de automatización comercial, Outmap, ayuda aliada,
// anti-bucle, prioridad de contratos, reemplazo de proveedor y persistencia MKT1 v8.
void test_market_prompt3_twelve_autonomous_scenarios(TestContext& ctx) {
    // 1. País con excedente diario de recursos exporta automáticamente usando flujo diario.
    {
        BilateralRig rig;
        CHECK(ctx, rig.init(3, false));
        rig.set_stock_all(0, 600, 1200);
        rig.set_stock_all(1, 600, 2500);
        rig.set_stock_all(2, 600, 1200);
        rig.set_res_prod_pct(0, economy::ResourceId::Iron, 200);
        rig.set_res_prod_pct(1, economy::ResourceId::Iron, 0);
        rig.econ.set_nation_stock_safe(1, economy::ResourceId::Iron, 10);
        CHECK(ctx, rig.market.set_trade_auto_initiate(0, true));
        CHECK(ctx, rig.market.set_trade_auto_initiate(1, true));

        std::array<economy::ResourceTradeAssessment, economy::kTradableResourceCount> assess0 = {};
        CHECK(ctx, rig.market.assess_actor_resources(0, false, assess0));
        const std::size_t idx_i = static_cast<std::size_t>(economy::ResourceId::Iron);
        CHECK(ctx, assess0[idx_i].export_surplus > 0);
        CHECK(ctx, assess0[idx_i].recommended_intent == economy::ResourceTradeIntent::Export);

        const auto sum0 = rig.market.run_autonomous_trade_for_actor(0, simulation::kSecondsPerDay);
        CHECK(ctx, sum0.proposals_sent >= 1 || rig.market.active_agreement_count_for(0) >= 1U);
        CHECK(ctx, rig.market.committed_daily_export(0, economy::ResourceId::Iron, true) > 0);
    }

    // 2. País con déficit monetario prioriza exportaciones de excedentes diarios y mejora caja sin dinero gratuito.
    {
        BilateralRig rig;
        CHECK(ctx, rig.init(3, false));
        rig.set_stock_all(0, 700, 45);
        rig.set_res_prod_pct(0, economy::ResourceId::Oil, 220);
        rig.set_res_prod_pct(0, economy::ResourceId::Coal, 220);
        rig.set_stock_all(1, 400, 5000);
        rig.set_res_prod_pct(1, economy::ResourceId::Oil, 0);
        rig.set_res_prod_pct(1, economy::ResourceId::Coal, 0);
        rig.econ.set_nation_stock_safe(1, economy::ResourceId::Oil, 10);
        rig.econ.set_nation_stock_safe(1, economy::ResourceId::Coal, 10);
        CHECK(ctx, rig.market.set_trade_auto_initiate(0, true));
        CHECK(ctx, rig.market.set_trade_auto_initiate(1, true));

        rig.market.run_cycle_now(simulation::kSecondsPerDay);
        rig.market.run_cycle_now(simulation::kSecondsPerDay * 2LL);
        rig.market.run_cycle_now(simulation::kSecondsPerDay * 3LL);
        CHECK(ctx, rig.market.net_daily_trade_money(0) >= 0);
        CHECK(ctx, rig.market.decision_log_count() >= 1U);
    }

    // 3. País con déficit alimentario pasa a Importar/Priorizar reserva y asegura grano diario.
    {
        BilateralRig rig;
        CHECK(ctx, rig.init(3, false));
        rig.set_stock_all(0, 500, 3500);
        rig.set_res_prod_pct(0, economy::ResourceId::Grain, 0);
        rig.set_res_prod_pct(0, economy::ResourceId::Fish, 0);
        rig.econ.set_nation_stock_safe(0, economy::ResourceId::Grain, 5);
        rig.econ.set_nation_stock_safe(0, economy::ResourceId::Fish, 5);
        rig.set_stock_all(1, 500, 2000);
        rig.set_res_prod_pct(1, economy::ResourceId::Grain, 220);
        rig.set_stock_all(2, 500, 2000);
        CHECK(ctx, rig.market.set_trade_auto_initiate(0, true));
        CHECK(ctx, rig.market.set_trade_auto_initiate(1, true));
        CHECK(ctx, rig.market.set_trade_auto_initiate(2, true));

        const std::size_t idx_g = static_cast<std::size_t>(economy::ResourceId::Grain);
        std::array<economy::ResourceTradeAssessment, economy::kTradableResourceCount> assess0 = {};
        CHECK(ctx, rig.market.assess_actor_resources(0, false, assess0));
        CHECK(ctx, assess0[idx_g].import_need > 0);
        CHECK(ctx, assess0[idx_g].critical_shortage);

        CHECK(ctx, rig.market.update_dynamic_policy_for_actor(0, simulation::kSecondsPerDay, false, false, true));
        const auto* pol0 = rig.market.trade_policy(0);
        CHECK(ctx, pol0 != nullptr && !pol0->rules[idx_g].allow_export);
        CHECK(ctx, pol0->rules[idx_g].allow_import);

        (void)rig.market.run_autonomous_trade_for_actor(0, simulation::kSecondsPerDay * 2LL);
        CHECK(ctx, rig.market.committed_daily_import(0, economy::ResourceId::Grain) > 0);
    }

    // 4 & 5. País industrial dependiente de materias primas + País con exceso diario de carbón/hierro.
    {
        BilateralRig rig;
        CHECK(ctx, rig.init(3, false));
        rig.set_stock_all(0, 300, 4000);
        rig.set_res_prod_pct(0, economy::ResourceId::Coal, 0);
        rig.set_res_prod_pct(0, economy::ResourceId::Iron, 0);
        rig.econ.set_nation_stock_safe(0, economy::ResourceId::Coal, 8);
        rig.econ.set_nation_stock_safe(0, economy::ResourceId::Iron, 8);
        rig.set_stock_all(1, 600, 1500);
        rig.set_res_prod_pct(1, economy::ResourceId::Coal, 220);
        rig.set_res_prod_pct(1, economy::ResourceId::Iron, 220);
        rig.set_stock_all(2, 600, 1500);
        CHECK(ctx, rig.market.set_trade_auto_initiate(0, true));
        CHECK(ctx, rig.market.set_trade_auto_initiate(1, true));
        CHECK(ctx, rig.market.set_trade_auto_initiate(2, true));

        CHECK(ctx, rig.market.update_dynamic_policy_for_actor(1, simulation::kSecondsPerDay, false, false, true));
        const std::size_t idx_c = static_cast<std::size_t>(economy::ResourceId::Coal);
        CHECK(ctx, rig.market.trade_policy(1)->rules[idx_c].intent == economy::ResourceTradeIntent::Export);

        (void)rig.market.run_autonomous_trade_for_actor(0, simulation::kSecondsPerDay * 2LL);
        CHECK(ctx, rig.market.committed_daily_import(0, economy::ResourceId::Coal) > 0);
        CHECK(ctx, rig.market.committed_daily_import(0, economy::ResourceId::Iron) > 0);
    }

    // 6. País en guerra: acopio estratégico, bloqueo con enemigo y comercio con neutral.
    {
        BilateralRig rig;
        CHECK(ctx, rig.init(3, false));
        rig.set_stock_all(0, 12, 3000);
        rig.set_stock_all(1, 2200, 2000);
        rig.set_stock_all(2, 2200, 2000);
        CHECK(ctx, rig.diplo.declare_war(0, 2, true, "Conflicto estratégico"));
        CHECK(ctx, rig.market.set_trade_auto_initiate(0, true));

        CHECK(ctx, rig.market.update_dynamic_policy_for_actor(0, simulation::kSecondsPerDay, true, false, true));
        const auto* pol0 = rig.market.trade_policy(0);
        const std::size_t idx_o = static_cast<std::size_t>(economy::ResourceId::Oil);
        CHECK(ctx, pol0->rules[idx_o].intent == economy::ResourceTradeIntent::PrioritizeStrategic ||
                   pol0->rules[idx_o].intent == economy::ResourceTradeIntent::Stockpile);
        const auto cand_enemy = rig.market.score_partner_for_trade(0, 2, economy::ResourceId::Iron, true, 10, simulation::kSecondsPerDay);
        const auto cand_neut  = rig.market.score_partner_for_trade(0, 1, economy::ResourceId::Iron, true, 10, simulation::kSecondsPerDay);
        CHECK(ctx, !cand_enemy.eligible);
        CHECK(ctx, cand_neut.eligible);
        CHECK(ctx, cand_neut.total_score > cand_enemy.total_score);
    }

    // 7. País con bloqueo marítimo: cae eficiencia, se suspende/cancela el contrato ineficiente.
    {
        BilateralRig rig;
        CHECK(ctx, rig.init(3, false));
        for (std::size_t p = 0; p < rig.world.provinces.size(); ++p) {
            if (rig.world.provinces[p].nation_id == 0 || rig.world.provinces[p].nation_id == 1) {
                rig.world.provinces[p].neighbors.clear();
            }
        }
        rig.market.invalidate_route_cache();
        rig.set_stock_all(0, 1500, 2000);
        rig.set_stock_all(1, 1500, 2000);

        economy::ResourceBundle g{}, r{};
        g.set(economy::ResourceId::Wood, 12);
        r.set(economy::ResourceId::Money, 120);
        std::uint64_t ag = 0;
        CHECK(ctx, rig.market.propose_trade_agreement(0, 1, g, r, 1, 0, 3, true, false, false, &ag));
        CHECK(ctx, rig.market.accept_trade_agreement(1, ag));
        CHECK(ctx, rig.market.set_maritime_blockade(2, 0, true));
        CHECK(ctx, rig.market.set_trade_auto_initiate(0, true));
        CHECK(ctx, rig.market.set_trade_auto_initiate(1, true));

        rig.market.run_cycle_now(simulation::kSecondsPerDay);
        const auto* ag_p = rig.market.find_agreement(ag);
        CHECK(ctx, ag_p != nullptr);
        CHECK(ctx, !ag_p->active);
        CHECK(ctx, ag_p->state == economy::ContractState::SuspendedBlockade ||
                   ag_p->state == economy::ContractState::Cancelled);
    }

    // 8. Múltiples contratos con prioridad: prioridad 5 liquida antes que prioridad 1 cuando cae el excedente diario.
    {
        BilateralRig rig;
        CHECK(ctx, rig.init(3, false));
        rig.set_stock_all(0, 500, 1500);
        rig.set_stock_all(1, 500, 1500);
        rig.set_stock_all(2, 500, 1500);

        economy::ResourceBundle give{}, recv{};
        give.set(economy::ResourceId::Iron, 20);
        recv.set(economy::ResourceId::Money, 250);
        std::uint64_t ag_low = 0, ag_high = 0;
        CHECK(ctx, rig.market.propose_trade_agreement(0, 1, give, recv, 1, 0, 1, false, false, false, &ag_low));
        CHECK(ctx, rig.market.accept_trade_agreement(1, ag_low));
        CHECK(ctx, rig.market.propose_trade_agreement(0, 2, give, recv, 1, 0, 5, false, false, false, &ag_high));
        CHECK(ctx, rig.market.accept_trade_agreement(2, ag_high));

        // Reducir el excedente diario de hierro de Nación 0 a ~25/día (suficiente para uno de 20, no para ambos).
        const std::int64_t cur_net = rig.market.actor_daily_net_before_trade(0, economy::ResourceId::Iron);
        std::array<std::int64_t, economy::kResourceCount> extra_upkeep{};
        extra_upkeep[static_cast<std::size_t>(economy::ResourceId::Iron)] = std::max<std::int64_t>(0, cur_net - 25);
        CHECK(ctx, rig.econ.set_military_upkeep(0, extra_upkeep));

        rig.market.run_cycle_now(simulation::kSecondsPerDay);
        const auto* high_p = rig.market.find_agreement(ag_high);
        const auto* low_p  = rig.market.find_agreement(ag_low);
        CHECK(ctx, high_p != nullptr && low_p != nullptr);
        if (high_p != nullptr && low_p != nullptr) {
            CHECK(ctx, high_p->cycles_settled == 1U);
            CHECK(ctx, low_p->cycles_settled == 0U);
            CHECK(ctx, low_p->cycles_missed >= 1U);
            CHECK(ctx, low_p->state == economy::ContractState::SuspendedShortage);
        }
    }

    // 9. Ayuda económica aliada + rechazo de oferta asimétrica ruinosa sin is_allied_aid.
    {
        BilateralRig rig;
        CHECK(ctx, rig.init(3, false));
        rig.set_stock_all(0, 3500, 5000);
        rig.set_stock_all(1, 300, 200);
        rig.econ.set_nation_stock_safe(1, economy::ResourceId::Iron, 10);
        rig.econ.set_nation_stock_safe(1, economy::ResourceId::Grain, 10);
        CHECK(ctx, rig.diplo.set_relation_direct(0, 1, ai::DiplomaticState::Alliance, 90, 90));
        CHECK(ctx, rig.market.set_trade_auto_initiate(0, true));
        CHECK(ctx, rig.market.set_trade_auto_initiate(1, true));

        economy::ResourceBundle gift{}, zero{};
        gift.set(economy::ResourceId::Iron, 18);
        const auto ev_no_aid = rig.market.evaluate_proposal(0, 1, gift, zero, true, 1, false);
        CHECK(ctx, !ev_no_aid.acceptable);
        const auto ev_aid = rig.market.evaluate_proposal(0, 1, gift, zero, true, 1, true);
        CHECK(ctx, ev_aid.acceptable);

        (void)rig.market.run_autonomous_trade_for_actor(0, simulation::kSecondsPerDay);
        CHECK(ctx, rig.market.diagnostics().allied_aid_agreements >= 1ULL ||
                   rig.market.active_agreement_count_for(1) >= 1U);
    }

    // 10 & 11. País Outmap exportador con flujo finito y bloqueo de exportación cuando entra en escasez crítica.
    {
        BilateralRig rig;
        CHECK(ctx, rig.init(3, true));
        CHECK(ctx, rig.market.outmap_nation_count() > 0U);
        const auto* om0 = rig.market.outmap_nation(0);
        CHECK(ctx, om0 != nullptr);
        const std::uint16_t om_actor = om0->actor_id;

        CHECK(ctx, rig.market.set_outmap_stock_safe(0, om0->specialty, 5000));
        CHECK(ctx, rig.market.set_outmap_money_safe(0, 2000));
        CHECK(ctx, rig.market.set_outmap_relation(0, 0, 75));
        CHECK(ctx, rig.market.set_outmap_auto_trade(0, true));

        rig.set_stock_all(0, 400, 4000);
        rig.set_res_prod_pct(0, om0->specialty, 0);
        rig.econ.set_nation_stock_safe(0, om0->specialty, 5);
        CHECK(ctx, rig.market.set_trade_auto_initiate(0, true));

        const std::int64_t om_before = rig.market.actor_stock(om_actor, om0->specialty);
        const std::int64_t n0_before = rig.market.actor_stock(0, om0->specialty);
        rig.market.run_cycle_now(simulation::kSecondsPerDay);
        rig.market.run_cycle_now(simulation::kSecondsPerDay * 2LL);
        CHECK(ctx, rig.market.diagnostics().outmap_auto_actions >= 1ULL);
        CHECK(ctx, rig.market.actor_stock(om_actor, om0->specialty) >= 0);

        // Escenario 11: agotar reservas del Outmap -> entra en escasez crítica y prohíbe exportar en su política.
        for (std::size_t r = 0; r < economy::kTradableResourceCount; ++r) {
            CHECK(ctx, rig.market.set_outmap_stock_safe(0, static_cast<economy::ResourceId>(r), 0));
        }
        CHECK(ctx, rig.market.update_dynamic_policy_for_actor(om_actor, simulation::kSecondsPerDay * 3LL, false, false, true));
        const std::size_t sp_idx = static_cast<std::size_t>(om0->specialty);
        CHECK(ctx, !rig.market.trade_policy_for_actor(om_actor)->rules[sp_idx].allow_export);
        CHECK(ctx, om_before >= 0 && n0_before >= 0);
    }

    // 12. Pérdida de proveedor principal + reemplazo automático + anti-bucle cooldown + MKT1 v8 roundtrip.
    {
        BilateralRig rig;
        CHECK(ctx, rig.init(3, false));
        rig.set_stock_all(0, 500, 4500);
        rig.set_res_prod_pct(0, economy::ResourceId::Iron, 0);
        rig.econ.set_nation_stock_safe(0, economy::ResourceId::Iron, 10);
        rig.set_stock_all(1, 500, 2000);
        rig.set_stock_all(2, 500, 2000);
        CHECK(ctx, rig.market.set_trade_auto_initiate(0, true));
        CHECK(ctx, rig.market.set_trade_auto_initiate(1, true));
        CHECK(ctx, rig.market.set_trade_auto_initiate(2, true));

        economy::ResourceBundle n1_give{}, n0_pay{};
        n1_give.set(economy::ResourceId::Iron, 15);
        n0_pay.set(economy::ResourceId::Money, 225);
        std::uint64_t ag_n1 = 0;
        CHECK(ctx, rig.market.propose_trade_agreement(1, 0, n1_give, n0_pay, 1, 0, 3, true, false, false, &ag_n1));
        CHECK(ctx, rig.market.accept_trade_agreement(0, ag_n1));
        rig.market.run_cycle_now(simulation::kSecondsPerDay);
        CHECK(ctx, rig.market.find_agreement(ag_n1)->active);

        // Nación 0 entra en guerra con su proveedor Nación 1: el contrato con 1 se rompe y busca a Nación 2.
        CHECK(ctx, rig.diplo.declare_war(0, 1, true, "Ruptura de suministro"));
        rig.market.run_cycle_now(simulation::kSecondsPerDay * 2LL);
        CHECK(ctx, !rig.market.find_agreement(ag_n1)->active);
        rig.market.run_cycle_now(simulation::kSecondsPerDay * 3LL);
        bool has_partner_2 = false;
        for (const auto& ag : rig.market.agreements()) {
            if (ag.active && ((ag.actor_a == 0 && ag.actor_b == 2) || (ag.actor_a == 2 && ag.actor_b == 0))) {
                has_partner_2 = true;
                break;
            }
        }
        CHECK(ctx, has_partner_2);

        // Persistencia MKT1 v8 exacta en mitad de contratos y logs de decisión.
        std::vector<std::uint8_t> bin;
        CHECK(ctx, rig.market.export_binary(bin));
        BilateralRig rig_copy;
        CHECK(ctx, rig_copy.init(3, false));
        CHECK(ctx, rig_copy.market.import_binary(bin.data(), bin.size()));
        CHECK_EQ(ctx, rig_copy.market.compute_checksum(), rig.market.compute_checksum());
        CHECK_EQ(ctx, rig_copy.market.decision_log_count(), rig.market.decision_log_count());
    }
}

// Prueba explícita de las 6 reglas del modelo Darkest Hour (flujo diario vs reservas acumuladas).
void test_market_darkest_hour_daily_flow_contract_rules(TestContext& ctx) {
    BilateralRig rig;
    CHECK(ctx, rig.init(3, true, 0));

    // Configurar exactamente:
    // Nación 0 (Alemania): produce +30 Hierro neto diario (stock = 0 inicial para demostrar independencia del stockpile).
    // Nación 1 (Austria): produce +5 Grano neto diario.
    // Nación 2 (Neutral rica en stock, 0 excedente diario): 50.000 unidades de Hierro en reservas pero 0 producción neta.
    rig.set_stock_all(0, 0, 2000);
    rig.set_stock_all(1, 0, 2000);
    rig.set_stock_all(2, 50000, 2000);

    const std::int64_t cons_i0 = rig.market.actor_daily_net_before_trade(0, economy::ResourceId::Iron);
    const std::int64_t cons_g1 = rig.market.actor_daily_net_before_trade(1, economy::ResourceId::Grain);
    // Ajustar producción provincial bruta: base_production era 0, consumo base por 7 provincias puede ser negativo.
    // Usamos provinces overrides en una segunda instancia limpia con cálculo exacto:
    BilateralRig dh;
    dh.world = rig.world;
    std::vector<economy::ProvinceEconomy> ov(dh.world.provinces.size());
    for (std::size_t i = 0; i < dh.world.provinces.size(); ++i) {
        ov[i].province_id = dh.world.provinces[i].id;
        ov[i].nation_id = dh.world.provinces[i].nation_id;
        ov[i].primary_resource = static_cast<economy::ResourceId>(i % economy::kTradableResourceCount);
        ov[i].base_production = 60;
        ov[i].modifier_pct = 100;
        ov[i].tax_income = 200;
        ov[i].tax_modifier_pct = 100;
    }
    // Nación 0 necesita +30 Hierro neto/día => base_production = consumo_n0_hierro + 30.
    // Nación 1 necesita +5 Grano neto/día  => base_production = consumo_n1_grano + 5.
    const std::int64_t need_i0 = -cons_i0;
    const std::int64_t need_g1 = -cons_g1;
    ov[0 * 7 + static_cast<std::size_t>(economy::ResourceId::Iron)].base_production = need_i0 + 30;
    ov[1 * 7 + static_cast<std::size_t>(economy::ResourceId::Grain)].base_production = need_g1 + 5;
    ov[1 * 7 + static_cast<std::size_t>(economy::ResourceId::Iron)].base_production = need_i0;
    // Nación 2 tiene 50.000 Hierro almacenado pero producción exacta igual al consumo (0 excedente neto diario).
    ov[2 * 7 + static_cast<std::size_t>(economy::ResourceId::Iron)].base_production = need_i0;

    dh.sim.initialize(simulation::SimulationConfig{});
    CHECK(ctx, !dh.econ.initialize_with_provinces(dh.world, dh.sim, economy::EconomyConfig{}, ov));
    dh.diplo.initialize(dh.world, dh.sim, ai::AIConfig{});
    dh.diplo.attach_economy(&dh.econ);
    std::vector<std::string> nlist = {"Albion", "Varenia", "Nordia"};
    economy::MarketConfig mcfg{};
    mcfg.enable_outmap_nations = true;
    CHECK(ctx, !dh.market.initialize(dh.econ, dh.sim, mcfg, &dh.diplo, &nlist));
    dh.market.set_diplomacy_mut(&dh.diplo);
    dh.market.set_geography(&dh.world, nullptr);

    dh.set_stock_all(0, 500, 2000);
    dh.econ.set_nation_stock_safe(0, economy::ResourceId::Iron, 0);
    dh.set_stock_all(1, 500, 2000);
    dh.econ.set_nation_stock_safe(1, economy::ResourceId::Grain, 0);
    dh.econ.set_nation_stock_safe(1, economy::ResourceId::Iron, 0);
    dh.set_stock_all(2, 50000, 2000);

    // 5. Verificar que Nación 2 con 50.000 unidades almacenadas pero 0 excedente diario NO puede respaldar un acuerdo recurrente.
    CHECK_EQ(ctx, dh.market.actor_daily_net_before_trade(2, economy::ResourceId::Iron), 0);
    CHECK_EQ(ctx, dh.market.available_daily_export_surplus(2, economy::ResourceId::Iron), 0);
    economy::ResourceBundle n2_exp{}, n2_pay{};
    n2_exp.set(economy::ResourceId::Iron, 10);
    n2_pay.set(economy::ResourceId::Money, 100);
    economy::TradeRejectReason rr = economy::TradeRejectReason::None;
    std::uint64_t bad_stock_ag = 0;
    CHECK(ctx, !dh.market.propose_trade_agreement(2, 0, n2_exp, n2_pay, 1, 0, 3, false, false, false, &bad_stock_ag, &rr));
    CHECK(ctx, rr == economy::TradeRejectReason::InsufficientDailySurplus);

    // Mientras tanto, el intercambio puntual (Spot) independiente SÍ puede usar las 50.000 unidades almacenadas (sobre reserva crítica).
    std::uint64_t spot_ok = 0;
    const std::int32_t sp_eff = dh.market.compute_trade_efficiency_pct(2, 0);
    CHECK(ctx, dh.market.propose_spot_exchange(2, 0, n2_exp, n2_pay, 5, false, &spot_ok, &rr));
    CHECK(ctx, dh.market.accept_spot_exchange(0, spot_ok, &rr));
    CHECK_EQ(ctx, dh.market.actor_stock(2, economy::ResourceId::Iron),
             50000LL - (10LL * sp_eff + 50LL) / 100LL);

    // 1 & 2. Nación 0 (30 Hierro/d neto) <-> Nación 1 (5 Grano/d neto): se firma acuerdo, se normaliza a frecuencia diaria (1d) y se ejecuta cada día desde el día siguiente.
    CHECK_EQ(ctx, dh.market.available_daily_export_surplus(0, economy::ResourceId::Iron), 30);
    CHECK_EQ(ctx, dh.market.available_daily_export_surplus(1, economy::ResourceId::Grain), 5);
    economy::ResourceBundle a0{}, a1{};
    a0.set(economy::ResourceId::Iron, 30);
    a1.set(economy::ResourceId::Grain, 5);
    std::uint64_t ag_dh = 0;
    // Aunque se pase frequency_days=7, el motor lo fuerza estrictamente a ejecución diaria (frequency_days=1).
    CHECK(ctx, dh.market.propose_trade_agreement(0, 1, a0, a1, 7, 0, 3, false, false, false, &ag_dh, &rr));
    CHECK(ctx, dh.market.accept_trade_agreement(1, ag_dh, &rr));
    CHECK_EQ(ctx, dh.market.find_agreement(ag_dh)->frequency_days, 1);

    // 3. No permitir comprometer dos veces el mismo excedente (0/d restante -> rechazado con InsufficientDailySurplus).
    CHECK_EQ(ctx, dh.market.available_daily_export_surplus(0, economy::ResourceId::Iron), 0);
    economy::ResourceBundle dup_exp{};
    dup_exp.set(economy::ResourceId::Iron, 1);
    CHECK(ctx, !dh.market.propose_trade_agreement(0, 2, dup_exp, n2_pay, 1, 0, 3, false, false, false, nullptr, &rr));
    CHECK(ctx, rr == economy::TradeRejectReason::InsufficientDailySurplus);

    // Ejecutar 2 días completos de simulación: EconomySystem produce +30 Iron/+5 Grain cada día y WorldMarket liquida diariamente (no cada 7d).
    const std::int64_t i1_d0 = dh.market.actor_stock(1, economy::ResourceId::Iron);
    const std::int64_t g0_d0 = dh.market.actor_stock(0, economy::ResourceId::Grain);
    dh.sim.step_one_day();
    CHECK_EQ(ctx, dh.market.find_agreement(ag_dh)->cycles_settled, 1U);
    CHECK(ctx, dh.market.actor_stock(1, economy::ResourceId::Iron) > i1_d0);
    CHECK(ctx, dh.market.actor_stock(0, economy::ResourceId::Grain) > g0_d0);

    dh.sim.step_one_day();
    CHECK_EQ(ctx, dh.market.find_agreement(ag_dh)->cycles_settled, 2U);

    // 4. La eficiencia de ruta afecta a las cantidades recibidas sin crear recursos artificialmente.
    CHECK(ctx, dh.market.set_trade_restriction(0, 1, true));
    const std::int32_t eff = dh.market.compute_trade_efficiency_pct(0, 1);
    CHECK(ctx, eff > 0 && eff < 100);
    dh.sim.step_one_day();
    const auto* ag_after_eff = dh.market.find_agreement(ag_dh);
    CHECK(ctx, ag_after_eff != nullptr && ag_after_eff->cycles_settled == 3U);
    CHECK_EQ(ctx, ag_after_eff->last_a_delivered.get(economy::ResourceId::Iron),
                  (30LL * eff + 50LL) / 100LL);
    CHECK(ctx, ag_after_eff->last_a_delivered.get(economy::ResourceId::Iron) < 30);
    CHECK(ctx, dh.market.set_trade_restriction(0, 1, false));

    // 6. Si Nación 0 pierde capacidad de flujo diario, el contrato se suspende (SuspendedShortage) sin usar reservas acumuladas.
    dh.set_res_prod_pct(0, economy::ResourceId::Iron, 0);
    dh.econ.set_nation_stock_safe(0, economy::ResourceId::Iron, 50000);
    dh.sim.step_one_day();
    const auto* ag_susp = dh.market.find_agreement(ag_dh);
    CHECK(ctx, ag_susp != nullptr);
    CHECK(ctx, ag_susp->state == economy::ContractState::SuspendedShortage);
    CHECK(ctx, !ag_susp->active);
    CHECK_EQ(ctx, ag_susp->cycles_settled, 3U);
    CHECK_EQ(ctx, ag_susp->cycles_missed, 1U);

    // Outmap: verificar excedentes diarios finitos y sin generación artificial de recursos.
    const auto* om = dh.market.outmap_nation(0);
    CHECK(ctx, om != nullptr);
    CHECK(ctx, dh.market.available_daily_export_surplus(om->actor_id, om->specialty) > 0);
}

} // namespace engine::tests

