#ifndef ENGINE_POLITICS_HISTORICAL_TYPES_HPP
#define ENGINE_POLITICS_HISTORICAL_TYPES_HPP

#include <array>
#include <cstddef>
#include <cstdint>

#include "engine/ai/ai_types.hpp"
#include "engine/simulation/simulation_event.hpp"
#include "engine/simulation/world_clock.hpp"
#include "engine/world/world_types.hpp"

namespace engine::politics {

/// Identificador único del subsistema de política histórica en SimulationScheduler.
constexpr std::uint16_t kHistoricalSubsystemId = 550U;

/// Eventos discretos propios (CustomStart + 50..51, sin colisión con otros subsistemas).
constexpr simulation::EventType kHistoricalDailyEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 50U);
constexpr simulation::EventType kHistoricalEvalEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 51U);

constexpr std::size_t kMaxPoliticalNations = ai::kMaxAINations; // 32 entidades
constexpr std::size_t kMaxHistoricalChoices = 3U;
constexpr std::size_t kMaxHistoricalLogEntries = 64U;
constexpr std::size_t kMaxPendingHistoricalEvents = 16U;

/// Distinción obligatoria entre hechos históricos documentados e hipótesis contrafactuales.
enum class EventOrigin : std::uint8_t {
    HistoricalDocumented = 0, // Acontecimiento histórico documentado (1908–1914)
    Hypothetical = 1          // Acontecimiento hipotético / divergencia alternativa
};

inline const char* event_origin_es(EventOrigin o) noexcept {
    switch (o) {
        case EventOrigin::HistoricalDocumented: return "HISTÓRICO";
        case EventOrigin::Hypothetical:         return "HIPOTÉTICO";
        default:                                return "EVENTO";
    }
}

/// Nivel de obligación militar de una entidad dependiente hacia su metrópoli.
enum class MilitaryObligation : std::uint8_t {
    None = 0,      // Sin obligación militar directa
    Defensive = 1, // Paso militar + apoyo defensivo si la metrópoli es atacada
    Mandatory = 2  // Obligación militar plena en guerras de la metrópoli
};

inline const char* military_obligation_es(MilitaryObligation m) noexcept {
    switch (m) {
        case MilitaryObligation::None:      return "Ninguna";
        case MilitaryObligation::Defensive: return "Defensiva";
        case MilitaryObligation::Mandatory: return "Obligatoria";
        default:                            return "Ninguna";
    }
}

/// Arquetipo canónico de los 8 estatus políticos con efectos mecánicos propios.
enum class PoliticalStatusArchetype : std::uint8_t {
    Empire = 0,              // Imperio
    Monarchy = 1,            // Monarquía
    Republic = 2,            // República
    Colony = 3,              // Colonia
    Protectorate = 4,        // Protectorado
    AutonomousTerritory = 5, // Territorio autónomo
    Vassal = 6,              // Vasallo
    Occupied = 7             // Territorio ocupado
};

inline PoliticalStatusArchetype political_archetype(ai::PoliticalStatus1908 st) noexcept {
    switch (st) {
        case ai::PoliticalStatus1908::Empire:                return PoliticalStatusArchetype::Empire;
        case ai::PoliticalStatus1908::Monarchy:              return PoliticalStatusArchetype::Monarchy;
        case ai::PoliticalStatus1908::Republic:              return PoliticalStatusArchetype::Republic;
        case ai::PoliticalStatus1908::Colony:                return PoliticalStatusArchetype::Colony;
        case ai::PoliticalStatus1908::Protectorate:          return PoliticalStatusArchetype::Protectorate;
        case ai::PoliticalStatus1908::AutonomousState:
        case ai::PoliticalStatus1908::GrandDuchy:            return PoliticalStatusArchetype::AutonomousTerritory;
        case ai::PoliticalStatus1908::TributaryPrincipality:
        case ai::PoliticalStatus1908::Vassal:                return PoliticalStatusArchetype::Vassal;
        case ai::PoliticalStatus1908::Occupied:              return PoliticalStatusArchetype::Occupied;
        case ai::PoliticalStatus1908::Independent:
        default:                                             return PoliticalStatusArchetype::Republic;
    }
}

inline const char* archetype_name_es(PoliticalStatusArchetype a) noexcept {
    switch (a) {
        case PoliticalStatusArchetype::Empire:              return "Imperio";
        case PoliticalStatusArchetype::Monarchy:            return "Monarquía";
        case PoliticalStatusArchetype::Republic:            return "República";
        case PoliticalStatusArchetype::Colony:              return "Colonia";
        case PoliticalStatusArchetype::Protectorate:        return "Protectorado";
        case PoliticalStatusArchetype::AutonomousTerritory: return "Territorio autónomo";
        case PoliticalStatusArchetype::Vassal:              return "Vasallo";
        case PoliticalStatusArchetype::Occupied:            return "Territorio ocupado";
        default:                                            return "Independiente";
    }
}

/// Efectos mecánicos deterministas asociados a cada estatus político.
struct PoliticalStatusEffects {
    PoliticalStatusArchetype archetype = PoliticalStatusArchetype::Monarchy;
    bool is_dependent = false;
    std::int32_t default_autonomy_pct = 100;   // 0..100
    std::int32_t default_tribute_pct = 0;      // % del superávit diario enviado a la metrópoli
    std::int32_t production_mod_pct = 0;       // Bono/penalización de producción (%)
    std::int32_t tax_mod_pct = 0;              // Bono/penalización fiscal (%)
    std::int32_t extra_corruption_pct = 0;     // Fricción administrativa añadida (0..50)
    std::int32_t morale_bonus = 0;             // Sesgo sobre moral provincial
    std::int32_t prestige_monthly_delta = 0;   // Tendencia de prestigio/popularidad global
    std::int32_t unrest_daily_base_x10 = 0;    // Tendencia diaria de agitación (en décimas)
    MilitaryObligation default_obligation = MilitaryObligation::None;
    bool restricts_offensive_war = false;
    bool restricts_independent_cession = false;
    const char* summary_es = "";
};

inline PoliticalStatusEffects status_effects_for(ai::PoliticalStatus1908 st) noexcept {
    switch (political_archetype(st)) {
        case PoliticalStatusArchetype::Empire:
            return PoliticalStatusEffects{
                PoliticalStatusArchetype::Empire, false,
                100, 0, +8, +6, 6, +2, +1, 0,
                MilitaryObligation::None, false, false,
                "Prod +8%, Imp +6%, Corr +6%, prestigio alto"
            };
        case PoliticalStatusArchetype::Monarchy:
            return PoliticalStatusEffects{
                PoliticalStatusArchetype::Monarchy, false,
                100, 0, +2, +4, 2, +3, 0, 0,
                MilitaryObligation::None, false, false,
                "Prod +2%, Imp +4%, Corr +2%, moral estable"
            };
        case PoliticalStatusArchetype::Republic:
            return PoliticalStatusEffects{
                PoliticalStatusArchetype::Republic, false,
                100, 0, +6, +2, 0, +1, 0, 0,
                MilitaryObligation::None, false, false,
                "Prod +6%, Imp +2%, Corr +0%, eficiencia civil"
            };
        case PoliticalStatusArchetype::Colony:
            return PoliticalStatusEffects{
                PoliticalStatusArchetype::Colony, true,
                18, 22, -6, -10, 8, -6, -1, +8,
                MilitaryObligation::Mandatory, true, true,
                "Tributo 22%, Auton 18%, oblig. militar plena"
            };
        case PoliticalStatusArchetype::Protectorate:
            return PoliticalStatusEffects{
                PoliticalStatusArchetype::Protectorate, true,
                42, 14, -2, -4, 4, -3, 0, +4,
                MilitaryObligation::Defensive, true, true,
                "Tributo 14%, Auton 42%, oblig. defensiva"
            };
        case PoliticalStatusArchetype::AutonomousTerritory:
            return PoliticalStatusEffects{
                PoliticalStatusArchetype::AutonomousTerritory, true,
                72, 6, +2, 0, 2, +1, 0, +2,
                MilitaryObligation::Defensive, true, true,
                "Tributo 6%, Auton 72%, alta autonomía"
            };
        case PoliticalStatusArchetype::Vassal:
            return PoliticalStatusEffects{
                PoliticalStatusArchetype::Vassal, true,
                55, 16, 0, -2, 3, -2, 0, +5,
                MilitaryObligation::Mandatory, false, true,
                "Tributo 16%, Auton 55%, oblig. militar"
            };
        case PoliticalStatusArchetype::Occupied:
            return PoliticalStatusEffects{
                PoliticalStatusArchetype::Occupied, true,
                12, 20, -14, -18, 12, -12, -1, +12,
                MilitaryObligation::None, true, true,
                "Tributo 20%, Prod -14%, fuerte agitación"
            };
    }
    return PoliticalStatusEffects{};
}

/// Estado político dinámico por nación (relación metrópoli–dependiente y tensiones internas).
struct NationPoliticsState {
    ai::PoliticalStatus1908 status = ai::PoliticalStatus1908::Monarchy;
    std::uint8_t suzerain_nation = world::kNoNation;
    std::int32_t autonomy_pct = 100;             // 0..100
    std::int32_t tribute_pct = 0;                // 0..40 (% ingresos excedentes)
    std::int32_t independence_unrest_x10 = 0;    // 0..1000 (dividido por 10 => 0..100%)
    MilitaryObligation military_obligation = MilitaryObligation::None;
    std::int64_t last_daily_tribute_money = 0;
    std::int64_t total_tribute_paid = 0;
    std::uint16_t obligations_honored = 0;
    std::uint16_t obligations_refused = 0;
    std::int32_t unrest_days_critical = 0;
    bool revolt_pending = false;
    bool independence_achieved = false;
};

/// Identificadores estables de todos los eventos históricos (1908–1914) e hipotéticos.
enum class HistoricalEventId : std::uint16_t {
    None = 0,
    // --- Acontecimientos históricos documentados (1908–1914) ---
    YoungTurks1908 = 1,
    BulgariaIndependence1908 = 2,
    BosnianCrisis1908 = 3,
    CreteEnosisClaim1908 = 4,
    MontenegroKingdom1910 = 5,
    PortugalRepublic1910 = 6,
    AgadirCrisis1911 = 7,
    ItaloTurkishWar1911 = 8,
    TreatyOfFez1912 = 9,
    BalkanLeague1912 = 10,
    FirstBalkanWar1912 = 11,
    TreatyOfLondon1913 = 12,
    SecondBalkanWar1913 = 13,
    TreatyOfBucharest1913 = 14,
    ZabernArmsRace1913 = 15,
    SarajevoAssassination1914 = 16,
    JulyCrisisWar1914 = 17,
    // --- Acontecimientos hipotéticos / divergencias alternativas ---
    HypDanubianFederation1911 = 101,
    HypMediterraneanConcert1912 = 102,
    HypAngloGermanDetente1913 = 103,
    HypIndependenceUprising = 104
};

struct HistoricalChoiceDef {
    const char* button_label = "";
    const char* title = "";
    const char* effect_preview = "";
};

struct HistoricalEventDef {
    HistoricalEventId id = HistoricalEventId::None;
    const char* code = "";
    const char* title = "";
    EventOrigin origin = EventOrigin::HistoricalDocumented;
    std::int32_t year = 1908;
    std::int32_t month = 1;
    std::int32_t day = 1;
    const char* date_label = "";
    const char* source_citation = "";
    const char* summary = "";
    const char* conditions_label = "";
    const char* participants_label = "";
    std::uint8_t choice_count = 2;
    std::array<HistoricalChoiceDef, kMaxHistoricalChoices> choices = {};
};

/// Evento actualmente pendiente de decisión del jugador.
struct PendingHistoricalEvent {
    HistoricalEventId event_id = HistoricalEventId::None;
    std::uint8_t focus_nation = world::kNoNation;     // Nación principal que decide
    std::uint8_t secondary_nation = world::kNoNation; // Ej. metrópoli en levantamientos
    simulation::WorldTime trigger_time = 0;
    simulation::WorldTime auto_resolve_time = 0;
    bool active = false;
    char dynamic_title[80] = {};
    char dynamic_summary[160] = {};
};

/// Registro persistente en la crónica histórica.
struct HistoricalLogRecord {
    HistoricalEventId event_id = HistoricalEventId::None;
    EventOrigin origin = EventOrigin::HistoricalDocumented;
    simulation::WorldTime world_time = 0;
    simulation::WorldDate date{};
    std::uint8_t focus_nation = world::kNoNation;
    std::uint8_t chosen_option = 0;
    bool resolved_by_player = false;
    char title[72] = {};
    char source_short[64] = {};
    char effect_summary[128] = {};
};

struct HistoricalPoliticsDiagnostics {
    std::int32_t european_tension = 18; // 0..100
    std::uint32_t events_triggered = 0;
    std::uint32_t events_resolved = 0;
    std::uint32_t historical_resolved = 0;
    std::uint32_t hypothetical_resolved = 0;
    std::uint32_t military_obligations_invoked = 0;
    std::uint32_t independence_crises = 0;
    std::int64_t total_tribute_transferred = 0;
    std::uint64_t checksum = 0;
};

} // namespace engine::politics

#endif // ENGINE_POLITICS_HISTORICAL_TYPES_HPP
