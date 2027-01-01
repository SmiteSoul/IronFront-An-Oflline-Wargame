#ifndef ENGINE_AI_AI_COMPONENTS_HPP
#define ENGINE_AI_AI_COMPONENTS_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "engine/ai/ai_types.hpp"
#include "engine/ai/diplomacy_system.hpp"
#include "engine/ai/doctrine_manager.hpp"
#include "engine/ai/intelligence_system.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/military/military_system.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/world/world_types.hpp"

namespace engine::province { class ProvinceManager; }
namespace engine::economy { class WorldMarket; }
namespace engine::victory { class CoalitionVictorySystem; }

namespace engine::ai {

/// Contexto compartido de solo lectura/acción proporcionado a los submódulos de una NationAI.
struct AIContext {
    std::uint8_t nation_id = world::kNoNation;
    const world::WorldMap* world = nullptr;
    simulation::SimulationManager* sim = nullptr;
    economy::EconomySystem* econ = nullptr;
    military::MilitarySystem* mil = nullptr;
    province::ProvinceManager* pm = nullptr;
    economy::WorldMarket* market = nullptr;
    victory::CoalitionVictorySystem* victory = nullptr;
    DiplomaticSystem* diplo = nullptr;
    IntelligenceSystem* intel = nullptr;
    const DoctrineManager* doctrine = nullptr;
    const AIConfig* config = nullptr;
    simulation::WorldTime now = 0;

    const char* nation_name(std::uint8_t nid) const noexcept;
    const char* province_name(std::uint16_t pid) const noexcept;
    std::uint16_t capital_province(std::uint8_t nid) const noexcept;
    std::int32_t own_total_strength() const noexcept;
    std::int32_t own_province_count() const noexcept;
};

/// Gestiona la personalidad estratégica de una nación y su evolución moderada.
class PersonalitySystem {
public:
    void set_profile(PersonalityType type) noexcept;
    PersonalityType profile() const noexcept { return type_; }
    const PersonalityWeights& weights() const noexcept { return weights_; }

    /// Ajusta moderadamente los pesos según la situación sin giros bruscos.
    void evolve(const EconomicPlan& econ_plan, const ThreatReport& threats, bool allow_drift) noexcept;
    void restore_state(PersonalityType type, const PersonalityWeights& weights) noexcept {
        type_ = type;
        weights_ = weights;
    }

    static PersonalityWeights base_weights_for(PersonalityType type) noexcept;

private:
    PersonalityType type_ = PersonalityType::Balanced;
    PersonalityWeights weights_ = {};
};

/// Evalúa amenazas fronterizas, dos frentes y peligro sobre la capital usando
/// estrictamente la vista de inteligencia de la nación (sin hacer trampas).
class ThreatAssessment {
public:
    ThreatReport evaluate(const AIContext& ctx) const;
    const ThreatReport& last_report() const noexcept { return last_report_; }
    void set_last_report(const ThreatReport& report) noexcept { last_report_ = report; }

private:
    mutable ThreatReport last_report_ = {};
};

/// Administra objetivos estratégicos con creación, priorización, cumplimiento y abandono.
class GoalManager {
public:
    void reset() noexcept {
        goals_.clear();
        next_goal_id_ = 1U;
    }

    void update_goals(
        const AIContext& ctx,
        const PersonalityWeights& weights,
        const EconomicPlan& econ_plan,
        const ThreatReport& threats,
        const DoctrineManager& doctrine);

    const std::vector<StrategicGoal>& goals() const noexcept { return goals_; }
    const StrategicGoal* primary_goal() const noexcept;
    std::uint32_t next_goal_id() const noexcept { return next_goal_id_; }
    void restore_state(std::vector<StrategicGoal> goals, std::uint32_t next_goal_id) noexcept {
        goals_ = std::move(goals);
        next_goal_id_ = next_goal_id;
    }

private:
    void upsert_goal(
        GoalType type,
        std::int32_t score,
        std::uint8_t target_nation,
        std::uint16_t target_province,
        economy::ResourceId res,
        simulation::WorldTime now,
        const char* reason_es);

    std::vector<StrategicGoal> goals_;
    std::uint32_t next_goal_id_ = 1U;
};

/// Motor de puntuación de alternativas con desglose de factores, doctrina y explicación legible.
class DecisionEngine {
public:
    void reset() noexcept {
        log_head_ = 0;
        log_count_ = 0;
    }

    /// Evalúa las opciones candidatas, elige la de mayor puntuación y registra el motivo.
    int choose_best(
        std::uint8_t nation_id,
        simulation::WorldTime now,
        const std::vector<DecisionOption>& options,
        const char* error_note = nullptr) noexcept;

    void record_direct(
        std::uint8_t nation_id,
        simulation::WorldTime now,
        const char* category,
        std::int32_t score,
        std::int32_t alternatives,
        const char* doctrine_ref,
        const char* summary,
        const char* error_note = nullptr) noexcept;

    void record_detailed(
        std::uint8_t nation_id,
        simulation::WorldTime now,
        const char* category,
        std::int32_t score,
        std::int32_t alternatives,
        const char* doctrine_ref,
        const char* detected,
        const char* objective,
        const char* action_executed,
        const char* rejected_reason,
        const char* error_note = nullptr) noexcept;

    const AIDecisionRecord* recent(std::size_t reverse_index) const noexcept;
    std::size_t count() const noexcept { return log_count_; }
    const std::array<AIDecisionRecord, kDecisionLogCapacity>& raw_log() const noexcept { return log_; }
    std::size_t raw_head() const noexcept { return log_head_; }
    void restore_raw(
        const std::array<AIDecisionRecord, kDecisionLogCapacity>& log,
        std::size_t head,
        std::size_t count) noexcept {
        log_ = log;
        log_head_ = head;
        log_count_ = count;
    }

private:
    std::array<AIDecisionRecord, kDecisionLogCapacity> log_ = {};
    std::size_t log_head_ = 0;
    std::size_t log_count_ = 0;
};

/// Planificador de campañas militares (defensa, ofensiva, concentración, reserva y anfibias).
class StrategicPlanner {
public:
    void reset() noexcept {
        campaigns_.clear();
        next_campaign_id_ = 1U;
        campaigns_created_ = 0;
        campaigns_cancelled_ = 0;
    }

    Campaign* create_or_update_campaign(
        CampaignKind kind,
        std::uint8_t target_nation,
        std::uint16_t target_province,
        std::uint16_t staging_province,
        std::int32_t required_strength,
        std::int32_t estimated_risk_pct,
        bool is_amphibious,
        simulation::WorldTime now,
        const char* start_cond,
        const char* cancel_cond,
        const char* risk_summary);

    void prune_and_validate(const AIContext& ctx, std::int32_t& out_cancelled_count);

    std::vector<Campaign>& campaigns_mut() noexcept { return campaigns_; }
    const std::vector<Campaign>& campaigns() const noexcept { return campaigns_; }
    std::uint32_t active_count() const noexcept;
    std::int32_t campaigns_created() const noexcept { return campaigns_created_; }
    std::int32_t campaigns_cancelled() const noexcept { return campaigns_cancelled_; }
    std::uint32_t next_campaign_id() const noexcept { return next_campaign_id_; }
    void restore_state(
        std::vector<Campaign> campaigns,
        std::uint32_t next_campaign_id,
        std::int32_t created,
        std::int32_t cancelled) noexcept {
        campaigns_ = std::move(campaigns);
        next_campaign_id_ = next_campaign_id;
        campaigns_created_ = created;
        campaigns_cancelled_ = cancelled;
    }

private:
    std::vector<Campaign> campaigns_;
    std::uint32_t next_campaign_id_ = 1U;
    std::int32_t campaigns_created_ = 0;
    std::int32_t campaigns_cancelled_ = 0;
};

/// Contadores de acciones ejecutadas por EconomicAI en un ciclo de evaluación.
struct EconomicActionStats {
    std::int32_t recruited = 0;
    std::int32_t recruits_cancelled = 0;
    std::int32_t units_disbanded = 0;
    std::int32_t buildings_built = 0;
    std::int32_t buildings_upgraded = 0;
    std::int32_t buildings_disabled = 0;
    std::int32_t buildings_reactivated = 0;
    std::int32_t buildings_repaired = 0;
    std::int32_t constructions_cancelled = 0;
    std::int32_t market_sales = 0;
    std::int32_t market_purchases = 0;
    std::int32_t slider_adjustments = 0;
    std::int32_t fiscal_recoveries = 0;
    std::int32_t trade_offers_sent = 0;
    std::int32_t errors = 0;
};

/// IA económica: previsión 7/30 días, recuperación fiscal sin trampas, sliders con
/// histéresis, construcción rentable, mercado y reclutamiento sostenible.
class EconomicAI {
public:
    EconomicPlan analyze(const AIContext& ctx, SliderHysteresisState* hyst = nullptr) const;

    void execute(
        const AIContext& ctx,
        const PersonalityWeights& weights,
        const EconomicPlan& plan,
        const ThreatReport& threats,
        DecisionEngine& decisions,
        std::int32_t& out_recruited,
        std::int32_t& out_errors);

    void execute_full(
        const AIContext& ctx,
        const PersonalityWeights& weights,
        const EconomicPlan& plan,
        const ThreatReport& threats,
        SliderHysteresisState& hyst,
        DecisionEngine& decisions,
        EconomicActionStats& out_stats);

    const EconomicPlan& last_plan() const noexcept { return last_plan_; }
    void set_last_plan(const EconomicPlan& plan) noexcept { last_plan_ = plan; }

private:
    void manage_sliders_with_hysteresis(
        const AIContext& ctx,
        const EconomicPlan& plan,
        SliderHysteresisState& hyst,
        DecisionEngine& decisions,
        EconomicActionStats& stats);

    void execute_fiscal_recovery(
        const AIContext& ctx,
        const PersonalityWeights& weights,
        const EconomicPlan& plan,
        const ThreatReport& threats,
        SliderHysteresisState& hyst,
        DecisionEngine& decisions,
        EconomicActionStats& stats);

    void execute_market_operations(
        const AIContext& ctx,
        const EconomicPlan& plan,
        DecisionEngine& decisions,
        EconomicActionStats& stats);

    void execute_construction_ai(
        const AIContext& ctx,
        const PersonalityWeights& weights,
        const EconomicPlan& plan,
        const ThreatReport& threats,
        DecisionEngine& decisions,
        EconomicActionStats& stats);

    void execute_disband_surplus_if_needed(
        const AIContext& ctx,
        const EconomicPlan& plan,
        const ThreatReport& threats,
        SliderHysteresisState& hyst,
        DecisionEngine& decisions,
        EconomicActionStats& stats);

    military::UnitType pick_unit_type(
        const AIContext& ctx,
        const PersonalityWeights& weights,
        const ThreatReport& threats,
        std::uint16_t province_id) const noexcept;

    bool select_recruit_target(
        const AIContext& ctx,
        const PersonalityWeights& weights,
        const EconomicPlan& plan,
        const ThreatReport& threats,
        military::UnitType& out_type,
        std::uint16_t& out_province) const noexcept;

    mutable EconomicPlan last_plan_ = {};
};

/// IA logística y de operaciones anfibias usando obligatoriamente `MilitarySystem::naval_graph()`.
class LogisticsAI {
public:
    /// Busca una invasión anfibia viable sobre islas o costas hostiles separadas por mar.
    bool plan_and_execute_amphibious(
        const AIContext& ctx,
        const ThreatReport& threats,
        StrategicPlanner& planner,
        DecisionEngine& decisions,
        std::int32_t& out_amphibious_planned);

    /// Tránsito por mar cuando la ruta terrestre hacia un objetivo de campaña
    /// está bloqueada por una nación neutral (sin derecho de paso concedido):
    /// embarca un ejército en un puerto, lo navega alrededor del bloqueador
    /// y lo desembarca en una costa más allá, para seguir por tierra.
    bool plan_sea_transit(
        const AIContext& ctx,
        const ThreatReport& threats,
        StrategicPlanner& planner,
        DecisionEngine& decisions,
        std::int32_t& out_transit_planned);

    /// Coordina escoltas de convoyes, patrullas submarinas/costeras y bloqueo/bombardeo naval.
    void execute_naval_warfare_and_patrols(
        const AIContext& ctx,
        const ThreatReport& threats,
        DecisionEngine& decisions,
        std::int32_t& out_orders);

    /// Evalúa si existe suficiente capacidad de transporte y ruta naval segura.
    bool validate_naval_crossing(
        const AIContext& ctx,
        std::uint32_t fleet_id,
        std::uint16_t dest_province,
        std::int32_t army_cargo_weight,
        std::vector<std::uint32_t>& out_route,
        std::int32_t& out_risk_pct) const noexcept;
};

/// IA táctica: posturas de combate, retiradas, fusión/división de pilas (regla 20/50) y apoyo a distancia.
class TacticalAI {
public:
    void execute(
        const AIContext& ctx,
        const ThreatReport& threats,
        DecisionEngine& decisions,
        std::int32_t& out_retreats,
        std::int32_t& out_errors);

    std::uint64_t posture_changes() const noexcept { return posture_changes_; }
    std::uint64_t attack_moves_ordered() const noexcept { return attack_moves_ordered_; }

private:
    /// Doctrina de posturas inspirada en guías/veteranos de Supremacy 1914:
    /// defensa en fortalezas/puercoespín, ofensiva/attack-move al abrir brecha con superioridad,
    /// pasiva para retirar y recuperar pilas con moral o salud crítica.
    void manage_combat_postures(
        const AIContext& ctx,
        const ThreatReport& threats,
        DecisionEngine& decisions) noexcept;

    std::uint64_t posture_changes_ = 0;
    std::uint64_t attack_moves_ordered_ = 0;
};

/// IA militar estratégica: guarniciones, reservas, ofensivas y defensa de múltiples frentes.
class MilitaryAI {
public:
    void execute(
        const AIContext& ctx,
        const PersonalityWeights& weights,
        const EconomicPlan& econ_plan,
        const ThreatReport& threats,
        StrategicPlanner& planner,
        LogisticsAI& logistics,
        DecisionEngine& decisions,
        std::int32_t& out_amph_planned,
        std::int32_t& out_errors);

    /// Selecciona la provincia propia con mayor valor estratégico para defensa.
    std::uint16_t find_key_defense_province(const AIContext& ctx, const ThreatReport& threats) const noexcept;

    /// Gestiona el despliegue, concentración y reubicación de generales según doctrina Supremacy 1914.
    void manage_generals(
        const AIContext& ctx,
        const PersonalityWeights& weights,
        const ThreatReport& threats,
        DecisionEngine& decisions,
        std::int32_t& out_errors);
};

/// IA diplomática: propuestas, respuestas, pactos de no agresión, alianzas, paz y guerra formal.
class DiplomaticAI {
public:
    void execute(
        const AIContext& ctx,
        const PersonalityWeights& weights,
        const EconomicPlan& econ_plan,
        const ThreatReport& threats,
        DecisionEngine& decisions,
        std::int32_t& out_actions);

    /// Solicita derechos de paso (Derecho de Paso) a naciones neutrales que
    /// bloquean la ruta terrestre hacia un frente donde quiero participar
    /// (otra nación de mi coalición/alianza combatiendo, o mi propia guerra).
    /// Si la propuesta es rechazada, la opción de fuerza se evaluará en la
    /// declaración de guerra (bonus de puntuación para el bloqueador).
    void try_right_of_passage(
        const AIContext& ctx,
        const PersonalityWeights& weights,
        const EconomicPlan& econ_plan,
        const ThreatReport& threats,
        DecisionEngine& decisions,
        std::int32_t& out_actions);
};

/// IA de inteligencia y espionaje: reconocimiento, intel económica, contraespionaje y sabotaje.
class IntelligenceAI {
public:
    void execute(
        const AIContext& ctx,
        const PersonalityWeights& weights,
        const EconomicPlan& econ_plan,
        const ThreatReport& threats,
        DecisionEngine& decisions,
        std::int32_t& out_ops);
};

/// Orquestador estratégico de alto nivel por nación.
class StrategicAI {
public:
    void evaluate(
        const AIContext& ctx,
        PersonalitySystem& personality,
        GoalManager& goals,
        ThreatAssessment& threats,
        EconomicAI& econ_ai,
        StrategicPlanner& planner,
        DecisionEngine& decisions);
};

} // namespace engine::ai

#endif // ENGINE_AI_AI_COMPONENTS_HPP
