#ifndef ENGINE_AI_AI_TYPES_HPP
#define ENGINE_AI_AI_TYPES_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "engine/economy/economy_types.hpp"
#include "engine/military/military_types.hpp"
#include "engine/simulation/simulation_event.hpp"
#include "engine/simulation/world_clock.hpp"
#include "engine/world/world_types.hpp"

namespace engine::ai {

/// Identificador único del subsistema de IA, diplomacia e inteligencia en SimulationScheduler.
constexpr std::uint16_t kAISubsystemId = 400U;

/// Tipos de evento discretos del sistema de IA (rango CustomStart + 30..36, sin colisiones).
constexpr simulation::EventType kAITacticalEvalEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 30U);
constexpr simulation::EventType kAIMilitaryEvalEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 31U);
constexpr simulation::EventType kAIEconomicEvalEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 32U);
constexpr simulation::EventType kAIDiplomaticEvalEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 33U);
constexpr simulation::EventType kAIIntelEvalEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 34U);
constexpr simulation::EventType kAIStrategicEvalEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 35U);
constexpr simulation::EventType kAIEspionageCompleteEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 36U);
constexpr simulation::EventType kAIAgentTickEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 37U);
constexpr simulation::EventType kAISabotageTickEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 38U);

constexpr std::size_t kMaxAINations = 64U;
constexpr std::size_t kPersonalityCount = 7U;
constexpr std::size_t kDiplomaticStateCount = 6U;
constexpr std::size_t kGoalTypeCount = 10U;
constexpr std::size_t kDecisionLogCapacity = 24U;
constexpr std::size_t kDiplomaticLogCapacity = 64U;
constexpr std::size_t kDiplomaticLogCapacityV1 = 32U;
constexpr std::size_t kDiplomaticHistoryCapacity = 128U;
constexpr std::size_t kMaxProvinceTermsPerOffer = 12U;
constexpr std::size_t kMaxActiveTreaties = 128U;
constexpr std::size_t kIntelLogCapacity = 24U;
constexpr std::size_t kMaxCampaignsPerNation = 4U;
constexpr std::size_t kMaxDoctrinePrinciples = 64U;
constexpr std::size_t kMaxObservedContacts = 48U;
constexpr std::size_t kMaxObservedConstructions = 32U;
constexpr std::size_t kMaxInterceptedDiplo = 32U;
constexpr std::size_t kMaxMilitaryPrepAlerts = 32U;
constexpr std::size_t kAgentMissionCount = 9U;

// ============================================================================
// Personalidad estratégica
// ============================================================================

enum class PersonalityType : std::uint8_t {
    Expansionist = 0, // Expansionista
    Defensive = 1,    // Defensiva
    Industrial = 2,   // Industrial
    Militarist = 3,   // Militarista
    Diplomatic = 4,   // Diplomática
    Opportunist = 5,  // Oportunista
    Balanced = 6      // Equilibrada
};

inline const char* personality_name_es(PersonalityType p) noexcept {
    switch (p) {
        case PersonalityType::Expansionist: return "Expansionista";
        case PersonalityType::Defensive:    return "Defensiva";
        case PersonalityType::Industrial:   return "Industrial";
        case PersonalityType::Militarist:   return "Militarista";
        case PersonalityType::Diplomatic:   return "Diplomática";
        case PersonalityType::Opportunist:  return "Oportunista";
        case PersonalityType::Balanced:     return "Equilibrada";
        default:                            return "Desconocida";
    }
}

/// Pesos dinámicos (0..200, 100 = neutro) derivados del perfil y su evolución moderada.
struct PersonalityWeights {
    std::int32_t expansion = 100;
    std::int32_t defense = 100;
    std::int32_t economy = 100;
    std::int32_t military = 100;
    std::int32_t diplomacy = 100;
    std::int32_t opportunism = 100;
    std::int32_t espionage = 100;
    std::int32_t risk_tolerance = 100;
};

// ============================================================================
// Diplomacia
// ============================================================================

enum class DiplomaticState : std::uint8_t {
    War = 0,            // Guerra
    Ceasefire = 1,      // Alto el fuego / embargo frío
    Neutral = 2,        // Paz neutral
    NonAggression = 3,  // Pacto de no agresión
    RightOfPassage = 4, // Derecho de paso
    Alliance = 5        // Alianza
};

inline const char* diplomatic_state_es(DiplomaticState st) noexcept {
    switch (st) {
        case DiplomaticState::War:            return "Guerra";
        case DiplomaticState::Ceasefire:      return "Alto el fuego";
        case DiplomaticState::Neutral:        return "Paz neutral";
        case DiplomaticState::NonAggression:  return "No agresión";
        case DiplomaticState::RightOfPassage: return "Derecho de paso";
        case DiplomaticState::Alliance:       return "Alianza";
        default:                              return "Desconocido";
    }
}

enum class DiplomaticProposalKind : std::uint8_t {
    Peace = 0,
    Ceasefire = 1,
    NonAggression = 2,
    RightOfPassage = 3,
    Alliance = 4,
    BilateralOffer = 5,
    CallToArms = 6
};

inline const char* proposal_kind_es(DiplomaticProposalKind k) noexcept {
    switch (k) {
        case DiplomaticProposalKind::Peace:          return "Tratado de paz";
        case DiplomaticProposalKind::Ceasefire:      return "Alto el fuego";
        case DiplomaticProposalKind::NonAggression:  return "Pacto de no agresión";
        case DiplomaticProposalKind::RightOfPassage: return "Derecho de paso";
        case DiplomaticProposalKind::Alliance:       return "Alianza formal";
        case DiplomaticProposalKind::BilateralOffer: return "Acuerdo bilateral";
        case DiplomaticProposalKind::CallToArms:     return "Llamada a las armas";
        default:                                     return "Acuerdo";
    }
}

enum class PoliticalStatus1908 : std::uint8_t {
    Independent = 0,
    Colony = 1,
    Protectorate = 2,
    Occupied = 3,
    AutonomousState = 4,
    TributaryPrincipality = 5,
    GrandDuchy = 6,
    Vassal = 7,
    Empire = 8,
    Monarchy = 9,
    Republic = 10
};

inline const char* political_status_es(PoliticalStatus1908 st) noexcept {
    switch (st) {
        case PoliticalStatus1908::Independent:           return "Independiente";
        case PoliticalStatus1908::Colony:                return "Colonia";
        case PoliticalStatus1908::Protectorate:          return "Protectorado";
        case PoliticalStatus1908::Occupied:              return "Territorio ocupado";
        case PoliticalStatus1908::AutonomousState:       return "Territorio autónomo";
        case PoliticalStatus1908::TributaryPrincipality: return "Vasallo";
        case PoliticalStatus1908::GrandDuchy:            return "Territorio autónomo";
        case PoliticalStatus1908::Vassal:                return "Vasallo";
        case PoliticalStatus1908::Empire:                return "Imperio";
        case PoliticalStatus1908::Monarchy:              return "Monarquía";
        case PoliticalStatus1908::Republic:              return "República";
        default:                                         return "Independiente";
    }
}

struct NationPoliticalMeta {
    PoliticalStatus1908 status = PoliticalStatus1908::Independent;
    std::uint8_t suzerain_nation = world::kNoNation;
    bool restricted_offensive_war = false;
    bool restricted_independent_cession = false;
};

struct DiplomaticRelation {
    DiplomaticState state = DiplomaticState::Neutral;
    std::int32_t opinion = 0;            // -100..100
    std::int32_t trust = 60;             // 0..100
    std::int32_t border_friction = 0;    // 0..100
    std::uint32_t shared_borders = 0;
    std::uint16_t treaties_honored = 0;
    std::uint16_t treaties_broken = 0;
    std::uint16_t wars_fought = 0;
    simulation::WorldTime last_change_time = 0;
    simulation::WorldTime cooldown_until = 0;
    bool last_war_was_surprise = false;
    bool initiated_war = false; // true en matrix_[aggressor][target] mientras dure la guerra actual

    // Cláusulas unilaterales direccionales (en matrix_[a][b]: 'a' concede o impone sobre 'b').
    bool grants_right_of_passage = false;
    bool grants_shared_vision = false;
    bool grants_shared_intel = false;
    bool trade_embargo = false;
    simulation::WorldTime rop_until = 0;     // 0 = indefinido
    simulation::WorldTime vision_until = 0;  // 0 = indefinido
    simulation::WorldTime intel_until = 0;   // 0 = indefinido
    simulation::WorldTime embargo_until = 0; // 0 = indefinido
};

/// Condiciones detalladas de una oferta bilateral o tratado con múltiples cláusulas.
struct TradeOfferTerms {
    // Recursos (incluido Dinero) que 'from_nation' entrega a 'to_nation'.
    std::array<std::int64_t, economy::kResourceCount> give_resources = {};
    // Recursos (incluido Dinero) que 'to_nation' entrega a 'from_nation'.
    std::array<std::int64_t, economy::kResourceCount> receive_resources = {};

    // Provincias cedidas o vendidas por cada parte.
    std::vector<std::uint16_t> give_provinces;
    std::vector<std::uint16_t> receive_provinces;

    // Cambio de estado diplomático bilateral (opcional).
    bool has_state_change = false;
    DiplomaticState new_state = DiplomaticState::Neutral;

    // Cláusulas unilaterales/recíprocas y levantamiento de embargos.
    bool grant_rop_from_to = false;
    bool grant_rop_to_from = false;
    bool grant_vision_from_to = false;
    bool grant_vision_to_from = false;
    bool grant_intel_from_to = false;
    bool grant_intel_to_from = false;
    bool lift_embargo_from_to = false;
    bool lift_embargo_to_from = false;
    bool ban_embargo = false;

    // Duración del tratado/cláusulas en segundos de mundo (0 = indefinido / permanente).
    std::int64_t duration_seconds = 0;

    bool has_any_resource_transfer() const noexcept {
        for (std::size_t i = 0; i < economy::kResourceCount; ++i) {
            if (give_resources[i] > 0 || receive_resources[i] > 0) return true;
        }
        return false;
    }

    bool has_treaty_clauses() const noexcept {
        return has_state_change ||
               grant_rop_from_to || grant_rop_to_from ||
               grant_vision_from_to || grant_vision_to_from ||
               grant_intel_from_to || grant_intel_to_from ||
               ban_embargo;
    }

    bool has_any_condition() const noexcept {
        return has_any_resource_transfer() ||
               !give_provinces.empty() || !receive_provinces.empty() ||
               has_treaty_clauses() ||
               lift_embargo_from_to || lift_embargo_to_from;
    }
};

struct DiplomaticProposal {
    std::uint32_t proposal_id = 0;
    std::uint8_t from_nation = world::kNoNation;
    std::uint8_t to_nation = world::kNoNation;
    DiplomaticProposalKind kind = DiplomaticProposalKind::NonAggression;
    simulation::WorldTime created_time = 0;
    simulation::WorldTime expires_time = 0;
    bool active = false;
    bool has_explicit_terms = false;
    TradeOfferTerms terms = {};
    std::uint8_t call_target_nation = world::kNoNation;
    bool call_is_defensive = true;
    char reason[128] = {};
};

enum class TreatyStatus : std::uint8_t {
    Active = 0,
    Completed = 1,
    Breached = 2
};

inline const char* treaty_status_es(TreatyStatus st) noexcept {
    switch (st) {
        case TreatyStatus::Active:    return "Vigente";
        case TreatyStatus::Completed: return "Cumplido";
        case TreatyStatus::Breached:  return "Incumplido";
        default:                      return "Inactivo";
    }
}

struct ActiveTreaty {
    std::uint32_t treaty_id = 0;
    std::uint32_t source_proposal_id = 0;
    std::uint8_t nation_a = world::kNoNation;
    std::uint8_t nation_b = world::kNoNation;
    bool binds_state = false;
    DiplomaticState bound_state = DiplomaticState::Neutral;
    bool rop_a_to_b = false;
    bool rop_b_to_a = false;
    bool vision_a_to_b = false;
    bool vision_b_to_a = false;
    bool intel_a_to_b = false;
    bool intel_b_to_a = false;
    bool no_embargo = false;
    simulation::WorldTime signed_time = 0;
    simulation::WorldTime expires_time = 0; // 0 = indefinido
    TreatyStatus status = TreatyStatus::Active;
    std::uint8_t breached_by = world::kNoNation;
    char conditions_summary[192] = {};
};

enum class AgreementOutcome : std::uint8_t {
    Accepted = 0,
    Rejected = 1,
    Expired = 2,
    FailedValidation = 3,
    Completed = 4,
    Breached = 5
};

inline const char* agreement_outcome_es(AgreementOutcome o) noexcept {
    switch (o) {
        case AgreementOutcome::Accepted:         return "Aceptado";
        case AgreementOutcome::Rejected:         return "Rechazado";
        case AgreementOutcome::Expired:          return "Expirado";
        case AgreementOutcome::FailedValidation: return "Inválido";
        case AgreementOutcome::Completed:        return "Cumplido";
        case AgreementOutcome::Breached:         return "Roto";
        default:                                 return "Resuelto";
    }
}

struct AgreementHistoryRecord {
    std::uint32_t agreement_id = 0;
    std::uint32_t proposal_id = 0;
    std::uint8_t from_nation = world::kNoNation;
    std::uint8_t to_nation = world::kNoNation;
    DiplomaticProposalKind kind = DiplomaticProposalKind::NonAggression;
    AgreementOutcome outcome = AgreementOutcome::Accepted;
    std::uint8_t actor_responsible = world::kNoNation;
    simulation::WorldTime created_time = 0;
    simulation::WorldTime resolved_time = 0;
    simulation::WorldTime expires_time = 0;
    char from_gives[192] = {};
    char to_gives[192] = {};
    char note[144] = {};
};

struct DiplomaticEventRecord {
    simulation::WorldTime world_time = 0;
    std::uint8_t nation_a = world::kNoNation;
    std::uint8_t nation_b = world::kNoNation;
    DiplomaticState new_state = DiplomaticState::Neutral;
    bool is_betrayal = false;
    char summary[144] = {};
};

// ============================================================================
// Inteligencia, espionaje y niebla de guerra
// ============================================================================

enum class KnowledgeLevel : std::uint8_t {
    Unknown = 0,   // Desconocido
    Estimated = 1, // Estimado
    Observed = 2,  // Observado
    Exact = 3      // Exacto
};

inline const char* knowledge_level_es(KnowledgeLevel lvl) noexcept {
    switch (lvl) {
        case KnowledgeLevel::Unknown:   return "Desconocido";
        case KnowledgeLevel::Estimated: return "Estimado";
        case KnowledgeLevel::Observed:  return "Observado";
        case KnowledgeLevel::Exact:     return "Exacto";
        default:                        return "Desconocido";
    }
}

enum class EspionageOpType : std::uint8_t {
    MilitaryRecon = 0, // Reconocimiento militar
    EconomicIntel = 1, // Inteligencia económica
    CounterIntel = 2,  // Contraespionaje
    Sabotage = 3       // Sabotaje económico
};

inline const char* espionage_op_es(EspionageOpType t) noexcept {
    switch (t) {
        case EspionageOpType::MilitaryRecon: return "Reconocimiento militar";
        case EspionageOpType::EconomicIntel: return "Inteligencia económica";
        case EspionageOpType::CounterIntel:  return "Contraespionaje";
        case EspionageOpType::Sabotage:      return "Sabotaje";
        default:                             return "Operación";
    }
}

struct EspionageOpConfig {
    std::int64_t money_cost = 60;
    std::int64_t duration_seconds = simulation::kSecondsPerDay;
    std::int32_t base_success_pct = 65;
    std::int32_t base_detection_pct = 25;
};

struct ActiveEspionageOp {
    std::uint32_t op_id = 0;
    std::uint8_t actor_nation = world::kNoNation;
    std::uint8_t target_nation = world::kNoNation;
    std::uint16_t target_province = world::kNoProvince;
    EspionageOpType type = EspionageOpType::MilitaryRecon;
    simulation::WorldTime start_time = 0;
    simulation::WorldTime completion_time = 0;
    simulation::EventId event_id = simulation::kInvalidEventId;
    bool active = false;
};

struct ProvinceIntel {
    std::uint16_t province_id = world::kNoProvince;
    std::uint8_t observed_owner = world::kNoNation;
    KnowledgeLevel level = KnowledgeLevel::Unknown;
    std::int32_t estimated_strength = 0;
    std::int32_t estimated_units = 0;
    std::int32_t confidence_pct = 0; // 0..100
    simulation::WorldTime last_updated = 0;
};

struct ForeignNationIntel {
    std::uint8_t nation_id = world::kNoNation;
    KnowledgeLevel level = KnowledgeLevel::Unknown;
    std::int32_t estimated_total_strength = 0;
    std::int32_t estimated_army_count = 0;
    std::int32_t estimated_naval_count = 0;
    std::int32_t estimated_economy_health = 0; // -100..100
    std::int64_t estimated_money = 0;
    std::int64_t estimated_food = 0;
    std::int32_t war_prep_score = 0;           // 0..100
    std::int32_t confidence_pct = 0;           // 0..100
    std::int32_t counter_intel_level = 0;      // 0..100 (solo propio)
    simulation::WorldTime last_updated = 0;
};

struct ObservedArmyContact {
    std::uint32_t army_id_hint = 0;
    std::uint8_t owner_nation = world::kNoNation;
    std::uint16_t province_id = world::kNoProvince;
    military::UnitDomain domain = military::UnitDomain::Land;
    std::int32_t estimated_strength = 0;
    std::int32_t estimated_units = 0;
    std::int32_t confidence_pct = 0;
    simulation::WorldTime last_seen_time = 0;
    bool moving_toward_us = false;
};

struct IntelEventRecord {
    simulation::WorldTime world_time = 0;
    std::uint8_t actor_nation = world::kNoNation;
    std::uint8_t target_nation = world::kNoNation;
    EspionageOpType op_type = EspionageOpType::MilitaryRecon;
    bool succeeded = false;
    bool detected = false;
    char summary[144] = {};
};

// ============================================================================
// Red persistente de agentes de espionaje (Prompt 16)
// ============================================================================

enum class AgentTargetKind : std::uint8_t {
    Province = 0,       // Provincia regular
    Capital = 1,        // Capital nacional (requerida/óptima para intercepción y robo estratégico)
    StrategicTarget = 2 // Objetivo estratégico (fábrica, puerto, aeródromo, fortaleza o nudo ferroviario)
};

inline const char* agent_target_kind_es(AgentTargetKind k) noexcept {
    switch (k) {
        case AgentTargetKind::Province:        return "Provincia";
        case AgentTargetKind::Capital:         return "Capital";
        case AgentTargetKind::StrategicTarget: return "Objetivo estratégico";
        default:                               return "Provincia";
    }
}

enum class AgentMissionType : std::uint8_t {
    ContinuousRecon = 0,      // Reconocimiento continuo
    EconomicIntel = 1,        // Inteligencia económica
    CounterEspionage = 2,     // Contraespionaje local/nacional
    EconomicSabotage = 3,     // Sabotaje económico persistente
    MilitarySabotage = 4,     // Sabotaje militar persistente
    ConstructionWatch = 5,    // Seguimiento de construcciones
    DiplomaticIntercept = 6,  // Intercepción de comunicaciones diplomáticas
    MilitaryMovementWatch = 7,// Detección de movimientos y preparativos militares
    StrategicIntelTheft = 8   // Robo de información estratégica con riesgo
};

inline const char* agent_mission_es(AgentMissionType m) noexcept {
    switch (m) {
        case AgentMissionType::ContinuousRecon:       return "Reconocimiento continuo";
        case AgentMissionType::EconomicIntel:         return "Inteligencia económica";
        case AgentMissionType::CounterEspionage:      return "Contraespionaje";
        case AgentMissionType::EconomicSabotage:      return "Sabotaje económico";
        case AgentMissionType::MilitarySabotage:      return "Sabotaje militar";
        case AgentMissionType::ConstructionWatch:     return "Seguimiento de obras";
        case AgentMissionType::DiplomaticIntercept:   return "Intercepción diplomática";
        case AgentMissionType::MilitaryMovementWatch: return "Vigilancia militar";
        case AgentMissionType::StrategicIntelTheft:   return "Robo estratégico";
        default:                                      return "Misión";
    }
}

enum class AgentState : std::uint8_t {
    Withdrawn = 0,   // Retirado en reserva
    Deploying = 1,   // Desplegándose hacia objetivo
    Active = 2,      // Operando en zona asignada
    Reassigning = 3, // Trasladándose a nuevo objetivo
    Captured = 4,    // Capturado por contraespionaje rival
    Recovering = 5   // En recuperación / extracción tras captura o crisis
};

inline const char* agent_state_es(AgentState s) noexcept {
    switch (s) {
        case AgentState::Withdrawn:   return "Retirado";
        case AgentState::Deploying:   return "Desplegándose";
        case AgentState::Active:      return "Activo";
        case AgentState::Reassigning: return "En traslado";
        case AgentState::Captured:    return "Capturado";
        case AgentState::Recovering:  return "En recuperación";
        default:                      return "Desconocido";
    }
}

struct AgentMissionConfig {
    std::int64_t daily_upkeep_money = 12;
    std::int64_t operation_seconds = simulation::kSecondsPerDay;
    std::int32_t base_efficiency_pct = 65;
    std::int32_t base_detection_risk_pct = 20;
    std::int32_t base_capture_chance_pct = 25;
};

struct SpyAgent {
    std::uint32_t agent_id = 0;
    std::uint8_t owner_nation = world::kNoNation;
    std::uint8_t target_nation = world::kNoNation;
    std::uint16_t target_province = world::kNoProvince;
    AgentTargetKind target_kind = AgentTargetKind::Province;
    AgentMissionType mission = AgentMissionType::ContinuousRecon;
    AgentState state = AgentState::Withdrawn;

    std::int64_t daily_upkeep_money = 12;
    std::int32_t efficiency_pct = 65;          // 10..100
    std::int32_t detection_risk_pct = 20;      // 2..95
    std::int32_t capture_chance_pct = 25;      // 5..95 al ser detectado
    std::int64_t operation_duration_seconds = simulation::kSecondsPerDay;

    simulation::WorldTime assigned_time = 0;
    simulation::WorldTime next_tick_time = 0;
    simulation::WorldTime recovery_until = 0;
    simulation::EventId active_event_id = simulation::kInvalidEventId;
    std::int64_t event_token = 0;

    std::uint32_t cycles_completed = 0;
    std::uint32_t successful_actions = 0;
    std::uint32_t times_detected = 0;
    char codename[32] = {};
    char last_report[128] = {};
};

struct ActiveSabotageEffect {
    std::uint32_t sabotage_id = 0;
    std::uint8_t actor_nation = world::kNoNation;
    std::uint8_t target_nation = world::kNoNation;
    std::uint16_t province_id = world::kNoProvince;
    bool is_military = false; // false = económico, true = militar
    std::int32_t production_penalty_pct = 0; // Reducción limitada aplicada mientras persiste
    std::int32_t morale_penalty = 0;         // Reducción moderada de moral aplicada
    std::int32_t recruit_delay_pct = 0;      // Desorganización militar en la provincia
    simulation::WorldTime applied_time = 0;
    simulation::WorldTime expires_time = 0;
    bool building_damaged = false;
    char summary[112] = {};
};

struct ObservedConstructionReport {
    std::uint16_t province_id = world::kNoProvince;
    std::uint8_t owner_nation = world::kNoNation;
    std::int32_t active_building_type = -1; // -1 si no hay obra activa
    std::int32_t target_level = 0;
    std::int32_t progress_pct = 0;
    std::int32_t queue_count = 0;
    std::int32_t confidence_pct = 0;
    simulation::WorldTime observed_time = 0;
};

struct InterceptedDiplomaticReport {
    std::uint32_t intercept_id = 0;
    std::uint8_t observed_nation_a = world::kNoNation;
    std::uint8_t observed_nation_b = world::kNoNation;
    DiplomaticState observed_state = DiplomaticState::Neutral;
    bool has_pending_or_active_treaty = false;
    bool is_hostile_prep = false;
    std::int32_t confidence_pct = 0;
    simulation::WorldTime intercepted_time = 0;
    char summary[128] = {};
};

struct MilitaryPrepAlert {
    std::uint32_t army_id_hint = 0;
    std::uint8_t owner_nation = world::kNoNation;
    std::uint16_t origin_province = world::kNoProvince;
    std::uint16_t destination_province = world::kNoProvince;
    military::UnitDomain domain = military::UnitDomain::Land;
    std::int32_t estimated_strength = 0;
    bool is_offensive_posture = false;
    bool is_amphibious_prep = false;
    std::int32_t confidence_pct = 0;
    simulation::WorldTime detected_time = 0;
};

// ============================================================================
// Biblioteca de doctrina estratégica
// ============================================================================

enum class DoctrineCategory : std::uint8_t {
    Economy = 0,     // Economía de guerra
    Defense = 1,     // Defensa
    Offense = 2,     // Ofensiva
    Diplomacy = 3,   // Diplomacia
    Logistics = 4,   // Logística
    Naval = 5,       // Guerra naval y anfibia
    Intelligence = 6 // Inteligencia y contrainteligencia
};

inline const char* doctrine_category_es(DoctrineCategory c) noexcept {
    switch (c) {
        case DoctrineCategory::Economy:      return "Economía";
        case DoctrineCategory::Defense:      return "Defensa";
        case DoctrineCategory::Offense:      return "Ofensiva";
        case DoctrineCategory::Diplomacy:    return "Diplomacia";
        case DoctrineCategory::Logistics:    return "Logística";
        case DoctrineCategory::Naval:        return "Naval/Anfibia";
        case DoctrineCategory::Intelligence: return "Inteligencia";
        default:                             return "General";
    }
}

struct DoctrineEntry {
    std::uint16_t id = 0;
    DoctrineCategory category = DoctrineCategory::Defense;
    std::string name;
    std::string description;
    std::string source;
    std::string author_or_institution;
    std::string publication_date;
    std::string context;
    std::string preconditions;
    std::string expected_benefits;
    std::string risks;
    std::string limitations;
    std::string examples;
    std::int32_t priority = 50;           // 1..100
    std::int32_t confidence_pct = 80;     // 0..100
    /// Efecto orientativo de puntuación cuando se cumple el contexto (-40..+40).
    std::int32_t score_modifier = 0;
    /// Código corto de condición evaluable por DoctrineManager.
    std::string rule_key;
};

/// Contexto compacto consultado por DoctrineManager antes de aplicar un principio.
struct DoctrineEvalContext {
    bool economic_crisis = false;
    bool food_shortage = false;
    bool energy_shortage = false;
    bool at_war = false;
    bool multi_front = false;
    bool has_reserves = true;
    bool has_superiority = false;
    bool outnumbered = false;
    bool capital_threatened = false;
    bool amphibious_ready = false;
    bool target_has_escort_threat = false;
    bool low_popularity = false;
    bool oversized_stack = false;
    bool surprise_attack = false;
    bool flanking_exposed = false;
};

// ============================================================================
// Objetivos, decisiones, amenazas y campañas
// ============================================================================

enum class GoalType : std::uint8_t {
    AvoidEconomicCrisis = 0,
    SecureScarceResource = 1,
    DefendStrategicProvince = 2,
    ReinforceVulnerableBorder = 3,
    ConquerImportantRegion = 4,
    EliminateMilitaryThreat = 5,
    SeekAlly = 6,
    AvoidTwoFrontWar = 7,
    PrepareNavalInvasion = 8,
    RecoverFromDefeat = 9
};

inline const char* goal_type_es(GoalType g) noexcept {
    switch (g) {
        case GoalType::AvoidEconomicCrisis:       return "Evitar crisis económica";
        case GoalType::SecureScarceResource:      return "Asegurar recurso escaso";
        case GoalType::DefendStrategicProvince:   return "Defender provincia estratégica";
        case GoalType::ReinforceVulnerableBorder: return "Reforzar frontera vulnerable";
        case GoalType::ConquerImportantRegion:    return "Conquistar región clave";
        case GoalType::EliminateMilitaryThreat:   return "Eliminar amenaza militar";
        case GoalType::SeekAlly:                  return "Conseguir aliado";
        case GoalType::AvoidTwoFrontWar:          return "Evitar guerra en dos frentes";
        case GoalType::PrepareNavalInvasion:      return "Preparar invasión naval";
        case GoalType::RecoverFromDefeat:         return "Recuperarse tras derrota";
        default:                                  return "Objetivo general";
    }
}

enum class GoalStatus : std::uint8_t {
    Active = 0,
    Completed = 1,
    Abandoned = 2
};

struct StrategicGoal {
    std::uint32_t goal_id = 0;
    GoalType type = GoalType::DefendStrategicProvince;
    GoalStatus status = GoalStatus::Active;
    std::int32_t priority_score = 0;
    std::uint8_t target_nation = world::kNoNation;
    std::uint16_t target_province = world::kNoProvince;
    economy::ResourceId target_resource = economy::ResourceId::Food;
    simulation::WorldTime created_time = 0;
    simulation::WorldTime last_eval_time = 0;
    char reason[128] = {};
};

enum class CampaignKind : std::uint8_t {
    BorderDefense = 0,
    ProvinceOffensive = 1,
    IndustrialDefense = 2,
    FlankEnvelope = 3,
    ForceConcentration = 4,
    ReserveGuard = 5,
    AmphibiousInvasion = 6
};

inline const char* campaign_kind_es(CampaignKind k) noexcept {
    switch (k) {
        case CampaignKind::BorderDefense:      return "Defensa fronteriza";
        case CampaignKind::ProvinceOffensive:  return "Ofensiva provincial";
        case CampaignKind::IndustrialDefense:  return "Defensa industrial";
        case CampaignKind::FlankEnvelope:      return "Rodeo de flanco";
        case CampaignKind::ForceConcentration: return "Concentración de fuerzas";
        case CampaignKind::ReserveGuard:       return "Reserva estratégica";
        case CampaignKind::AmphibiousInvasion: return "Invasión anfibia";
        default:                               return "Operación";
    }
}

enum class CampaignStatus : std::uint8_t {
    Planning = 0,
    Gathering = 1,
    Executing = 2,
    Completed = 3,
    Cancelled = 4
};

inline const char* campaign_status_es(CampaignStatus s) noexcept {
    switch (s) {
        case CampaignStatus::Planning:  return "Planificando";
        case CampaignStatus::Gathering: return "Reuniendo fuerzas";
        case CampaignStatus::Executing: return "En ejecución";
        case CampaignStatus::Completed: return "Completada";
        case CampaignStatus::Cancelled: return "Cancelada";
        default:                        return "Inactiva";
    }
}

struct Campaign {
    std::uint32_t campaign_id = 0;
    CampaignKind kind = CampaignKind::BorderDefense;
    CampaignStatus status = CampaignStatus::Planning;
    std::uint8_t target_nation = world::kNoNation;
    std::uint16_t target_province = world::kNoProvince;
    std::uint16_t staging_province = world::kNoProvince;
    std::vector<std::uint32_t> assigned_armies;
    std::uint32_t transport_fleet_id = military::kInvalidMilitaryId;
    std::int32_t required_strength = 0;
    std::int32_t available_strength = 0;
    std::int32_t reserve_strength = 0;
    std::int32_t estimated_risk_pct = 0; // 0..100
    std::int32_t logistics_cost_est = 0;
    bool is_amphibious = false;
    bool embarked = false;
    std::vector<std::uint16_t> approach_route;
    std::vector<std::uint32_t> naval_route;
    simulation::WorldTime started_time = 0;
    simulation::WorldTime last_update_time = 0;
    char start_condition[96] = {};
    char cancel_condition[96] = {};
    char risk_summary[96] = {};
};

struct BorderThreat {
    std::uint16_t own_province = world::kNoProvince;
    std::uint16_t enemy_province = world::kNoProvince;
    std::uint8_t enemy_nation = world::kNoNation;
    std::int32_t known_enemy_strength = 0;
    std::int32_t own_garrison_strength = 0;
    std::int32_t threat_score = 0; // 0..100
    bool is_coastal = false;
    bool is_capital_adjacent = false;
    bool enemy_observed = false;
};

struct ThreatReport {
    std::int32_t total_threat_score = 0;
    std::int32_t active_war_fronts = 0;
    std::int32_t known_enemy_total_strength = 0;
    std::int32_t own_total_strength = 0;
    std::int32_t power_ratio_pct = 100; // propio / enemigo * 100
    bool two_front_risk = false;
    bool capital_in_danger = false;
    bool coastal_landing_threat = false;
    std::uint8_t primary_rival = world::kNoNation;
    std::uint16_t most_threatened_province = world::kNoProvince;
    std::vector<BorderThreat> borders;
};

struct DecisionOption {
    std::string label;
    std::string domain; // "Estrategia", "Economía", "Militar", "Diplomacia", "Inteligencia", "Anfibio"
    std::int32_t base_score = 0;
    std::int32_t economic_score = 0;
    std::int32_t risk_penalty = 0;
    std::int32_t personality_mod = 0;
    std::int32_t doctrine_mod = 0;
    std::int32_t total_score = 0;
    std::string doctrine_used;
    std::string reason_es;
};

enum class FiscalState : std::uint8_t {
    Healthy = 0,    // Reservas holgadas y balance sostenible
    Caution = 1,    // Previsión 7d/30d muestra deterioro o reservas bajas
    Austerity = 2,  // Déficit activo o mantenimiento excesivo: frena gasto y ajusta sliders
    Crisis = 3,     // Riesgo agudo de insolvencia o escasez: cancela obras/recluta y apaga edificios
    Insolvent = 4,  // Caja agotada en déficit: medidas máximas de recuperación sin trampas
    Recovering = 5  // Volviendo a balance positivo desde austeridad/crisis
};

inline const char* fiscal_state_es(FiscalState s) noexcept {
    switch (s) {
        case FiscalState::Healthy:    return "Solvencia";
        case FiscalState::Caution:    return "Precaución";
        case FiscalState::Austerity:  return "Austeridad";
        case FiscalState::Crisis:     return "Crisis fiscal";
        case FiscalState::Insolvent:  return "Insolvencia";
        case FiscalState::Recovering: return "En recuperación";
        default:                      return "Evaluando";
    }
}

enum class ResourcePriority : std::uint8_t {
    Critical = 0,
    High = 1,
    Normal = 2,
    Surplus = 3
};

inline const char* resource_priority_es(ResourcePriority p) noexcept {
    switch (p) {
        case ResourcePriority::Critical: return "CRÍTICO";
        case ResourcePriority::High:     return "ALTO";
        case ResourcePriority::Normal:   return "NORMAL";
        case ResourcePriority::Surplus:  return "EXCEDENTE";
        default:                         return "NORMAL";
    }
}

/// Estado persistente de histéresis para evitar oscilación en sliders y FSM fiscal.
struct SliderHysteresisState {
    FiscalState last_fiscal_state = FiscalState::Healthy;
    simulation::WorldTime last_food_adjust_time = -1000000000LL;
    simulation::WorldTime last_energy_adjust_time = -1000000000LL;
    simulation::WorldTime last_tax_adjust_time = -1000000000LL;
    simulation::WorldTime last_ration_adjust_time = -1000000000LL;
    simulation::WorldTime last_disband_time = -1000000000LL;
    simulation::WorldTime last_ic_adjust_time = -1000000000LL;
    simulation::WorldTime last_trade_review_time = -1000000000LL;
    std::int32_t fiscal_state_streak = 0;
    std::int32_t consecutive_negative_evals = 0;
    std::int32_t consecutive_positive_evals = 0;
};

struct AIDecisionRecord {
    simulation::WorldTime world_time = 0;
    std::uint8_t nation_id = world::kNoNation;
    std::int32_t winning_score = 0;
    std::int32_t alternatives_evaluated = 0;
    char category[24] = {};
    char doctrine_ref[48] = {};
    char action_summary[160] = {};
    char error_note[96] = {};
    // Campos de transparencia ampliados (Prompt 20 §11)
    char detected[128] = {};
    char objective[96] = {};
    char rejected_reason[128] = {};
};

struct EconomicPlan {
    bool in_crisis = false;
    bool deficit_food = false;
    bool deficit_money = false;
    bool deficit_iron = false;
    bool deficit_oil = false;
    bool deficit_coal = false;
    bool deficit_wood = false;
    bool deficit_gas = false;
    bool allow_recruitment = true;
    std::int32_t reserve_ratio_pct = 100;
    std::int32_t upkeep_to_income_pct = 0;
    economy::ResourceId scarce_resource = economy::ResourceId::Food;
    std::uint16_t key_economic_province = world::kNoProvince;
    char summary[128] = {};

    // Previsión 7 y 30 días, estado fiscal y diagnóstico de causa raíz (Prompt 20 §2–§3)
    FiscalState fiscal_state = FiscalState::Healthy;
    std::int64_t daily_balance = 0;
    std::int64_t forecast_7d_money = 0;
    std::int64_t forecast_30d_money = 0;
    std::int64_t forecast_7d_food = 0;
    std::int64_t forecast_30d_food = 0;
    std::int32_t days_until_money_depletion = -1;
    std::int32_t days_until_food_depletion = -1;
    std::int32_t min_days_until_any_depletion = -1;
    std::array<std::int64_t, economy::kResourceCount> forecast_7d_stock = {};
    std::array<std::int64_t, economy::kResourceCount> forecast_30d_stock = {};
    std::array<std::int32_t, economy::kResourceCount> days_until_depletion = {};
    std::array<ResourcePriority, economy::kResourceCount> resource_priority = {};
    std::int32_t building_upkeep_to_income_pct = 0;
    std::int32_t total_expense_to_income_pct = 0;
    std::int32_t pending_recruitment_count = 0;
    std::int32_t corruption_pct = 0;
    std::int32_t morale_avg_pct = 100;

    // Causas raíz diferenciadas del déficit monetario
    bool cause_initial_low_cash = false;
    bool cause_low_income = false;
    bool cause_excess_mil_upkeep = false;
    bool cause_excess_bld_upkeep = false;
    bool cause_pending_recruitment = false;
    bool cause_occupation_drag = false;
    bool cause_resource_shortage_drag = false;
    bool cause_overexpansion_corruption = false;
};

// ============================================================================
// Evaluación y configuración global de IA
// ============================================================================

struct NationEvaluation {
    std::uint8_t nation_id = world::kNoNation;
    bool alive = false;
    std::int32_t province_count = 0;
    std::int32_t total_units = 0;
    std::int32_t total_strength = 0;
    std::int64_t money_stock = 0;
    std::int64_t food_stock = 0;
    std::int64_t econ_balance = 0;
    std::int32_t shortage_cycles = 0;
    std::int32_t decisions_made = 0;
    std::int32_t units_recruited = 0;
    std::int32_t campaigns_launched = 0;
    std::int32_t campaigns_cancelled = 0;
    std::int32_t diplomatic_actions = 0;
    std::int32_t espionage_ops_run = 0;
    std::int32_t retreats_ordered = 0;
    std::int32_t planning_errors = 0;
    std::int32_t territories_gained = 0;
    std::int32_t territories_lost = 0;
    std::int32_t global_popularity = 60;
    std::int32_t composite_score = 0;
    // Métricas autónomas ampliadas (Prompt 20 §10–§12)
    FiscalState fiscal_state = FiscalState::Healthy;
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
};

struct AIConfig {
    // Intervalos escalonados (en segundos de mundo) alineados al ritmo canónico de Supremacy 1914.
    std::int64_t tactical_interval_seconds = simulation::kSecondsPerHour;
    std::int64_t military_interval_seconds = 4 * simulation::kSecondsPerHour;
    std::int64_t economic_interval_seconds = simulation::kSecondsPerDay;
    std::int64_t diplomatic_interval_seconds = 6 * simulation::kSecondsPerHour;
    std::int64_t intel_interval_seconds = simulation::kSecondsPerDay;
    std::int64_t strategic_interval_seconds = simulation::kSecondsPerDay;

    // Presupuesto configurable por nación y ciclo.
    std::int32_t max_orders_per_military_eval = 10;
    std::int32_t max_recruits_per_econ_eval = 2;
    std::int32_t max_build_actions_per_eval = 2;
    std::int32_t max_market_actions_per_eval = 2;
    std::int32_t max_disbands_per_eval = 1;
    std::int32_t max_diplomatic_actions_per_eval = 4;
    std::int32_t max_espionage_ops_active_per_nation = 2;

    // Umbrales económicos de sostenibilidad e histéresis
    std::int64_t min_food_reserve = 120;
    std::int64_t min_money_reserve = 150;
    std::int32_t max_upkeep_to_income_pct = 75;
    std::int64_t slider_cooldown_seconds = 2 * simulation::kSecondsPerDay;
    std::int32_t disband_deficit_streak_threshold = 4;
    bool allow_ai_building_management = true;
    bool allow_ai_market_trading = true;
    bool allow_ai_disband_surplus = true;

    // Umbrales militares y diplomáticos
    std::int32_t offensive_power_ratio_pct = 115; // > 1.15x ventaja local estimada
    std::int32_t retreat_power_ratio_pct = 55;    // < 0.55x desventaja
    std::int32_t optimal_stack_target = 22;       // Regla 20/50
    std::int32_t stack_split_threshold = 34;
    std::int64_t diplomacy_cooldown_seconds = simulation::kSecondsPerDay;
    std::int32_t war_min_readiness_pct = 105;

    // Configuración de espionaje clásico (compatibilidad)
    // Costes/tiempos de espionaje reducidos al 50% para eliminar la fricción de tipo pay2win.
    std::array<EspionageOpConfig, 4> espionage = {{
        {23,  6 * simulation::kSecondsPerHour, 72, 20}, // Reconocimiento militar
        {28,  9 * simulation::kSecondsPerHour, 65, 25}, // Inteligencia económica
        {20, 12 * simulation::kSecondsPerHour, 80, 10}, // Contraespionaje
        {48, 12 * simulation::kSecondsPerHour, 45, 42}  // Sabotaje
    }};

    // Configuración de red persistente de agentes (costes money/recursos y tiempos al 50%)
    std::int32_t max_agents_per_nation = 6;
    std::int64_t agent_recruit_cost_money = 38;
    std::int64_t agent_recovery_cost_money = 45;
    std::int64_t agent_recovery_seconds = simulation::kSecondsPerDay;
    std::int64_t agent_transfer_seconds = 6 * simulation::kSecondsPerHour;
    std::int64_t sabotage_duration_seconds = 2 * simulation::kSecondsPerDay;
    std::array<AgentMissionConfig, kAgentMissionCount> agent_missions = {{
        { 5,  6 * simulation::kSecondsPerHour, 76, 14, 18}, // ContinuousRecon
        { 6,  9 * simulation::kSecondsPerHour, 70, 18, 22}, // EconomicIntel
        { 5, 12 * simulation::kSecondsPerHour, 82,  4,  8}, // CounterEspionage
        { 9, 12 * simulation::kSecondsPerHour, 55, 36, 36}, // EconomicSabotage
        {10, 12 * simulation::kSecondsPerHour, 52, 40, 40}, // MilitarySabotage
        { 6,  8 * simulation::kSecondsPerHour, 72, 16, 20}, // ConstructionWatch
        { 8, 12 * simulation::kSecondsPerHour, 58, 30, 32}, // DiplomaticIntercept
        { 7,  6 * simulation::kSecondsPerHour, 74, 18, 22}, // MilitaryMovementWatch
        {12, 18 * simulation::kSecondsPerHour, 46, 48, 45}  // StrategicIntelTheft
    }};

    bool enable_personality_drift = true;
    bool respect_fog_of_war = true;
    bool enforce_diplomacy_in_military = true;
};

struct AIDiagnostics {
    std::uint64_t eval_ticks_total = 0;
    std::uint64_t decisions_recorded = 0;
    std::uint64_t campaigns_created = 0;
    std::uint64_t campaigns_cancelled = 0;
    std::uint64_t diplomatic_events = 0;
    std::uint64_t espionage_ops_launched = 0;
    std::uint64_t espionage_ops_succeeded = 0;
    std::uint64_t espionage_ops_detected = 0;
    std::uint64_t agents_recruited = 0;
    std::uint64_t agents_captured = 0;
    std::uint64_t agents_recovered = 0;
    std::uint64_t sabotages_applied = 0;
    std::uint64_t diplo_intercepts = 0;
    std::uint64_t strategic_thefts = 0;
    std::uint64_t amphibious_ops_planned = 0;
    std::uint64_t buildings_built = 0;
    std::uint64_t buildings_upgraded = 0;
    std::uint64_t buildings_disabled = 0;
    std::uint64_t buildings_reactivated = 0;
    std::uint64_t buildings_repaired = 0;
    std::uint64_t constructions_cancelled = 0;
    std::uint64_t recruits_cancelled = 0;
    std::uint64_t units_disbanded = 0;
    std::uint64_t market_sales = 0;
    std::uint64_t market_purchases = 0;
    std::uint64_t slider_adjustments = 0;
    std::uint64_t fiscal_recoveries = 0;
    std::uint64_t trade_offers_sent = 0;
    std::uint64_t posture_changes = 0;     // Telemetría: cambios de postura de combate de la IA
    std::uint64_t attack_moves_ordered = 0; // Telemetría: órdenes de attack-move de la IA
    std::uint64_t last_eval_us = 0;
    std::uint64_t ai_checksum = 0;
};

} // namespace engine::ai

#endif // ENGINE_AI_AI_TYPES_HPP
