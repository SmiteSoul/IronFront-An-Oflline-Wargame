#ifndef ENGINE_AI_DIPLOMACY_SYSTEM_HPP
#define ENGINE_AI_DIPLOMACY_SYSTEM_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "engine/ai/ai_types.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/world/world_types.hpp"

namespace engine::economy {
class EconomySystem;
} // namespace engine::economy

namespace engine::ai {

/// Sistema diplomático determinista con soporte para hasta 32 entidades políticas,
/// relaciones bilaterales, derechos unilaterales (paso, visión, inteligencia), embargos
/// comerciales con efecto real sobre el mercado, ofertas bilaterales con varias condiciones
/// (recursos, dinero, compra/venta/cesión de provincias), tratados con duración y condiciones,
/// incumplimientos con consecuencias diplomáticas e historial completo de acuerdos.
class DiplomaticSystem {
public:
    using ProvinceTransferCallback = bool (*)(
        void* ctx,
        std::uint16_t province_id,
        std::uint8_t from_nation,
        std::uint8_t to_nation,
        simulation::WorldTime now) noexcept;

    DiplomaticSystem() = default;

    void initialize(
        const world::WorldMap& world,
        simulation::SimulationManager& sim,
        const AIConfig& config = AIConfig{}) noexcept;

    void reset() noexcept;

    /// Vinculaciones opcionales para ejecución real de transferencias económicas y territoriales.
    void attach_economy(economy::EconomySystem* econ) noexcept { econ_ = econ; }
    void attach_world_mut(world::WorldMap* world_mut) noexcept { world_mut_ = world_mut; }
    void attach_province_transfer_callback(ProvinceTransferCallback fn, void* ctx) noexcept {
        province_transfer_fn_ = fn;
        province_transfer_ctx_ = ctx;
    }

    /// Actualiza fricción fronteriza, expira propuestas pendientes, cláusulas temporales y tratados.
    void refresh_borders_and_proposals(const world::WorldMap& world, simulation::WorldTime now) noexcept;

    /// Configura relaciones y metadatos políticos históricos de enero de 1908 cuando el mapa
    /// coincide con el escenario de 30 entidades de Europa 1908.
    bool apply_historical_1908_diplomacy() noexcept;

    // --- Consultas de estado ---
    std::size_t nation_count() const noexcept { return nation_count_; }
    const std::string& nation_name(std::uint8_t nation_id) const noexcept;
    const NationPoliticalMeta& political_meta(std::uint8_t nation_id) const noexcept;
    void set_political_meta(std::uint8_t nation_id, const NationPoliticalMeta& meta) noexcept;

    const DiplomaticRelation& relation(std::uint8_t a, std::uint8_t b) const noexcept;
    std::int32_t global_popularity(std::uint8_t nation_id) const noexcept;
    void adjust_global_popularity(std::uint8_t nation_id, std::int32_t delta) noexcept;
    void adjust_opinion_and_trust(
        std::uint8_t a,
        std::uint8_t b,
        std::int32_t opinion_delta,
        std::int32_t trust_delta) noexcept;

    bool is_at_war(std::uint8_t a, std::uint8_t b) const noexcept;
    bool are_allied(std::uint8_t a, std::uint8_t b) const noexcept;
    bool has_non_aggression(std::uint8_t a, std::uint8_t b) const noexcept;

    /// Derecho de paso direccional: ¿puede la nación `mover` transitar por territorio de `owner`?
    bool can_transit(std::uint8_t mover, std::uint8_t owner) const noexcept;
    /// Visión de mapa direccional: ¿puede `viewer` ver territorio y tropas de `owner`?
    bool shares_vision(std::uint8_t viewer, std::uint8_t owner) const noexcept;
    /// Inteligencia compartida direccional: ¿recibe `viewer` informes/contactos de `provider`?
    bool shares_intel(std::uint8_t viewer, std::uint8_t provider) const noexcept;

    /// Consultas explícitas de concesiones unilaterales (grantor -> grantee).
    bool has_unilateral_rop(std::uint8_t grantor, std::uint8_t grantee) const noexcept;
    bool has_unilateral_vision(std::uint8_t grantor, std::uint8_t grantee) const noexcept;
    bool has_unilateral_intel(std::uint8_t grantor, std::uint8_t grantee) const noexcept;

    /// Embargos comerciales direccionales y efectivos para el mercado mundial.
    bool is_embargoed_by(std::uint8_t source, std::uint8_t target) const noexcept;
    bool is_embargoed(std::uint8_t a, std::uint8_t b) const noexcept;

    /// Indica si un estatus político de 1908 corresponde a un sujeto dependiente/vasallo.
    static bool is_subordinate_status(PoliticalStatus1908 st) noexcept;
    /// Devuelve true si `subject` es vasallo/colonia/protectorado/ocupado dependiente de `suzerain`.
    bool is_vassal_of(std::uint8_t subject, std::uint8_t suzerain) const noexcept;

    bool is_on_cooldown(std::uint8_t a, std::uint8_t b, simulation::WorldTime now) const noexcept;
    std::uint32_t count_active_wars(std::uint8_t nation_id) const noexcept;
    std::uint32_t count_allies(std::uint8_t nation_id) const noexcept;
    bool share_common_enemy(std::uint8_t a, std::uint8_t b) const noexcept;

    // --- Concesiones unilaterales y embargos ---
    bool set_right_of_passage(
        std::uint8_t grantor,
        std::uint8_t grantee,
        bool active,
        std::int64_t duration_seconds = 0,
        const char* reason_es = nullptr) noexcept;

    bool set_shared_vision(
        std::uint8_t grantor,
        std::uint8_t grantee,
        bool active,
        std::int64_t duration_seconds = 0,
        const char* reason_es = nullptr) noexcept;

    bool set_shared_intel(
        std::uint8_t grantor,
        std::uint8_t grantee,
        bool active,
        std::int64_t duration_seconds = 0,
        const char* reason_es = nullptr) noexcept;

    bool set_trade_embargo(
        std::uint8_t source,
        std::uint8_t target,
        bool active,
        std::int64_t duration_seconds = 0,
        const char* reason_es = nullptr) noexcept;

    // --- Acciones diplomáticas y acuerdos con consecuencias persistentes ---
    bool declare_war(
        std::uint8_t aggressor,
        std::uint8_t target,
        bool formal_declaration,
        const char* reason_es = nullptr) noexcept;

    bool propose_agreement(
        std::uint8_t from,
        std::uint8_t to,
        DiplomaticProposalKind kind,
        const char* reason_es = nullptr,
        std::uint32_t* out_proposal_id = nullptr) noexcept;

    /// Solicita formalmente a un aliado o socio que entre en una guerra activa contra `enemy_nation`.
    /// La guerra contra un país nunca arrastra automáticamente a terceros: cada socio decide aceptar o rechazar.
    bool propose_call_to_arms(
        std::uint8_t requester,
        std::uint8_t ally,
        std::uint8_t enemy_nation,
        bool is_defensive,
        const char* reason_es = nullptr,
        std::uint32_t* out_proposal_id = nullptr) noexcept;

    /// Propone un acuerdo bilateral con recursos, dinero, provincias, cláusulas unilaterales/recíprocas
    /// y duración opcional. Cada oferta queda explícitamente visible antes de aceptarse.
    bool propose_bilateral_offer(
        std::uint8_t from,
        std::uint8_t to,
        const TradeOfferTerms& terms,
        const char* reason_es = nullptr,
        std::int64_t expiration_seconds = 3 * simulation::kSecondsPerDay,
        std::uint32_t* out_proposal_id = nullptr,
        std::string* out_error = nullptr) noexcept;

    /// Valida de forma atómica si los términos siguen siendo ejecutables sin modificar nada.
    bool validate_offer_terms(
        std::uint8_t from,
        std::uint8_t to,
        const TradeOfferTerms& terms,
        std::string* out_error = nullptr) const noexcept;

    /// Describe explícitamente qué entrega cada nación para mostrarlo antes de aceptar.
    void describe_offer_terms(
        std::uint8_t from,
        std::uint8_t to,
        const TradeOfferTerms& terms,
        std::string& out_from_gives,
        std::string& out_to_gives) const;

    void describe_proposal(
        const DiplomaticProposal& pr,
        std::string& out_from_gives,
        std::string& out_to_gives) const;

    bool accept_proposal(std::uint32_t proposal_id, const char* note_es = nullptr) noexcept;
    bool reject_proposal(std::uint32_t proposal_id, const char* note_es = nullptr) noexcept;

    bool break_treaty(
        std::uint8_t breaker,
        std::uint8_t partner,
        const char* reason_es = nullptr) noexcept;

    bool breach_active_treaty(
        std::uint8_t breaker,
        std::uint32_t treaty_id,
        const char* reason_es = nullptr) noexcept;

    /// Fuerza estado diplomático directo (para escenarios reproducibles de prueba).
    bool set_relation_direct(
        std::uint8_t a,
        std::uint8_t b,
        DiplomaticState state,
        std::int32_t opinion,
        std::int32_t trust) noexcept;

    // --- Propuestas, tratados vigentes e historial completo ---
    const std::vector<DiplomaticProposal>& proposals() const noexcept { return proposals_; }
    const DiplomaticProposal* find_proposal(std::uint32_t proposal_id) const noexcept;
    std::vector<DiplomaticProposal> pending_proposals_for(std::uint8_t nation_id) const;
    std::vector<DiplomaticProposal> pending_proposals_from(std::uint8_t nation_id) const;

    const std::vector<ActiveTreaty>& active_treaties() const noexcept { return active_treaties_; }
    std::vector<ActiveTreaty> active_treaties_between(std::uint8_t a, std::uint8_t b) const;

    const AgreementHistoryRecord* recent_agreement(std::size_t reverse_index) const noexcept;
    std::size_t agreement_history_count() const noexcept { return history_count_; }

    const DiplomaticEventRecord* recent_event(std::size_t reverse_index) const noexcept;
    std::size_t event_count() const noexcept { return log_count_; }

    /// Cierra tratados, embargos, guerras y propuestas de una nación anexada por completo.
    void on_nation_eliminated(
        std::uint8_t eliminated_nation,
        std::uint8_t victor_nation,
        simulation::WorldTime now) noexcept;

    /// Predicado estático compatible con `MilitarySystem::set_hostility_predicate`.
    static bool hostility_predicate(void* ctx, std::uint8_t a, std::uint8_t b) noexcept;
    /// Predicado estático compatible con `MilitarySystem::set_transit_predicate`.
    static bool transit_predicate(void* ctx, std::uint8_t a, std::uint8_t b) noexcept;
    /// Callback estático compatible con `MilitarySystem::set_neutral_trespass_callback`.
    static void neutral_trespass_callback(
        void* ctx,
        std::uint8_t aggressor,
        std::uint8_t victim,
        std::uint16_t province_id) noexcept;

    std::uint64_t compute_checksum() const noexcept;

    bool export_binary(std::vector<std::uint8_t>& out) const noexcept;
    bool import_binary(const std::uint8_t* data, std::size_t size) noexcept;

private:
    bool valid_pair(std::uint8_t a, std::uint8_t b) const noexcept {
        return a < nation_count_ && b < nation_count_ && a != b;
    }
    DiplomaticRelation& relation_mut(std::uint8_t a, std::uint8_t b) noexcept;
    void apply_breach_penalties(
        std::uint8_t breaker,
        std::uint8_t victim,
        std::int32_t op_pen,
        std::int32_t tr_pen,
        std::int32_t pop_pen,
        bool notify_third_parties) noexcept;
    void check_and_breach_treaties_for_clause(
        std::uint8_t actor,
        std::uint8_t partner,
        bool revoked_rop,
        bool revoked_vision,
        bool revoked_intel,
        bool imposed_embargo,
        bool declared_war,
        const char* reason_es) noexcept;
    bool is_clause_protected_by_other_treaty(
        std::uint32_t excluded_treaty_id,
        std::uint8_t grantor,
        std::uint8_t grantee,
        int clause_kind) const noexcept;
    bool execute_province_transfer(
        std::uint16_t province_id,
        std::uint8_t from_nation,
        std::uint8_t to_nation,
        simulation::WorldTime now) noexcept;
    std::int32_t find_nation_by_name_fragment(const char* fragment) const noexcept;
    void record_agreement_history(
        std::uint32_t proposal_id,
        std::uint8_t from_nation,
        std::uint8_t to_nation,
        DiplomaticProposalKind kind,
        AgreementOutcome outcome,
        std::uint8_t actor_responsible,
        simulation::WorldTime created_time,
        simulation::WorldTime resolved_time,
        simulation::WorldTime expires_time,
        const std::string& from_gives,
        const std::string& to_gives,
        const char* note_es) noexcept;
    void record_event(
        simulation::WorldTime now,
        std::uint8_t a,
        std::uint8_t b,
        DiplomaticState new_state,
        bool betrayal,
        const char* fmt,
        ...) noexcept;

    std::size_t nation_count_ = 0;
    const world::WorldMap* world_ = nullptr;
    world::WorldMap* world_mut_ = nullptr;
    simulation::SimulationManager* sim_ = nullptr;
    economy::EconomySystem* econ_ = nullptr;
    AIConfig config_ = {};

    ProvinceTransferCallback province_transfer_fn_ = nullptr;
    void* province_transfer_ctx_ = nullptr;

    std::array<std::array<DiplomaticRelation, kMaxAINations>, kMaxAINations> matrix_ = {};
    std::array<std::int32_t, kMaxAINations> popularity_ = {};
    std::array<std::string, kMaxAINations> nation_names_;
    std::array<NationPoliticalMeta, kMaxAINations> political_meta_ = {};
    std::vector<DiplomaticProposal> proposals_;
    std::vector<ActiveTreaty> active_treaties_;
    std::uint32_t next_proposal_id_ = 1U;
    std::uint32_t next_treaty_id_ = 1U;
    std::uint32_t next_agreement_id_ = 1U;

    std::array<AgreementHistoryRecord, kDiplomaticHistoryCapacity> history_ = {};
    std::size_t history_head_ = 0;
    std::size_t history_count_ = 0;

    std::array<DiplomaticEventRecord, kDiplomaticLogCapacity> log_ = {};
    std::size_t log_head_ = 0;
    std::size_t log_count_ = 0;
};

} // namespace engine::ai

#endif // ENGINE_AI_DIPLOMACY_SYSTEM_HPP
