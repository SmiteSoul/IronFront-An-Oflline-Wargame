#ifndef ENGINE_NEWSPAPER_NEWSPAPER_TYPES_HPP
#define ENGINE_NEWSPAPER_NEWSPAPER_TYPES_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "engine/simulation/simulation_event.hpp"
#include "engine/simulation/world_clock.hpp"
#include "engine/world/world_types.hpp"

namespace engine::newspaper {

/// Identificador único del subsistema de Periódico Diario y Centro de Alertas.
constexpr std::uint16_t kNewspaperSubsystemId = 800U;

/// Evento discreto de publicación diaria (CustomStart + 70, sin colisión).
constexpr simulation::EventType kNewspaperDailyPublishEvent =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 70U);

constexpr std::size_t kAlertCategoryCount = 5U;
constexpr std::size_t kMaxSeenDedupKeys = 512U;
constexpr std::size_t kMaxArticleParticipants = 4U;

/// Categorías obligatorias de filtrado en el Centro de Alertas.
enum class AlertCategory : std::uint8_t {
    Economy = 0,      // Economía
    Politics = 1,     // Política
    Diplomacy = 2,    // Diplomacia
    Military = 3,     // Ejército
    Intelligence = 4  // Inteligencia
};

inline const char* alert_category_es(AlertCategory cat) noexcept {
    switch (cat) {
        case AlertCategory::Economy:      return "Economía";
        case AlertCategory::Politics:     return "Política";
        case AlertCategory::Diplomacy:    return "Diplomacia";
        case AlertCategory::Military:     return "Ejército";
        case AlertCategory::Intelligence: return "Inteligencia";
        default:                          return "General";
    }
}

inline const char* alert_category_short_es(AlertCategory cat) noexcept {
    switch (cat) {
        case AlertCategory::Economy:      return "ECON";
        case AlertCategory::Politics:     return "POL";
        case AlertCategory::Diplomacy:    return "DIP";
        case AlertCategory::Military:     return "EJÉR";
        case AlertCategory::Intelligence: return "INTEL";
        default:                          return "GEN";
    }
}

/// Nivel de severidad interno (compatibilidad).
enum class AlertSeverity : std::uint8_t {
    Info = 0,
    Warning = 1,
    Urgent = 2,
    Critical = 3
};

inline const char* alert_severity_es(AlertSeverity sev) noexcept {
    switch (sev) {
        case AlertSeverity::Info:     return "INFORMATIVA";
        case AlertSeverity::Warning:  return "IMPORTANTE";
        case AlertSeverity::Urgent:   return "IMPORTANTE";
        case AlertSeverity::Critical: return "CRÍTICA";
        default:                      return "INFORMATIVA";
    }
}

/// Clasificación visible de alertas en tres niveles claros para el jugador.
enum class AlertTier : std::uint8_t {
    Informative = 0, // Merece conocerse, no requiere reacción inmediata
    Important = 1,   // Afecta significativamente a la nación
    Critical = 2     // Requiere atención inmediata
};

inline AlertTier alert_tier_from_severity(AlertSeverity sev) noexcept {
    switch (sev) {
        case AlertSeverity::Critical: return AlertTier::Critical;
        case AlertSeverity::Urgent:
        case AlertSeverity::Warning:  return AlertTier::Important;
        case AlertSeverity::Info:
        default:                      return AlertTier::Informative;
    }
}

inline const char* alert_tier_es(AlertTier tier) noexcept {
    switch (tier) {
        case AlertTier::Critical:    return "CRÍTICA";
        case AlertTier::Important:   return "IMPORTANTE";
        case AlertTier::Informative:
        default:                     return "INFORMATIVA";
    }
}

inline const char* alert_tier_short_es(AlertTier tier) noexcept {
    switch (tier) {
        case AlertTier::Critical:    return "CRÍT.";
        case AlertTier::Important:   return "IMP.";
        case AlertTier::Informative:
        default:                     return "INFO";
    }
}

/// Evaluación explícita de relevancia antes de publicar en el periódico o alertar al jugador.
struct EventEvaluation {
    std::uint8_t strategic_score = 0;    // 0..100: importancia estratégica global
    std::uint8_t magnitude_score = 0;    // 0..100: magnitud (bajas, déficit, rango de obra)
    std::uint8_t player_relevance = 0;   // 0..100: impacto directo sobre la nación del jugador
    std::uint8_t impact_score = 0;       // 0..100: consecuencias económicas/militares/diplomáticas
    bool intervention_needed = false;    // requiere respuesta o decisión del jugador
    bool publish_newspaper = false;      // digno de El Diario Europeo
    bool raise_alert = false;            // relevante para el Centro de Alertas del jugador
    AlertSeverity severity = AlertSeverity::Info;
    AlertTier tier = AlertTier::Informative;
};

/// Tipos editoriales de noticia cubiertos por El Diario Europeo y el Centro de Alertas.
enum class NewsTopic : std::uint8_t {
    WarDeclaration = 0,      // Declaraciones de guerra
    Treaty = 1,              // Tratados y acuerdos
    Battle = 2,              // Batallas y bajas relevantes
    Conquest = 3,            // Conquistas
    TerritorialLoss = 4,     // Pérdidas territoriales
    CapitalFall = 5,         // Caídas de capitales
    EconomicCrisis = 6,      // Crisis económicas nacionales
    Revolt = 7,              // Revueltas
    MajorConstruction = 8,   // Construcciones estratégicas
    DiplomaticMove = 9,      // Rupturas y giros diplomáticos
    EspionageDiscovered = 10,// Espionaje descubierto
    RankingUpdate = 11,      // Clasificación y puntuación / fin de campaña
    HistoricalEvent = 12,    // Acontecimientos históricos / hipotéticos
    ArmyDestroyed = 13,      // Destrucción completa de una formación militar
    TradeDisruption = 14,    // Suspensión o incumplimiento comercial
    BorderThreat = 15,       // Concentración militar enemiga cerca de la frontera propia
    NationEliminated = 16    // Rendición total / desaparición de una nación
};

inline const char* news_topic_es(NewsTopic t) noexcept {
    switch (t) {
        case NewsTopic::WarDeclaration:      return "GUERRA";
        case NewsTopic::Treaty:              return "TRATADO";
        case NewsTopic::Battle:              return "BATALLA";
        case NewsTopic::Conquest:            return "CONQUISTA";
        case NewsTopic::TerritorialLoss:     return "PÉRDIDA TERR.";
        case NewsTopic::CapitalFall:         return "CAPITAL";
        case NewsTopic::EconomicCrisis:      return "CRISIS ECON.";
        case NewsTopic::Revolt:              return "REVUELTA";
        case NewsTopic::MajorConstruction:   return "OBRA ESTRAT.";
        case NewsTopic::DiplomaticMove:      return "DIPLOMACIA";
        case NewsTopic::EspionageDiscovered: return "ESPIONAJE";
        case NewsTopic::RankingUpdate:       return "CLASIFICACIÓN";
        case NewsTopic::HistoricalEvent:     return "HISTORIA";
        case NewsTopic::ArmyDestroyed:       return "EJÉRCITO DESTR.";
        case NewsTopic::TradeDisruption:     return "COMERCIO";
        case NewsTopic::BorderThreat:        return "AMENAZA FRON.";
        case NewsTopic::NationEliminated:    return "CAPITULACIÓN";
        default:                             return "NOTICIA";
    }
}

inline AlertCategory news_topic_category(NewsTopic t) noexcept {
    switch (t) {
        case NewsTopic::EconomicCrisis:
        case NewsTopic::MajorConstruction:
        case NewsTopic::TradeDisruption:
            return AlertCategory::Economy;
        case NewsTopic::Revolt:
        case NewsTopic::HistoricalEvent:
        case NewsTopic::RankingUpdate:
        case NewsTopic::CapitalFall:
            return AlertCategory::Politics;
        case NewsTopic::WarDeclaration:
        case NewsTopic::Treaty:
        case NewsTopic::DiplomaticMove:
            return AlertCategory::Diplomacy;
        case NewsTopic::Battle:
        case NewsTopic::Conquest:
        case NewsTopic::TerritorialLoss:
        case NewsTopic::ArmyDestroyed:
        case NewsTopic::BorderThreat:
        case NewsTopic::NationEliminated:
            return AlertCategory::Military;
        case NewsTopic::EspionageDiscovered:
            return AlertCategory::Intelligence;
        default:
            return AlertCategory::Politics;
    }
}

constexpr std::size_t kNewsTopicCount = 17U;

/// Etiqueta descriptiva en español del tipo de informe para el panel de personalización.
inline const char* news_topic_report_label_es(NewsTopic t) noexcept {
    switch (t) {
        case NewsTopic::WarDeclaration:      return "Declaraciones de guerra";
        case NewsTopic::Treaty:              return "Tratados y alianzas";
        case NewsTopic::Battle:              return "Batallas relevantes";
        case NewsTopic::Conquest:            return "Conquistas propias";
        case NewsTopic::TerritorialLoss:     return "Pérdidas territoriales";
        case NewsTopic::CapitalFall:         return "Caídas de capital";
        case NewsTopic::EconomicCrisis:      return "Crisis y escasez crítica";
        case NewsTopic::Revolt:              return "Revueltas provinciales";
        case NewsTopic::MajorConstruction:   return "Obras estratégicas";
        case NewsTopic::DiplomaticMove:      return "Rupturas y embargos";
        case NewsTopic::EspionageDiscovered: return "Espionaje y sabotajes";
        case NewsTopic::RankingUpdate:       return "Clasificación y campaña";
        case NewsTopic::HistoricalEvent:     return "Sucesos históricos";
        case NewsTopic::ArmyDestroyed:       return "Ejércitos destruidos";
        case NewsTopic::TradeDisruption:     return "Suspensiones comerciales";
        case NewsTopic::BorderThreat:        return "Amenazas fronterizas";
        case NewsTopic::NationEliminated:    return "Victorias y anexiones totales";
        default:                             return "Informes generales";
    }
}

/// Perfiles rápidos de personalización de notificaciones.
enum class NotificationPreset : std::uint8_t {
    All = 0,               // Todos los informes y niveles activos
    MilitaryAndCrises = 1, // Combate, fronteras, guerras, revueltas, crisis y espionaje (Importante+)
    EconomyAndTrade = 2,   // Crisis, obras, comercio, tratados y embargos
    CriticalOnly = 3       // Únicamente alertas de prioridad crítica
};

/// Preferencias personalizables de notificaciones e informes elegidas por el jugador.
/// Filtran avisos emergentes, sonido, pulsos en mapa y (opcionalmente) la lista/campana de alertas
/// sin alterar el archivo histórico determinista de El Diario Europeo.
struct NotificationPreferences {
    std::array<bool, kNewsTopicCount> enabled_topics = {
        true, true, true, true, true, true, true, true,
        true, true, true, true, true, true, true, true, true
    };
    AlertTier min_tier = AlertTier::Informative;
    bool notify_world_headlines = true;
    bool play_sound = true;
    bool show_province_pulse = true;
    bool apply_filter_to_center = true;

    bool is_topic_enabled(NewsTopic topic) const noexcept {
        const auto idx = static_cast<std::size_t>(topic);
        return (idx < kNewsTopicCount) ? enabled_topics[idx] : true;
    }

    void set_topic_enabled(NewsTopic topic, bool enabled) noexcept {
        const auto idx = static_cast<std::size_t>(topic);
        if (idx < kNewsTopicCount) {
            enabled_topics[idx] = enabled;
        }
    }

    void toggle_topic(NewsTopic topic) noexcept {
        set_topic_enabled(topic, !is_topic_enabled(topic));
    }

    bool is_category_all_enabled(AlertCategory cat) const noexcept {
        bool any = false;
        for (std::size_t i = 0U; i < kNewsTopicCount; ++i) {
            const auto t = static_cast<NewsTopic>(i);
            if (news_topic_category(t) == cat) {
                any = true;
                if (!enabled_topics[i]) return false;
            }
        }
        return any;
    }

    bool is_category_any_enabled(AlertCategory cat) const noexcept {
        for (std::size_t i = 0U; i < kNewsTopicCount; ++i) {
            const auto t = static_cast<NewsTopic>(i);
            if (news_topic_category(t) == cat && enabled_topics[i]) return true;
        }
        return false;
    }

    void set_category_enabled(AlertCategory cat, bool enabled) noexcept {
        for (std::size_t i = 0U; i < kNewsTopicCount; ++i) {
            const auto t = static_cast<NewsTopic>(i);
            if (news_topic_category(t) == cat) {
                enabled_topics[i] = enabled;
            }
        }
    }

    std::size_t enabled_topic_count() const noexcept {
        std::size_t count = 0U;
        for (bool b : enabled_topics) {
            if (b) ++count;
        }
        return count;
    }

    bool is_default_all() const noexcept {
        return min_tier == AlertTier::Informative &&
               notify_world_headlines &&
               enabled_topic_count() == kNewsTopicCount;
    }

    void apply_preset(NotificationPreset preset) noexcept {
        switch (preset) {
            case NotificationPreset::All:
                enabled_topics.fill(true);
                min_tier = AlertTier::Informative;
                notify_world_headlines = true;
                break;
            case NotificationPreset::MilitaryAndCrises:
                enabled_topics.fill(false);
                set_topic_enabled(NewsTopic::WarDeclaration, true);
                set_topic_enabled(NewsTopic::Battle, true);
                set_topic_enabled(NewsTopic::Conquest, true);
                set_topic_enabled(NewsTopic::TerritorialLoss, true);
                set_topic_enabled(NewsTopic::CapitalFall, true);
                set_topic_enabled(NewsTopic::EconomicCrisis, true);
                set_topic_enabled(NewsTopic::Revolt, true);
                set_topic_enabled(NewsTopic::EspionageDiscovered, true);
                set_topic_enabled(NewsTopic::ArmyDestroyed, true);
                set_topic_enabled(NewsTopic::BorderThreat, true);
                set_topic_enabled(NewsTopic::NationEliminated, true);
                min_tier = AlertTier::Important;
                notify_world_headlines = false;
                break;
            case NotificationPreset::EconomyAndTrade:
                enabled_topics.fill(false);
                set_topic_enabled(NewsTopic::EconomicCrisis, true);
                set_topic_enabled(NewsTopic::MajorConstruction, true);
                set_topic_enabled(NewsTopic::TradeDisruption, true);
                set_topic_enabled(NewsTopic::Treaty, true);
                set_topic_enabled(NewsTopic::DiplomaticMove, true);
                set_topic_enabled(NewsTopic::Revolt, true);
                min_tier = AlertTier::Informative;
                notify_world_headlines = false;
                break;
            case NotificationPreset::CriticalOnly:
                enabled_topics.fill(true);
                min_tier = AlertTier::Critical;
                notify_world_headlines = false;
                break;
        }
    }

    bool matches_alert(bool is_player_alert, NewsTopic topic, AlertTier tier) const noexcept {
        if (!is_player_alert) return false;
        if (static_cast<int>(tier) < static_cast<int>(min_tier)) return false;
        return is_topic_enabled(topic);
    }

    bool matches_toast(
        bool is_player_alert,
        bool publish_newspaper,
        std::uint8_t strategic_score,
        NewsTopic topic,
        AlertTier tier) const noexcept {
        if (is_player_alert) {
            return matches_alert(true, topic, tier);
        }
        if (publish_newspaper && strategic_score >= 80U) {
            if (!notify_world_headlines) return false;
            if (!is_topic_enabled(topic)) return false;
            if (min_tier == AlertTier::Critical && tier != AlertTier::Critical && strategic_score < 90U) {
                return false;
            }
            return true;
        }
        return false;
    }
};

/// Subsistema del motor que originó de forma verificable una noticia o alerta.
enum class NewsSourceSubsystem : std::uint8_t {
    Economy = 0,
    Military = 1,
    Province = 2,
    Diplomacy = 3,
    Intelligence = 4,
    Politics = 5,
    Victory = 6,
    Market = 7
};

inline const char* news_source_code(NewsSourceSubsystem s) noexcept {
    switch (s) {
        case NewsSourceSubsystem::Economy:      return "ECO";
        case NewsSourceSubsystem::Military:     return "MIL";
        case NewsSourceSubsystem::Province:     return "PRV";
        case NewsSourceSubsystem::Diplomacy:    return "DIP";
        case NewsSourceSubsystem::Intelligence: return "INT";
        case NewsSourceSubsystem::Politics:     return "HIS";
        case NewsSourceSubsystem::Victory:      return "VIC";
        case NewsSourceSubsystem::Market:       return "MER";
        default:                                return "SYS";
    }
}

/// Referencia trazable al evento o registro real del motor que originó la noticia.
struct NewsEventRef {
    NewsSourceSubsystem source = NewsSourceSubsystem::Politics;
    std::uint32_t source_record_id = 0;
    simulation::WorldTime world_time = 0;
    char code[32] = {};
};

/// Registro editorial/alerta derivado deterministamente del historial real del motor.
struct NewsArticle {
    std::uint32_t article_id = 0;
    std::uint32_t edition_number = 1;
    simulation::WorldTime world_time = 0;
    simulation::WorldDate date{};
    NewsTopic topic = NewsTopic::HistoricalEvent;
    AlertCategory category = AlertCategory::Politics;
    AlertSeverity severity = AlertSeverity::Info;
    AlertTier tier = AlertTier::Informative;

    bool publish_newspaper = true;
    bool is_player_alert = false;
    bool intervention_needed = false;
    std::uint16_t group_count = 1U;
    std::uint8_t strategic_score = 0U;

    std::uint8_t participant_count = 0;
    std::array<std::uint8_t, kMaxArticleParticipants> participants = {
        world::kNoNation, world::kNoNation, world::kNoNation, world::kNoNation
    };
    std::uint16_t province_id = world::kNoProvince;
    bool read = false;
    bool is_hypothetical = false;
    std::uint64_t dedup_key = 0;
    std::uint64_t group_key = 0;

    NewsEventRef event_ref = {};
    char headline[96] = {};
    char body[256] = {};
    char alert_headline[96] = {};
    char alert_body[256] = {};
    char alert_action_hint[96] = {};
    char participants_label[96] = {};
    char province_label[48] = {};

    const char* display_alert_headline() const noexcept {
        return (alert_headline[0] != '\0') ? alert_headline : headline;
    }
    const char* display_alert_body() const noexcept {
        return (alert_body[0] != '\0') ? alert_body : body;
    }
};

/// Edición diaria agrupada del periódico histórico (permite consultar números anteriores).
struct NewspaperEdition {
    std::uint32_t edition_number = 1;
    simulation::WorldDate date{};
    simulation::WorldTime publish_time = 0;
    std::uint32_t lead_article_id = 0;
    std::uint32_t total_articles_published = 0;
    std::vector<std::uint32_t> article_ids;
    char lead_headline[96] = {};
};

/// Parámetros de archivo compacto y frecuencia de publicación.
struct NewspaperConfig {
    std::int64_t publish_interval_seconds = simulation::kSecondsPerDay;
    std::size_t max_archived_articles = 240U;
    std::size_t max_archived_editions = 64U;
    bool publish_daily_ranking = true;
    bool include_secondary_constructions = false;
    std::int32_t min_foreign_battle_casualties = 5;
    std::int64_t min_foreign_shortage_deficit = 25;
    std::int32_t border_threat_war_units = 4;
    std::int32_t border_threat_peace_units = 8;
};

/// Diagnóstico y estadísticas de integridad del archivo de prensa.
struct NewspaperDiagnostics {
    std::uint64_t articles_generated = 0;
    std::uint64_t newspaper_published = 0;
    std::uint64_t player_alerts_raised = 0;
    std::uint64_t events_suppressed = 0;
    std::uint64_t alerts_grouped = 0;
    std::uint64_t duplicates_blocked = 0;
    std::uint64_t editions_published = 0;
    std::uint64_t articles_compacted = 0;
    std::uint64_t editions_compacted = 0;
    simulation::EventId next_publish_event_id = simulation::kInvalidEventId;
    simulation::WorldTime next_publish_time = 0;
    std::uint64_t checksum = 0;
};

} // namespace engine::newspaper

#endif // ENGINE_NEWSPAPER_NEWSPAPER_TYPES_HPP
