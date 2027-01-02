#ifndef ENGINE_AI_AI_MANAGER_HPP
#define ENGINE_AI_AI_MANAGER_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "engine/ai/ai_components.hpp"
#include "engine/ai/ai_types.hpp"
#include "engine/ai/diplomacy_system.hpp"
#include "engine/ai/doctrine_manager.hpp"
#include "engine/ai/intelligence_system.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/military/military_system.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/world/world_types.hpp"

namespace engine::ai {

/// Instancia independiente de IA asignada a una nación.
struct NationAI {
    std::uint8_t nation_id = world::kNoNation;
    bool ai_controlled = true;
    std::int32_t initial_provinces = 0;

    PersonalitySystem personality;
    ThreatAssessment threats;
    GoalManager goals;
    DecisionEngine decisions;
    StrategicPlanner planner;
    EconomicAI econ_ai;
    LogisticsAI logistics_ai;
    TacticalAI tactical_ai;
    MilitaryAI military_ai;
    DiplomaticAI diplomatic_ai;
    IntelligenceAI intel_ai;
    StrategicAI strategic_ai;

    EconomicPlan last_econ_plan = {};
    SliderHysteresisState slider_state = {};
    std::int32_t decisions_made = 0;
    std::int32_t units_recruited = 0;
    std::int32_t diplomatic_actions = 0;
    std::int32_t espionage_ops_run = 0;
    std::int32_t retreats_ordered = 0;
    std::int32_t planning_errors = 0;
    std::int32_t buildings_built = 0;
    std::int32_t buildings_upgraded = 0;
    std::int32_t buildings_disabled = 0;
    std::int32_t buildings_reactivated = 0;
    std::int32_t buildings_repaired = 0;
    std::int32_t constructions_cancelled = 0;
    std::int32_t recruits_cancelled = 0;
    std::int32_t units_disbanded = 0;
    std::int32_t market_sales = 0;
    std::int32_t market_purchases = 0;
    std::int32_t slider_adjustments = 0;
    std::int32_t fiscal_recoveries = 0;
    std::int32_t trade_offers_sent = 0;
    std::int32_t last_battle_count_seen = 0;
    std::int32_t last_territory_count_seen = 0;
    simulation::WorldTime last_eval_time = 0;
};

/// Gestor central determinista y monohilo de IA, Diplomacia, Doctrina e Inteligencia.
/// Integrado exclusivamente mediante eventos discretos en SimulationManager (cero lógica en fotogramas).
class AIManager final : public simulation::ISimulationSubsystem {
public:
    AIManager() = default;

    std::uint16_t subsystem_id() const noexcept override { return kAISubsystemId; }
    const char* subsystem_name() const noexcept override { return "IA, Diplomacia e Inteligencia"; }

    core::Error initialize(
        world::WorldMap& world,
        simulation::SimulationManager& sim,
        economy::EconomySystem& econ,
        military::MilitarySystem& mil,
        const AIConfig& config = AIConfig{},
        std::uint8_t player_nation_id = 0) noexcept;

    void reset() noexcept;

    /// Conecta subsistemas opcionales para construcción automática, comercio real y coaliciones.
    void attach_province_manager(province::ProvinceManager* pm) noexcept { pm_ = pm; }
    void attach_world_market(economy::WorldMarket* market) noexcept { market_ = market; }
    void attach_victory_system(victory::CoalitionVictorySystem* victory) noexcept { victory_ = victory; }

    void on_simulation_event(
        const simulation::SimulationEvent& event,
        const simulation::SimulationTick& tick) override;

    // --- Control de naciones ---
    void set_nation_ai_controlled(std::uint8_t nation_id, bool controlled) noexcept;
    bool is_nation_ai_controlled(std::uint8_t nation_id) const noexcept;
    void set_nation_personality(std::uint8_t nation_id, PersonalityType type) noexcept;

    /// Asigna a cada nación una personalidad elegida al azar del pool de 7 tipos,
    /// sustituyendo por completo los defaults del escenario (incluidos los overrides
    /// por nombre). Usado cuando el jugador activa "Personalidades aleatorias" en el
    /// setup de campaña o espectador.
    void assign_random_personalities() noexcept;
    void on_nation_eliminated(
        std::uint8_t eliminated_nation,
        std::uint8_t victor_nation,
        simulation::WorldTime now) noexcept;

    /// Fuerza una evaluación inmediata de una categoría (útil para pruebas deterministas).
    void run_strategic_eval_now(std::uint8_t nation_id);
    void run_economic_eval_now(std::uint8_t nation_id);
    void run_military_eval_now(std::uint8_t nation_id);
    void run_tactical_eval_now(std::uint8_t nation_id);
    void run_diplomatic_eval_now(std::uint8_t nation_id);
    void run_intel_eval_now(std::uint8_t nation_id);

    // --- Acceso a subsistemas ---
    DoctrineManager& doctrine() noexcept { return doctrine_; }
    const DoctrineManager& doctrine() const noexcept { return doctrine_; }

    DiplomaticSystem& diplomacy() noexcept { return diplomacy_; }
    const DiplomaticSystem& diplomacy() const noexcept { return diplomacy_; }

    IntelligenceSystem& intelligence() noexcept { return intelligence_; }
    const IntelligenceSystem& intelligence() const noexcept { return intelligence_; }

    const AIConfig& config() const noexcept { return config_; }
    AIConfig& mutable_config() noexcept { return config_; }

    std::size_t nation_count() const noexcept { return nations_.size(); }
    const NationAI* nation_ai(std::uint8_t nation_id) const noexcept;
    NationAI* nation_ai_mut(std::uint8_t nation_id) noexcept;

    /// Métricas agregadas para evaluación automatizada y ajuste de pesos offline.
    NationEvaluation evaluate_nation_metrics(std::uint8_t nation_id) const noexcept;
    const AIDiagnostics& diagnostics() const noexcept { return diagnostics_; }
    std::uint64_t compute_checksum() const noexcept;

    bool export_binary(std::vector<std::uint8_t>& out) const noexcept;
    bool import_binary(const std::uint8_t* data, std::size_t size) noexcept;

private:
    AIContext make_context(std::uint8_t nation_id, simulation::WorldTime now) noexcept;
    void schedule_initial_events(simulation::WorldTime now);
    void assign_default_personalities() noexcept;

    AIConfig config_ = {};
    std::uint8_t player_nation_id_ = 0;
    world::WorldMap* world_ = nullptr;
    simulation::SimulationManager* sim_ = nullptr;
    economy::EconomySystem* econ_ = nullptr;
    military::MilitarySystem* mil_ = nullptr;
    province::ProvinceManager* pm_ = nullptr;
    economy::WorldMarket* market_ = nullptr;
    victory::CoalitionVictorySystem* victory_ = nullptr;

    DoctrineManager doctrine_;
    DiplomaticSystem diplomacy_;
    IntelligenceSystem intelligence_;
    std::vector<NationAI> nations_;

    AIDiagnostics diagnostics_ = {};
    bool initialized_ = false;
};

} // namespace engine::ai

#endif // ENGINE_AI_AI_MANAGER_HPP
