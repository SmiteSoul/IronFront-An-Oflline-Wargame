#ifndef ENGINE_AI_INTELLIGENCE_SYSTEM_HPP
#define ENGINE_AI_INTELLIGENCE_SYSTEM_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "engine/ai/ai_types.hpp"
#include "engine/ai/diplomacy_system.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/military/military_system.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/world/world_types.hpp"

namespace engine::ai {

/// Vista estrictamente limitada de conocimiento que posee una nación sobre el mundo.
/// Garantiza que la IA y el jugador usen el mismo modelo de niebla de guerra.
struct NationIntelView {
    std::uint8_t nation_id = world::kNoNation;
    std::vector<ProvinceIntel> provinces;
    std::array<ForeignNationIntel, kMaxAINations> nations = {};
    std::vector<ObservedArmyContact> observed_contacts;
    std::vector<ObservedConstructionReport> observed_constructions;
    std::vector<InterceptedDiplomaticReport> intercepted_diplo;
    std::vector<MilitaryPrepAlert> prep_alerts;
    std::int32_t counter_intel_bonus = 0; // 0..60
    simulation::WorldTime last_refresh_time = 0;
};

/// Sistema de inteligencia, red persistente de agentes, espionaje y niebla de guerra.
/// Separa explícitamente el estado real del mundo de lo que cada nación conoce.
class IntelligenceSystem {
public:
    IntelligenceSystem() = default;

    void initialize(
        const world::WorldMap& world,
        simulation::SimulationManager& sim,
        economy::EconomySystem& econ,
        military::MilitarySystem& mil,
        DiplomaticSystem& diplo,
        const AIConfig& config = AIConfig{}) noexcept;

    void reset() noexcept;

    /// Actualiza la visión directa (propias + aliadas + fronteras adyacentes) y decae
    /// la confianza de la información histórica antigua.
    void refresh_nation_intel(std::uint8_t nation_id, simulation::WorldTime now) noexcept;
    void refresh_all_intel(simulation::WorldTime now) noexcept;

    /// Lanza una operación puntual clásica de espionaje (descuenta dinero vía EconomySystem y
    /// programa su resolución mediante evento discreto en SimulationManager).
    core::Error launch_espionage_op(
        std::uint8_t actor_nation,
        std::uint8_t target_nation,
        std::uint16_t target_province,
        EspionageOpType type,
        std::uint32_t* out_op_id = nullptr) noexcept;

    /// Resuelve el evento discreto de finalización de espionaje puntual.
    void handle_espionage_event(const simulation::SimulationEvent& ev, simulation::WorldTime now) noexcept;

    // --- Red persistente de agentes de espionaje (Prompt 16) ---

    /// Recluta un agente en reserva para `owner_nation` (coste de reclutamiento + mantenimiento diario).
    core::Error recruit_agent(
        std::uint8_t owner_nation,
        std::uint32_t* out_agent_id = nullptr) noexcept;

    /// Asigna un agente disponible (en reserva o activo) a una provincia, capital u objetivo estratégico.
    core::Error assign_agent(
        std::uint32_t agent_id,
        std::uint8_t target_nation,
        std::uint16_t target_province,
        AgentTargetKind target_kind,
        AgentMissionType mission) noexcept;

    /// Retira un agente de su despliegue activo y lo devuelve a reserva sin coste de operación.
    core::Error withdraw_agent(std::uint32_t agent_id) noexcept;

    /// Traslada un agente a una nueva provincia/nación/misión con tiempo discreto de reubicación.
    core::Error transfer_agent(
        std::uint32_t agent_id,
        std::uint8_t target_nation,
        std::uint16_t target_province,
        AgentTargetKind target_kind,
        AgentMissionType mission) noexcept;

    /// Inicia la extracción/recuperación de un agente capturado (coste + evento discreto).
    core::Error recover_agent(std::uint32_t agent_id) noexcept;

    /// Resuelve eventos discretos de despliegue, ciclo operativo, traslado o extracción de agentes.
    void handle_agent_event(const simulation::SimulationEvent& ev, simulation::WorldTime now) noexcept;

    /// Resuelve el evento diario discreto de mantenimiento de agentes y expiración de sabotajes.
    void handle_sabotage_tick_event(const simulation::SimulationEvent& ev, simulation::WorldTime now) noexcept;

    /// Ejecuta inmediatamente un ciclo diario de mantenimiento de red y caducidad de sabotajes.
    void run_daily_agent_upkeep_and_sabotage_now(simulation::WorldTime now) noexcept;

    /// Desactiva operaciones, sabotajes y despliegues de agentes vinculados a una nación eliminada.
    void on_nation_eliminated(std::uint8_t eliminated_nation, simulation::WorldTime now) noexcept;

    /// Aplica un informe de reconocimiento directo (útil para pruebas deterministas y globos).
    void inject_recon_report(
        std::uint8_t viewer_nation,
        std::uint16_t target_province,
        std::int32_t confidence_pct = 90) noexcept;

    // --- Consultas de solo lectura (niebla de guerra) ---
    const NationIntelView* nation_view(std::uint8_t nation_id) const noexcept;
    const ProvinceIntel* province_intel(std::uint8_t viewer, std::uint16_t province_id) const noexcept;
    const ForeignNationIntel* foreign_intel(std::uint8_t viewer, std::uint8_t target_nation) const noexcept;
    std::uint32_t active_ops_count(std::uint8_t actor_nation) const noexcept;
    const std::vector<ActiveEspionageOp>& active_ops() const noexcept { return active_ops_; }

    const SpyAgent* find_agent(std::uint32_t agent_id) const noexcept;
    SpyAgent* find_agent_mut(std::uint32_t agent_id) noexcept;
    std::vector<SpyAgent> agents_of(std::uint8_t owner_nation) const;
    const std::vector<SpyAgent>& all_agents() const noexcept { return agents_; }
    std::size_t active_agents_count(std::uint8_t owner_nation) const noexcept;

    const std::vector<ActiveSabotageEffect>& active_sabotages() const noexcept { return sabotage_effects_; }
    std::vector<ActiveSabotageEffect> active_sabotages_on_province(std::uint16_t province_id) const;
    std::int32_t province_military_sabotage_delay_pct(std::uint16_t province_id) const noexcept;
    std::int32_t province_economic_sabotage_penalty_pct(std::uint16_t province_id) const noexcept;
    std::int32_t province_counter_intel_pct(std::uint16_t province_id, std::uint8_t owner_nation) const noexcept;

    const IntelEventRecord* recent_event(std::size_t reverse_index) const noexcept;
    std::size_t event_count() const noexcept { return log_count_; }

    std::uint64_t ops_launched() const noexcept { return ops_launched_; }
    std::uint64_t ops_succeeded() const noexcept { return ops_succeeded_; }
    std::uint64_t ops_detected() const noexcept { return ops_detected_; }

    std::uint64_t agents_recruited() const noexcept { return agents_recruited_; }
    std::uint64_t agents_captured() const noexcept { return agents_captured_; }
    std::uint64_t agents_recovered() const noexcept { return agents_recovered_; }
    std::uint64_t sabotages_applied() const noexcept { return sabotages_applied_; }
    std::uint64_t diplo_intercepts() const noexcept { return diplo_intercepts_; }
    std::uint64_t strategic_thefts() const noexcept { return strategic_thefts_; }

    /// Genera informe de depuración en español de la red de agentes, sabotajes y niebla de guerra.
    std::string build_debug_report_es(std::uint8_t viewer_nation) const;

    std::uint64_t compute_checksum() const noexcept;

    bool export_binary(std::vector<std::uint8_t>& out) const noexcept;
    bool import_binary(const std::uint8_t* data, std::size_t size) noexcept;

    /// Gancho opcional para ocultar guarnición ante fortalezas nivel >= 2 salvo espionaje directo.
    using FortressConcealmentProvider = std::int32_t (*)(void* ctx, std::uint16_t province_id) noexcept;
    void set_fortress_concealment_provider(FortressConcealmentProvider fn, void* ctx) noexcept {
        fortress_conceal_fn_ = fn;
        fortress_conceal_ctx_ = ctx;
    }

    /// Gancho opcional para aplicar daño real de sabotaje sobre edificios provinciales.
    using SabotageBuildingCallback = bool (*)(
        void* ctx,
        std::uint16_t province_id,
        std::uint8_t actor_nation,
        std::uint8_t target_nation,
        simulation::WorldTime now) noexcept;
    void set_sabotage_building_callback(SabotageBuildingCallback fn, void* ctx) noexcept {
        sabotage_bld_fn_ = fn;
        sabotage_bld_ctx_ = ctx;
    }

    /// Gancho opcional para sabotaje dirigido (económico vs militar) sobre edificios provinciales.
    using TargetedSabotageCallback = bool (*)(
        void* ctx,
        std::uint16_t province_id,
        std::uint8_t actor_nation,
        std::uint8_t target_nation,
        bool is_military,
        simulation::WorldTime now) noexcept;
    void set_targeted_sabotage_callback(TargetedSabotageCallback fn, void* ctx) noexcept {
        targeted_sabotage_fn_ = fn;
        targeted_sabotage_ctx_ = ctx;
    }

    /// Gancho opcional para ajustar moderadamente la moral provincial por sabotaje o restauración.
    using MoraleSabotageCallback = bool (*)(
        void* ctx,
        std::uint16_t province_id,
        std::int32_t morale_delta) noexcept;
    void set_morale_sabotage_callback(MoraleSabotageCallback fn, void* ctx) noexcept {
        morale_sabotage_fn_ = fn;
        morale_sabotage_ctx_ = ctx;
    }

    /// Gancho opcional para consultar obras activas y en cola de una provincia vigilada.
    using ConstructionQueryCallback = bool (*)(
        void* ctx,
        std::uint16_t province_id,
        std::int32_t& out_active_type,
        std::int32_t& out_target_level,
        std::int32_t& out_progress_pct,
        std::int32_t& out_queue_count) noexcept;
    void set_construction_query_callback(ConstructionQueryCallback fn, void* ctx) noexcept {
        construction_query_fn_ = fn;
        construction_query_ctx_ = ctx;
    }

    /// Gancho opcional para consultar la capital efectiva de una nación.
    using CapitalQueryCallback = std::uint16_t (*)(void* ctx, std::uint8_t nation_id) noexcept;
    void set_capital_query_callback(CapitalQueryCallback fn, void* ctx) noexcept {
        capital_query_fn_ = fn;
        capital_query_ctx_ = ctx;
    }

private:
    std::int32_t estimate_army_strength_noisy(
        const military::Army& army,
        std::uint8_t viewer,
        std::int32_t confidence_pct) const noexcept;

    void upsert_contact(
        NationIntelView& view,
        const military::Army& army,
        std::int32_t strength_est,
        std::int32_t confidence_pct,
        simulation::WorldTime now) noexcept;

    void upsert_construction_report(
        NationIntelView& view,
        const ObservedConstructionReport& rep) noexcept;

    void upsert_intercepted_diplo(
        NationIntelView& view,
        const InterceptedDiplomaticReport& rep) noexcept;

    void upsert_military_prep_alert(
        NationIntelView& view,
        const MilitaryPrepAlert& alert) noexcept;

    void schedule_agent_event(SpyAgent& agent, std::int64_t delay_seconds, const char* label) noexcept;
    void schedule_next_sabotage_tick(simulation::WorldTime from_time) noexcept;
    void execute_agent_mission_cycle(SpyAgent& agent, simulation::WorldTime now) noexcept;
    bool apply_persistent_sabotage(
        std::uint8_t actor_nation,
        std::uint8_t target_nation,
        std::uint16_t province_id,
        bool is_military,
        std::int32_t efficiency_pct,
        simulation::WorldTime now) noexcept;
    bool is_target_capital(std::uint8_t target_nation, std::uint16_t province_id) const noexcept;

    void record_event(
        simulation::WorldTime now,
        std::uint8_t actor,
        std::uint8_t target,
        EspionageOpType type,
        bool succeeded,
        bool detected,
        const char* fmt,
        ...) noexcept;

    const world::WorldMap* world_ = nullptr;
    simulation::SimulationManager* sim_ = nullptr;
    economy::EconomySystem* econ_ = nullptr;
    military::MilitarySystem* mil_ = nullptr;
    DiplomaticSystem* diplo_ = nullptr;
    AIConfig config_ = {};

    std::vector<NationIntelView> views_;
    std::vector<ActiveEspionageOp> active_ops_;
    std::vector<SpyAgent> agents_;
    std::vector<ActiveSabotageEffect> sabotage_effects_;
    mutable std::vector<std::uint8_t> vis_conf_scratch_;

    std::uint32_t next_op_id_ = 1U;
    std::uint32_t next_agent_id_ = 1U;
    std::int64_t next_agent_token_ = 1;
    std::uint32_t next_sabotage_id_ = 1U;
    std::uint32_t next_intercept_id_ = 1U;
    simulation::EventId daily_tick_event_id_ = simulation::kInvalidEventId;

    std::array<IntelEventRecord, kIntelLogCapacity> log_ = {};
    std::size_t log_head_ = 0;
    std::size_t log_count_ = 0;

    std::uint64_t ops_launched_ = 0;
    std::uint64_t ops_succeeded_ = 0;
    std::uint64_t ops_detected_ = 0;
    std::uint64_t agents_recruited_ = 0;
    std::uint64_t agents_captured_ = 0;
    std::uint64_t agents_recovered_ = 0;
    std::uint64_t sabotages_applied_ = 0;
    std::uint64_t diplo_intercepts_ = 0;
    std::uint64_t strategic_thefts_ = 0;

    FortressConcealmentProvider fortress_conceal_fn_ = nullptr;
    void* fortress_conceal_ctx_ = nullptr;
    SabotageBuildingCallback sabotage_bld_fn_ = nullptr;
    void* sabotage_bld_ctx_ = nullptr;
    TargetedSabotageCallback targeted_sabotage_fn_ = nullptr;
    void* targeted_sabotage_ctx_ = nullptr;
    MoraleSabotageCallback morale_sabotage_fn_ = nullptr;
    void* morale_sabotage_ctx_ = nullptr;
    ConstructionQueryCallback construction_query_fn_ = nullptr;
    void* construction_query_ctx_ = nullptr;
    CapitalQueryCallback capital_query_fn_ = nullptr;
    void* capital_query_ctx_ = nullptr;
};

} // namespace engine::ai

#endif // ENGINE_AI_INTELLIGENCE_SYSTEM_HPP
