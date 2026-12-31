#ifndef ENGINE_VICTORY_VICTORY_TYPES_HPP
#define ENGINE_VICTORY_VICTORY_TYPES_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "engine/simulation/simulation_event.hpp"
#include "engine/simulation/world_clock.hpp"
#include "engine/world/world_types.hpp"

namespace engine::victory {

/// Identificador único del subsistema de Coaliciones y Condiciones de Victoria.
constexpr std::uint16_t kVictorySubsystemId = 700U;

/// Eventos discretos propios (CustomStart + 60..61, sin colisión con otros subsistemas).
constexpr simulation::EventType kVictoryScoreTickEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 60U);
constexpr simulation::EventType kCoalitionSyncEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 61U);

constexpr std::size_t kMaxVictoryNations = 32U;
constexpr std::size_t kMaxCoalitionMembersLimit = 12U;
constexpr std::size_t kMaxCampaignHistoryRecords = 32U;

/// Desglose transparente del Índice de Poder Nacional basado en múltiples pilares reales.
struct PowerIndexBreakdown {
    std::int32_t territory_score = 0;   // Provincias controladas, núcleos y capital
    std::int32_t morale_score = 0;      // Moral provincial media
    std::int32_t building_score = 0;    // Nivel operativo de fábricas, puertos, vías, fortalezas, aeródromos
    std::int32_t economy_score = 0;     // Balance neto, producción y solvencia sin escasez crónica
    std::int32_t military_score = 0;    // Fuerza combinada de tierra, mar y aire + veteranía
    std::int32_t stability_score = 0;   // Popularidad diplomática, tratados honrados, baja agitación/revueltas
    std::int32_t diplomatic_score = 0;  // Estatus soberano, alianzas, vasallos/dependientes leales
    std::int32_t total_power_index = 0; // Suma equilibrada
};

/// Estado estratégico y progreso hacia victoria de una nación.
struct NationVictoryState {
    std::uint8_t nation_id = world::kNoNation;
    bool alive = true;
    std::int32_t province_count = 0;
    std::int32_t peak_provinces = 0;
    std::int32_t territory_share_pct = 0; // 0..100
    std::uint32_t coalition_id = 0;       // 0 = sin coalición

    PowerIndexBreakdown power = {};
    std::int32_t peak_power_index = 0;
    std::int32_t victory_points = 0;
    std::int32_t last_vp_gain = 0;
    std::int32_t current_rank = 0;
    std::int32_t previous_rank = 0;
    std::int32_t rank_delta = 0;          // + = subió posiciones
    std::int32_t consecutive_qualified_cycles = 0; // Evita victorias instantáneas por pico de 1 ciclo
};

enum class CoalitionStatus : std::uint8_t {
    Active = 0,
    Dissolved = 1
};

inline const char* coalition_status_es(CoalitionStatus st) noexcept {
    switch (st) {
        case CoalitionStatus::Active:    return "Activa";
        case CoalitionStatus::Dissolved: return "Disuelta";
        default:                         return "Inactiva";
    }
}

/// Coalición formal entre naciones con coordinación estratégica y objetivo de victoria conjunta.
struct Coalition {
    std::uint32_t coalition_id = 0;
    std::uint8_t leader_nation = world::kNoNation;
    CoalitionStatus status = CoalitionStatus::Active;
    std::vector<std::uint8_t> members;

    std::uint8_t coordinated_target_nation = world::kNoNation;
    std::uint16_t coordinated_target_province = world::kNoProvince;
    bool mutual_defense_pledged = true;
    bool share_intel_pledged = true;

    simulation::WorldTime formed_time = 0;
    simulation::WorldTime dissolved_time = 0;
    std::int32_t combined_power_index = 0;
    std::int32_t combined_victory_points = 0;
    std::int32_t combined_territory_pct = 0;

    char name[48] = {};
    char dissolve_reason[96] = {};
};

/// Invitación pendiente a una coalición (ninguna nación se incorpora sin aceptación explícita).
struct CoalitionInvitation {
    std::uint32_t invitation_id = 0;
    std::uint32_t coalition_id = 0;
    std::uint8_t inviter_nation = world::kNoNation;
    std::uint8_t invitee_nation = world::kNoNation;
    simulation::WorldTime created_time = 0;
    simulation::WorldTime expires_time = 0;
    bool active = false;
};

struct NationRankingEntry {
    std::int32_t rank = 0;
    std::uint8_t nation_id = world::kNoNation;
    std::uint32_t coalition_id = 0;
    std::int32_t power_index = 0;
    std::int32_t victory_points = 0;
    std::int32_t province_count = 0;
    std::int32_t territory_share_pct = 0;
    std::int32_t rank_delta = 0;
    PowerIndexBreakdown breakdown = {};
};

struct CoalitionRankingEntry {
    std::int32_t rank = 0;
    std::uint32_t coalition_id = 0;
    std::uint8_t leader_nation = world::kNoNation;
    std::size_t active_member_count = 0;
    std::int32_t combined_power_index = 0;
    std::int32_t combined_victory_points = 0;
    std::int32_t combined_territory_pct = 0;
    char name[48] = {};
};

enum class CampaignOutcome : std::uint8_t {
    Ongoing = 0,
    VictorySolo = 1,
    VictoryCoalition = 2,
    VictoryTimeLimit = 3,
    DefeatEliminated = 4,
    DefeatRivalVictory = 5
};

inline const char* campaign_outcome_es(CampaignOutcome o) noexcept {
    switch (o) {
        case CampaignOutcome::Ongoing:            return "Campaña en curso";
        case CampaignOutcome::VictorySolo:        return "Victoria nacional";
        case CampaignOutcome::VictoryCoalition:   return "Victoria de coalición";
        case CampaignOutcome::VictoryTimeLimit:   return "Victoria por puntos";
        case CampaignOutcome::DefeatEliminated:   return "Derrota por anexión";
        case CampaignOutcome::DefeatRivalVictory: return "Derrota estratégica";
        default:                                  return "Finalizada";
    }
}

/// Resumen estructurado de la campaña (en curso o finalizada).
struct CampaignSummary {
    CampaignOutcome outcome = CampaignOutcome::Ongoing;
    bool ended = false;
    std::uint8_t winner_nation = world::kNoNation;
    std::uint32_t winner_coalition_id = 0;
    std::uint8_t player_nation = 0;
    std::int32_t player_final_rank = 0;
    std::int32_t player_victory_points = 0;
    std::int32_t player_power_index = 0;
    std::int32_t player_peak_power = 0;
    std::int32_t player_peak_provinces = 0;
    std::int32_t elapsed_days = 0;
    simulation::WorldTime ended_time = 0;
    char winner_label[64] = {};
    char end_reason_es[144] = {};
};

/// Registro histórico de resultados de campañas anteriores (persistido).
struct CampaignResultRecord {
    std::uint32_t record_id = 0;
    CampaignOutcome outcome = CampaignOutcome::Ongoing;
    std::uint8_t player_nation = 0;
    std::uint8_t winner_nation = world::kNoNation;
    std::uint32_t winner_coalition_id = 0;
    std::int32_t player_rank = 0;
    std::int32_t player_vp = 0;
    std::int32_t player_power = 0;
    std::int32_t elapsed_days = 0;
    simulation::WorldTime recorded_time = 0;
    char winner_label[64] = {};
    char summary_es[144] = {};
};

/// Configuración equilibrada de coaliciones y criterios de victoria (configurable offline).
struct CoalitionVictoryConfig {
    std::int64_t scoring_interval_seconds = simulation::kSecondsPerDay;

    // Límites y reglas de coaliciones
    std::size_t min_coalition_members = 2U;
    std::size_t max_coalition_members = 3U;
    std::size_t max_active_coalitions = 8U;
    std::int32_t max_vp_gain_per_cycle = 35;
    std::int64_t invitation_expire_seconds = 3 * simulation::kSecondsPerDay;
    bool dissolve_on_leader_fall_if_no_successor = true;
    bool sync_diplomacy_on_coalition_join = true;

    // Criterios de victoria por defecto: Conquista Total del 100% del mapa (individual o coalición).
    // (Los umbrales clásicos de hegemonía por PV siguen disponibles sobrescribiendo CoalitionVictoryConfig).
    bool enable_solo_victory = true;
    bool enable_coalition_victory = true;
    bool enable_time_limit_victory = true;

    std::int32_t solo_vp_target = 0;
    std::int32_t coalition_vp_target = 0;
    std::int32_t solo_min_territory_pct = 100;
    std::int32_t coalition_min_territory_pct = 100;
    std::int32_t min_military_pillar_score = 0;
    std::int32_t min_stability_pillar_score = 0;
    std::int32_t min_coalition_member_share_pct = 0;
    std::int32_t min_campaign_days_for_victory = 1;
    std::int32_t required_hold_cycles = 1;
    std::int32_t max_campaign_days = 0;                // 0 = sin límite temporal fijo
};

struct VictoryDiagnostics {
    std::uint64_t scoring_cycles_run = 0;
    std::uint64_t coalitions_created = 0;
    std::uint64_t coalitions_dissolved = 0;
    std::uint64_t invitations_sent = 0;
    std::uint64_t invitations_accepted = 0;
    std::uint64_t members_left = 0;
    std::uint64_t members_expelled = 0;
    simulation::EventId next_score_event_id = simulation::kInvalidEventId;
    simulation::WorldTime next_score_time = 0;
};

} // namespace engine::victory

#endif // ENGINE_VICTORY_VICTORY_TYPES_HPP
