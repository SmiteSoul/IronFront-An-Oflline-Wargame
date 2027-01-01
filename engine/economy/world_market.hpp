#ifndef ENGINE_ECONOMY_WORLD_MARKET_HPP
#define ENGINE_ECONOMY_WORLD_MARKET_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "engine/core/error.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/economy/world_market_types.hpp"
#include "engine/simulation/simulation_manager.hpp"

namespace engine::ai {
class DiplomaticSystem;
} // namespace engine::ai

namespace engine::world {
struct WorldMap;
} // namespace engine::world

namespace engine::province {
class ProvinceManager;
} // namespace engine::province

namespace engine::economy {

/// Sistema de Comercio Internacional Bilateral inspirado en Darkest Hour.
/// Sustituye completamente la antigua bolsa centralizada, el libro de órdenes
/// y la banca neutra generadora de recursos por contratos multi-recurso entre
/// dos naciones independientes (incluidos países Outmap con reservas finitas).
class WorldMarket final : public simulation::ISimulationSubsystem {
public:
    using AiControlledPredicate = bool (*)(void* ctx, std::uint8_t nation_id) noexcept;
    using EmbargoSyncCallback = void (*)(void* ctx, std::uint8_t source, std::uint8_t target, bool active) noexcept;

    WorldMarket() = default;

    std::uint16_t subsystem_id() const noexcept override { return kMarketSubsystemId; }
    const char* subsystem_name() const noexcept override { return "Comercio Internacional Bilateral"; }

    core::Error initialize(
        EconomySystem& econ,
        simulation::SimulationManager& sim,
        const MarketConfig& config = MarketConfig{},
        const ai::DiplomaticSystem* diplo = nullptr,
        const std::vector<std::string>* onmap_nation_names = nullptr);

    void reset() noexcept;

    void on_simulation_event(
        const simulation::SimulationEvent& event,
        const simulation::SimulationTick& tick) override;

    void set_diplomacy(const ai::DiplomaticSystem* diplo) noexcept { diplo_ = diplo; }
    void set_diplomacy_mut(ai::DiplomaticSystem* diplo_mut) noexcept {
        diplo_mut_ = diplo_mut;
        if (diplo_mut != nullptr) diplo_ = diplo_mut;
    }
    void set_geography(
        const world::WorldMap* world,
        const province::ProvinceManager* provinces = nullptr) noexcept {
        world_ = world;
        provinces_ = provinces;
        sync_eliminated_from_world();
        invalidate_route_cache();
    }
    void invalidate_route_cache() const noexcept { route_cache_dirty_ = true; }
    void set_embargo_sync_callback(EmbargoSyncCallback fn, void* ctx) noexcept {
        embargo_sync_fn_ = fn;
        embargo_sync_ctx_ = ctx;
    }
    void set_ai_trader_predicate(AiControlledPredicate fn, void* ctx) noexcept {
        ai_pred_ = fn;
        ai_pred_ctx_ = ctx;
    }
    void set_onmap_ai_trader(std::uint8_t nation_id, bool enabled) noexcept;
    bool is_onmap_ai_trader(std::uint8_t nation_id) const noexcept;

    // --- Políticas comerciales por recurso (Darkest Hour) ---
    const DarkestHourTradePolicy* trade_policy(std::uint8_t nation_id) const noexcept;
    const DarkestHourTradePolicy* trade_policy_for_actor(std::uint16_t actor_id) const noexcept;
    bool set_trade_policy(std::uint8_t nation_id, const DarkestHourTradePolicy& policy) noexcept;
    bool set_trade_policy_for_actor(std::uint16_t actor_id, const DarkestHourTradePolicy& policy) noexcept;
    bool set_resource_trade_rule(
        std::uint8_t nation_id,
        ResourceId r,
        bool allow_import,
        bool allow_export,
        bool stockpile,
        bool auto_policy = false) noexcept;
    bool set_resource_trade_rule_auto(std::uint8_t nation_id, ResourceId r, bool auto_policy) noexcept;
    bool set_trade_auto_initiate(std::uint8_t nation_id, bool enabled) noexcept;
    bool is_trade_auto_initiate(std::uint8_t nation_id) const noexcept;
    bool set_outmap_auto_trade(std::size_t outmap_idx, bool enabled) noexcept;

    // --- Eficiencia comercial y rutas (abstractas, distintas del suministro militar) ---
    TradeEfficiencyBreakdown compute_trade_efficiency_detail(
        std::uint16_t actor_a,
        std::uint16_t actor_b) const noexcept;
    std::int32_t compute_trade_efficiency_pct(
        std::uint16_t actor_a,
        std::uint16_t actor_b) const noexcept;
    bool is_vassal_of(std::uint16_t subject_actor, std::uint16_t overlord_actor) const noexcept;
    std::int32_t pair_reliability_pct(std::uint16_t actor_a, std::uint16_t actor_b) const noexcept;

    // --- Valoración bilateral e integración con reservas del Prompt 1 ---
    std::int64_t internal_unit_value_for(std::uint16_t actor_id, ResourceId r) const noexcept;
    std::int64_t suggested_daily_money_counterpart(
        std::uint16_t exporter_id,
        std::uint16_t importer_id,
        const ResourceBundle& exporter_gives) const noexcept;

    std::int64_t actor_critical_reserve(std::uint16_t actor_id, ResourceId r) const noexcept;
    std::int64_t actor_desired_reserve(std::uint16_t actor_id, ResourceId r) const noexcept;
    std::int64_t actor_max_reserve(std::uint16_t actor_id, ResourceId r) const noexcept;
    std::int64_t actor_daily_net_before_trade(std::uint16_t actor_id, ResourceId r) const noexcept;
    std::int64_t committed_daily_export(
        std::uint16_t actor_id,
        ResourceId r,
        bool include_proposed = false) const noexcept;
    std::int64_t committed_daily_import(std::uint16_t actor_id, ResourceId r) const noexcept;
    std::int64_t available_daily_export_surplus(std::uint16_t actor_id, ResourceId r) const noexcept;
    std::int64_t available_spot_stock(std::uint16_t actor_id, ResourceId r) const noexcept;
    std::int64_t available_exportable_surplus(std::uint16_t actor_id, ResourceId r) const noexcept;

    // --- Evaluación dinámica de reservas, heurística de socios y automatización comercial ---
    struct AutoTradeCycleSummary {
        std::int32_t proposals_sent = 0;
        std::int32_t offers_accepted = 0;
        std::int32_t offers_rejected = 0;
        std::int32_t agreements_cancelled = 0;
        std::int32_t allied_aid_sent = 0;
        std::int32_t sales_negotiated = 0;
        std::int32_t purchases_negotiated = 0;
        std::int32_t policy_updates = 0;
    };

    bool assess_actor_resources(
        std::uint16_t actor_id,
        bool at_war,
        std::array<ResourceTradeAssessment, kTradableResourceCount>& out_assessments) const noexcept;

    bool update_dynamic_policy_for_actor(
        std::uint16_t actor_id,
        simulation::WorldTime now,
        bool at_war,
        bool in_fiscal_crisis,
        bool log_changes = true) noexcept;

    TradePartnerCandidate score_partner_for_trade(
        std::uint16_t evaluating_actor,
        std::uint16_t candidate_partner,
        ResourceId focus_resource,
        bool seeking_import,
        std::int64_t desired_qty,
        simulation::WorldTime now) const noexcept;

    AutoTradeCycleSummary run_autonomous_trade_for_actor(
        std::uint16_t actor_id,
        simulation::WorldTime now) noexcept;

    TradeEvaluation evaluate_proposal(
        std::uint16_t evaluating_actor,
        std::uint16_t counterparty_actor,
        const ResourceBundle& evaluator_gives,
        const ResourceBundle& evaluator_receives,
        bool is_permanent,
        std::int32_t frequency_days = 1,
        bool is_allied_aid = false) const noexcept;

    // --- Acuerdos comerciales permanentes multi-recurso ---
    bool propose_trade_agreement(
        std::uint16_t actor_a,
        std::uint16_t actor_b,
        const ResourceBundle& a_gives,
        const ResourceBundle& b_gives,
        std::int32_t frequency_days = 1,
        std::int32_t duration_days = 0,
        std::int32_t priority = 3,
        bool auto_created = false,
        bool is_allied_aid = false,
        bool immediate_ai_eval = false,
        std::uint64_t* out_agreement_id = nullptr,
        TradeRejectReason* out_reason = nullptr,
        char* out_reason_es = nullptr,
        std::size_t out_reason_sz = 0) noexcept;

    bool accept_trade_agreement(
        std::uint16_t accepting_actor,
        std::uint64_t agreement_id,
        TradeRejectReason* out_reason = nullptr,
        char* out_reason_es = nullptr,
        std::size_t out_reason_sz = 0) noexcept;

    bool reject_trade_agreement(
        std::uint16_t rejecting_actor,
        std::uint64_t agreement_id,
        const char* note_es = nullptr) noexcept;

    bool modify_trade_agreement(
        std::uint16_t proposing_actor,
        std::uint64_t original_agreement_id,
        const ResourceBundle& new_proposer_gives,
        const ResourceBundle& new_partner_gives,
        std::int32_t frequency_days,
        std::int32_t duration_days,
        std::int32_t priority,
        std::uint64_t* out_new_agreement_id = nullptr,
        TradeRejectReason* out_reason = nullptr,
        char* out_reason_es = nullptr,
        std::size_t out_reason_sz = 0) noexcept;

    bool cancel_trade_agreement(
        std::uint16_t actor_id,
        std::uint64_t agreement_id,
        AgreementEndReason reason = AgreementEndReason::ManualCancel) noexcept;

    bool suspend_trade_agreement(
        std::uint16_t actor_id,
        std::uint64_t agreement_id,
        ContractState state = ContractState::SuspendedLogistics,
        const char* note_es = nullptr) noexcept;

    bool resume_trade_agreement(
        std::uint16_t actor_id,
        std::uint64_t agreement_id,
        TradeRejectReason* out_reason = nullptr) noexcept;

    const TradeAgreement* find_agreement(std::uint64_t agreement_id) const noexcept;
    const std::vector<TradeAgreement>& agreements() const noexcept { return agreements_; }
    std::size_t active_agreement_count_for(std::uint16_t actor_id) const noexcept;
    std::size_t pending_agreement_count_for(std::uint16_t actor_id) const noexcept;
    std::int64_t net_daily_trade_flow(std::uint16_t actor_id, ResourceId r) const noexcept;
    std::int64_t net_daily_trade_money(std::uint16_t actor_id) const noexcept;

    // --- Intercambios puntuales atómicos multi-recurso ---
    bool propose_spot_exchange(
        std::uint16_t actor_a,
        std::uint16_t actor_b,
        const ResourceBundle& a_gives,
        const ResourceBundle& b_gives,
        std::int32_t expiration_days = 5,
        bool immediate_ai_eval = false,
        std::uint64_t* out_offer_id = nullptr,
        TradeRejectReason* out_reason = nullptr,
        char* out_reason_es = nullptr,
        std::size_t out_reason_sz = 0) noexcept;

    bool accept_spot_exchange(
        std::uint16_t accepting_actor,
        std::uint64_t offer_id,
        TradeRejectReason* out_reason = nullptr,
        char* out_reason_es = nullptr,
        std::size_t out_reason_sz = 0) noexcept;

    bool reject_spot_exchange(
        std::uint16_t rejecting_actor,
        std::uint64_t offer_id,
        const char* note_es = nullptr) noexcept;

    bool cancel_spot_exchange(
        std::uint16_t actor_id,
        std::uint64_t offer_id) noexcept;

    const SpotExchangeOffer* find_spot_offer(std::uint64_t offer_id) const noexcept;
    const std::vector<SpotExchangeOffer>& spot_offers() const noexcept { return spot_offers_; }
    std::size_t pending_spot_count_for(std::uint16_t actor_id) const noexcept;

    /// Ejecuta un ciclo diario de acuerdos y vencimientos manualmente (pruebas/auditoría).
    void run_cycle_now(simulation::WorldTime world_time);

    // --- Embargos, restricciones comerciales, bloqueos marítimos y guerra ---
    bool set_embargo(std::uint16_t source_actor, std::uint16_t target_actor, bool active) noexcept;
    bool set_trade_restriction(std::uint16_t source_actor, std::uint16_t target_actor, bool active) noexcept;
    bool set_maritime_blockade(std::uint16_t source_actor, std::uint16_t target_actor, bool active) noexcept;

    struct PhysicalPortBlockade {
        std::uint16_t province_id = 0xFFFFU;
        std::uint8_t owner_nation = 0xFFU;
        std::uint8_t blockader_nation = 0xFFU;
    };

    void set_physical_blockade_tracking(bool enabled) noexcept { physical_blockade_tracking_ = enabled; }
    bool physical_blockade_tracking() const noexcept { return physical_blockade_tracking_; }
    void sync_physical_port_blockades(
        const std::vector<PhysicalPortBlockade>& blockaded_ports,
        const std::array<std::uint16_t, kMaxMarketOnMapNations>& total_coastal_ports,
        simulation::WorldTime now) noexcept;
    bool is_port_blockaded(std::uint16_t province_id, std::uint8_t* out_blockader = nullptr) const noexcept;
    std::int32_t nation_blockade_pct(std::uint16_t actor_id) const noexcept;
    bool is_nation_physically_blockaded(std::uint16_t actor_id) const noexcept;
    const std::vector<PhysicalPortBlockade>& physical_blockaded_ports() const noexcept { return blockaded_ports_; }

    bool is_embargoed(std::uint16_t a, std::uint16_t b) const noexcept;
    bool is_restricted(std::uint16_t a, std::uint16_t b) const noexcept;
    bool is_blockaded(std::uint16_t a, std::uint16_t b) const noexcept;
    bool is_war_blocked(std::uint16_t a, std::uint16_t b) const noexcept;
    TradeRestrictionKind restriction_between(std::uint16_t a, std::uint16_t b) const noexcept;
    bool can_trade(
        std::uint16_t a,
        std::uint16_t b,
        TradeRejectReason* out_reason = nullptr) const noexcept;

    // --- Consultas de actores, Outmap, historial y alertas ---
    std::size_t onmap_nation_count() const noexcept { return onmap_nation_count_; }
    const char* actor_name_es(std::uint16_t actor_id) const noexcept;
    std::int64_t actor_money(std::uint16_t actor_id) const noexcept;
    std::int64_t actor_stock(std::uint16_t actor_id, ResourceId r) const noexcept;
    bool is_valid_actor(std::uint16_t actor_id) const noexcept;
    void on_nation_eliminated(std::uint16_t actor_id, simulation::WorldTime now) noexcept;

    std::size_t outmap_nation_count() const noexcept { return outmap_nations_.size(); }
    const OutmapNation* outmap_nation(std::size_t idx) const noexcept;
    const OutmapNation* outmap_nation_by_actor(std::uint16_t actor_id) const noexcept;
    bool set_outmap_relation(std::size_t outmap_idx, std::uint8_t onmap_nid, std::int32_t score) noexcept;
    bool set_outmap_stock_safe(std::size_t outmap_idx, ResourceId r, std::int64_t amount) noexcept;
    bool set_outmap_money_safe(std::size_t outmap_idx, std::int64_t amount) noexcept;

    const TradeDeliveryRecord* recent_delivery(std::size_t reverse_index) const noexcept;
    std::size_t delivery_log_count() const noexcept { return delivery_count_; }

    const TradeDecisionRecord* recent_decision(std::size_t reverse_index) const noexcept;
    std::size_t decision_log_count() const noexcept { return decision_count_; }

    const MarketAlert* recent_alert(std::size_t reverse_index) const noexcept;
    std::size_t alert_count() const noexcept { return alert_count_; }

    const MarketConfig& config() const noexcept { return config_; }
    const MarketDiagnostics& diagnostics() const noexcept { return diagnostics_; }

    std::uint64_t compute_checksum() const noexcept;
    bool export_binary(std::vector<std::uint8_t>& out) const noexcept;
    bool import_binary(const std::uint8_t* data, std::size_t size) noexcept;

private:
    struct PairTradeStat {
        std::uint16_t fulfilled = 0;
        std::uint16_t missed = 0;
        std::uint16_t rejected = 0;
        simulation::WorldTime cooldown_until = -1000000000LL;
        std::array<simulation::WorldTime, kTradableResourceCount> res_cooldown_until = {};
    };

    static std::size_t actor_to_cache_slot(std::uint16_t actor_id) noexcept {
        if (actor_id < kMaxMarketOnMapNations) return actor_id;
        if (is_outmap_actor(actor_id)) {
            const std::size_t oi = static_cast<std::size_t>(actor_id - kOutmapActorBaseId);
            if (oi < kMaxOutmapNations) return kMaxMarketOnMapNations + oi;
        }
        return kMaxCachedMarketActors;
    }

    bool actor_at_war(std::uint16_t actor_id) const noexcept;
    bool actor_in_fiscal_crisis(std::uint16_t actor_id) const noexcept;
    DarkestHourTradePolicy* mutable_policy_for_actor(std::uint16_t actor_id) noexcept;
    PairTradeStat* find_or_create_pair_stat(std::uint16_t a, std::uint16_t b) noexcept;
    const PairTradeStat* find_pair_stat(std::uint16_t a, std::uint16_t b) const noexcept;
    bool is_pair_on_cooldown(std::uint16_t a, std::uint16_t b, ResourceId r, simulation::WorldTime now) const noexcept;
    void set_pair_cooldown(std::uint16_t a, std::uint16_t b, ResourceId r, simulation::WorldTime until) noexcept;
    void rebuild_route_cache() const noexcept;
    void evaluate_pending_offers_for_actor(std::uint16_t actor_id, simulation::WorldTime now, AutoTradeCycleSummary& sum) noexcept;
    void review_open_agreements_for_actor(std::uint16_t actor_id, simulation::WorldTime now, const std::array<ResourceTradeAssessment, kTradableResourceCount>& assess, AutoTradeCycleSummary& sum) noexcept;
    void seek_trade_deals_for_actor(std::uint16_t actor_id, simulation::WorldTime now, const std::array<ResourceTradeAssessment, kTradableResourceCount>& assess, AutoTradeCycleSummary& sum) noexcept;
    void seek_allied_aid_for_actor(std::uint16_t actor_id, simulation::WorldTime now, const std::array<ResourceTradeAssessment, kTradableResourceCount>& assess, AutoTradeCycleSummary& sum) noexcept;
    void run_autonomous_market_pass(simulation::WorldTime now) noexcept;
    void record_trade_decision(
        simulation::WorldTime now,
        std::uint16_t actor_id,
        std::uint16_t partner_id,
        ResourceId resource,
        TradeDecisionKind kind,
        std::uint64_t ref_agreement_id,
        std::int32_t score,
        const char* decision_es,
        const char* reason_es,
        const char* expected_es,
        const char* real_es) noexcept;
    bool debit_bundle(
        std::uint16_t actor_id,
        const ResourceBundle& bundle,
        simulation::WorldTime now) noexcept;
    bool credit_bundle(
        std::uint16_t actor_id,
        const ResourceBundle& bundle,
        simulation::WorldTime now) noexcept;
    bool has_stock_for_bundle(std::uint16_t actor_id, const ResourceBundle& bundle) const noexcept;
    bool check_reserve_safety(
        std::uint16_t actor_id,
        const ResourceBundle& outgoing,
        bool is_permanent,
        std::int32_t frequency_days,
        std::uint64_t ignore_agreement_id,
        TradeRejectReason* out_reason,
        char* out_reason_es,
        std::size_t out_reason_sz) const noexcept;

    void init_default_outmap_nations() noexcept;
    void resolve_outmap_overlords() noexcept;
    std::uint16_t root_onmap_overlord(std::uint16_t actor_id) const noexcept;
    void refresh_restriction_states(simulation::WorldTime now) noexcept;
    void schedule_next_cycle(simulation::WorldTime from_time);
    void apply_cycle(simulation::EventId event_id, std::uint64_t cycle_id, simulation::WorldTime world_time);
    void settle_trade_agreements(simulation::WorldTime now) noexcept;
    void step_outmap_economy(simulation::WorldTime now) noexcept;
    void expire_pending_offers(simulation::WorldTime now) noexcept;
    void prune_closed_records() noexcept;

    bool has_direct_land_border(std::uint8_t a, std::uint8_t b) const noexcept;
    bool nation_has_port(std::uint16_t actor_id, std::int32_t* out_harbor_levels = nullptr) const noexcept;
    std::int32_t nation_rail_bonus_pct(std::uint8_t nid) const noexcept;
    bool has_land_transit_corridor(std::uint8_t a, std::uint8_t b) const noexcept;

    void push_delivery(const TradeDeliveryRecord& rec) noexcept;
    void push_alert(simulation::WorldTime now, ResourceId r, std::uint16_t actor_id, const char* msg_es) noexcept;

    bool import_legacy_v6(const std::uint8_t* data, std::size_t size) noexcept;

    bool initialized_ = false;
    EconomySystem* econ_ = nullptr;
    simulation::SimulationManager* sim_ = nullptr;
    const ai::DiplomaticSystem* diplo_ = nullptr;
    ai::DiplomaticSystem* diplo_mut_ = nullptr;
    const world::WorldMap* world_ = nullptr;
    const province::ProvinceManager* provinces_ = nullptr;
    AiControlledPredicate ai_pred_ = nullptr;
    void* ai_pred_ctx_ = nullptr;
    EmbargoSyncCallback embargo_sync_fn_ = nullptr;
    void* embargo_sync_ctx_ = nullptr;

    MarketConfig config_ = {};
    std::size_t onmap_nation_count_ = 0;
    std::array<std::string, kMaxMarketOnMapNations> onmap_names_;
    std::array<bool, kMaxMarketOnMapNations> onmap_ai_fallback_ = {};
    std::array<bool, kMaxMarketOnMapNations> eliminated_onmap_ = {};
    std::array<DarkestHourTradePolicy, kMaxMarketOnMapNations> dh_policies_ = {};

    void sync_eliminated_from_world() noexcept;

    std::vector<OutmapNation> outmap_nations_;
    std::array<std::array<bool, kMaxMarketOnMapNations>, kMaxMarketOnMapNations> manual_embargo_onmap_ = {};
    std::array<std::array<bool, kMaxOutmapNations>, kMaxMarketOnMapNations> manual_embargo_to_outmap_ = {};
    std::array<std::array<bool, kMaxMarketOnMapNations>, kMaxMarketOnMapNations> restriction_onmap_ = {};
    std::array<std::array<bool, kMaxOutmapNations>, kMaxMarketOnMapNations> restriction_to_outmap_ = {};
    std::array<std::array<bool, kMaxMarketOnMapNations>, kMaxMarketOnMapNations> blockade_onmap_ = {};
    std::array<std::array<bool, kMaxOutmapNations>, kMaxMarketOnMapNations> blockade_to_outmap_ = {};
    bool physical_blockade_tracking_ = false;
    std::vector<PhysicalPortBlockade> blockaded_ports_;
    std::array<std::uint16_t, kMaxMarketOnMapNations> total_coastal_ports_ = {};
    std::array<std::uint16_t, kMaxMarketOnMapNations> blockaded_port_counts_ = {};
    std::array<std::int32_t, kMaxMarketOnMapNations> nation_blockade_pct_ = {};

    std::vector<TradeAgreement> agreements_;
    std::vector<SpotExchangeOffer> spot_offers_;
    std::uint64_t next_agreement_id_ = 1ULL;
    std::uint64_t next_spot_offer_id_ = 1ULL;
    std::uint64_t next_delivery_id_ = 1ULL;
    std::uint64_t next_cycle_number_ = 1ULL;
    std::uint64_t last_applied_cycle_ = 0ULL;

    std::array<TradeDeliveryRecord, kMarketTradeHistoryCapacity> delivery_log_ = {};
    std::size_t delivery_head_ = 0;
    std::size_t delivery_count_ = 0;

    std::array<TradeDecisionRecord, kMarketDecisionLogCapacity> decision_log_ = {};
    std::size_t decision_head_ = 0;
    std::size_t decision_count_ = 0;

    std::array<MarketAlert, kMarketAlertCapacity> alerts_ = {};
    std::size_t alert_head_ = 0;
    std::size_t alert_count_ = 0;

    std::array<std::int64_t, kMaxCachedMarketActors> last_auto_trade_day_ = {};
    struct PairStatEntry {
        std::uint32_t key = 0U; // (min_slot << 8) | max_slot
        PairTradeStat stat = {};
    };
    std::vector<PairStatEntry> pair_stats_;

    // Caché compacta de topología geográfica/infraestructura (invalidada al cambiar geografía/diplomacia).
    mutable bool route_cache_dirty_ = true;
    mutable std::array<bool, kMaxMarketOnMapNations> cached_has_port_ = {};
    mutable std::array<std::int32_t, kMaxMarketOnMapNations> cached_harbor_levels_ = {};
    mutable std::array<std::int32_t, kMaxMarketOnMapNations> cached_rail_bonus_ = {};
    mutable std::array<std::array<bool, kMaxMarketOnMapNations>, kMaxMarketOnMapNations> cached_direct_border_ = {};
    mutable std::array<std::array<bool, kMaxMarketOnMapNations>, kMaxMarketOnMapNations> cached_transit_corridor_ = {};

    mutable MarketDiagnostics diagnostics_ = {};
};

} // namespace engine::economy

#endif // ENGINE_ECONOMY_WORLD_MARKET_HPP
