#ifndef ENGINE_NEWSPAPER_NEWSPAPER_SYSTEM_HPP
#define ENGINE_NEWSPAPER_NEWSPAPER_SYSTEM_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "engine/ai/diplomacy_system.hpp"
#include "engine/ai/intelligence_system.hpp"
#include "engine/core/error.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/economy/world_market.hpp"
#include "engine/military/military_system.hpp"
#include "engine/newspaper/newspaper_types.hpp"
#include "engine/politics/historical_politics_system.hpp"
#include "engine/province/province_manager.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/victory/coalition_victory_system.hpp"
#include "engine/world/world_types.hpp"

namespace engine::newspaper {

/// Periódico Diario Histórico ("El Diario Europeo") y Centro de Alertas de IRON FRONT.
///
/// Evalúa cada acontecimiento real del motor (importancia estratégica, magnitud,
/// relevancia para el jugador y necesidad de intervención) antes de decidir si se
/// publica en el periódico, genera una alerta al jugador, ambos (con redacción
/// diferenciada) o pasa desapercibido. Nunca inventa hechos ni revela espionaje oculto.
class NewspaperSystem final : public simulation::ISimulationSubsystem {
public:
    NewspaperSystem() = default;

    std::uint16_t subsystem_id() const noexcept override { return kNewspaperSubsystemId; }
    const char* subsystem_name() const noexcept override { return "Periódico Diario y Alertas"; }

    core::Error initialize(
        const world::WorldMap& world,
        simulation::SimulationManager& sim,
        const economy::EconomySystem* econ,
        const military::MilitarySystem* mil,
        const ai::DiplomaticSystem* diplo,
        const ai::IntelligenceSystem* intel,
        const province::ProvinceManager* pm,
        const politics::HistoricalPoliticsSystem* politics,
        const victory::CoalitionVictorySystem* victory,
        std::uint8_t player_nation_id = 0,
        const NewspaperConfig& config = NewspaperConfig{}) noexcept;

    /// Enlaza opcionalmente el mercado bilateral para reportar tratados suspendidos o incumplidos.
    void set_world_market(const economy::WorldMarket* market) noexcept { market_ = market; }

    void reset() noexcept;

    void set_player_nation(std::uint8_t nation_id) noexcept { player_nation_id_ = nation_id; }
    std::uint8_t player_nation() const noexcept { return player_nation_id_; }

    /// Despachado por SimulationScheduler al cerrar cada jornada mundial.
    void on_simulation_event(
        const simulation::SimulationEvent& event,
        const simulation::SimulationTick& tick) override;

    /// Recolecta de forma determinista e idempotente todos los nuevos hechos reales
    /// ocurridos en los subsistemas enlazados y los clasifica hacia prensa y/o alertas.
    std::size_t collect_events_now(simulation::WorldTime now) noexcept;

    /// Compila la edición del día actual (recolecta hechos, publica boletín de clasificación
    /// si está configurado y cierra/abre número diario).
    std::uint32_t compile_daily_edition(simulation::WorldTime now) noexcept;

    // --- Consultas de ediciones y artículos ---
    bool is_initialized() const noexcept { return initialized_; }
    const NewspaperConfig& config() const noexcept { return config_; }
    const NewspaperDiagnostics& diagnostics() const noexcept { return diagnostics_; }

    std::size_t edition_count() const noexcept { return editions_.size(); }
    const NewspaperEdition* edition_at(std::size_t index) const noexcept;
    const NewspaperEdition* find_edition(std::uint32_t edition_number) const noexcept;
    const NewspaperEdition* latest_edition() const noexcept;

    std::size_t article_count() const noexcept { return articles_.size(); }
    const NewsArticle* find_article(std::uint32_t article_id) const noexcept;
    const std::vector<NewsArticle>& all_articles() const noexcept { return articles_; }
    const std::vector<NewspaperEdition>& all_editions() const noexcept { return editions_; }

    /// Artículos publicados en el periódico para una edición (excluye alertas internas exclusivas).
    std::vector<const NewsArticle*> articles_in_edition(std::uint32_t edition_number) const;

    /// Consulta de Centro de Alertas: únicamente acontecimientos relevantes para el jugador.
    std::vector<const NewsArticle*> query_alerts(
        bool filter_by_category,
        AlertCategory category,
        bool unread_only = false,
        AlertSeverity min_severity = AlertSeverity::Info) const;

    /// Consulta de Centro de Alertas con filtro adicional por nivel (Crítica / Importante / Informativa).
    std::vector<const NewsArticle*> query_alerts_by_tier(
        bool filter_by_category,
        AlertCategory category,
        bool filter_by_tier,
        AlertTier tier,
        bool unread_only = false) const;

    std::size_t unread_alert_count() const noexcept;
    std::size_t unread_count_for_category(AlertCategory category) const noexcept;
    std::size_t unread_count_for_tier(AlertTier tier) const noexcept;

    // --- Preferencias personalizables de notificaciones e informes ---
    const NotificationPreferences& notification_preferences() const noexcept { return notif_prefs_; }
    NotificationPreferences& mutable_notification_preferences() noexcept { return notif_prefs_; }
    void set_notification_preferences(const NotificationPreferences& prefs) noexcept { notif_prefs_ = prefs; }
    void reset_notification_preferences() noexcept { notif_prefs_ = NotificationPreferences{}; }

    bool should_notify_toast(const NewsArticle& article) const noexcept;
    bool matches_notification_filter(const NewsArticle& article) const noexcept;

    std::vector<const NewsArticle*> query_alerts_filtered(
        bool filter_by_category,
        AlertCategory category,
        bool unread_only = false,
        bool apply_preferences = true) const;

    std::size_t filtered_unread_alert_count() const noexcept;
    std::size_t filtered_unread_count_for_category(AlertCategory category) const noexcept;
    std::size_t mark_filtered_read(bool filter_by_category, AlertCategory category) noexcept;

    bool mark_article_read(std::uint32_t article_id) noexcept;
    std::size_t mark_all_read() noexcept;
    std::size_t mark_category_read(AlertCategory category) noexcept;

    /// Resumen legible en español de una edición para depuración o inspección.
    std::string build_edition_report_es(std::uint32_t edition_number) const;

    /// Checksum FNV-1a de 64 bits sobre ediciones, noticias, estado de lectura y contadores.
    std::uint64_t compute_checksum() const noexcept;

    /// Serialización binaria compacta (`NEW1` v3, con compatibilidad de lectura para v1 y v2).
    bool export_binary(std::vector<std::uint8_t>& out) const noexcept;
    bool import_binary(const std::uint8_t* data, std::size_t size) noexcept;

private:
    void collect_diplomacy(simulation::WorldTime now) noexcept;
    void collect_military(simulation::WorldTime now) noexcept;
    void collect_provinces(simulation::WorldTime now) noexcept;
    void collect_economy(simulation::WorldTime now) noexcept;
    void collect_market(simulation::WorldTime now) noexcept;
    void collect_border_threats(simulation::WorldTime now) noexcept;
    void collect_intelligence(simulation::WorldTime now) noexcept;
    void collect_politics(simulation::WorldTime now) noexcept;
    void collect_victory_and_ranking(simulation::WorldTime now, bool force_daily_bulletin) noexcept;

    void schedule_next_publish(simulation::WorldTime from_time) noexcept;
    NewspaperEdition& ensure_edition_for_date(const simulation::WorldDate& date, simulation::WorldTime now) noexcept;
    bool push_article(NewsArticle& article) noexcept;
    bool has_seen_key(std::uint64_t key) const noexcept;
    void record_seen_key(std::uint64_t key) noexcept;
    void enforce_compact_limits() noexcept;
    void recompute_edition_lead(NewspaperEdition& ed) const noexcept;

    std::string nation_name_safe(std::uint8_t nation_id) const;
    std::string province_name_safe(std::uint16_t province_id) const;
    void format_participants(NewsArticle& art) const noexcept;
    bool is_player_nation(std::uint8_t nation_id) const noexcept { return nation_id == player_nation_id_; }

    static std::uint64_t hash_key(
        NewsSourceSubsystem source,
        NewsTopic topic,
        std::uint64_t a,
        std::uint64_t b,
        std::int64_t world_time) noexcept;

    const world::WorldMap* world_ = nullptr;
    simulation::SimulationManager* sim_ = nullptr;
    const economy::EconomySystem* econ_ = nullptr;
    const economy::WorldMarket* market_ = nullptr;
    const military::MilitarySystem* mil_ = nullptr;
    const ai::DiplomaticSystem* diplo_ = nullptr;
    const ai::IntelligenceSystem* intel_ = nullptr;
    const province::ProvinceManager* pm_ = nullptr;
    const politics::HistoricalPoliticsSystem* politics_ = nullptr;
    const victory::CoalitionVictorySystem* victory_ = nullptr;

    NewspaperConfig config_ = {};
    std::uint8_t player_nation_id_ = 0;
    bool initialized_ = false;

    std::uint32_t next_article_id_ = 1U;
    std::uint32_t next_edition_number_ = 1U;

    std::vector<NewsArticle> articles_;
    std::vector<NewspaperEdition> editions_;

    std::array<std::uint64_t, kMaxSeenDedupKeys> seen_keys_ = {};
    std::size_t seen_head_ = 0;
    std::size_t seen_count_ = 0;

    // Estado previo compacto para detectar caídas de capital e insolvencias fiscales sin repetir.
    std::array<std::uint16_t, 32> last_known_capital_ = {};
    std::array<std::uint8_t, 32> last_known_insolvency_ = {};
    bool campaign_end_reported_ = false;
    std::int32_t last_ranking_day_key_ = -1;

    NotificationPreferences notif_prefs_ = {};
    NewspaperDiagnostics diagnostics_ = {};
};

} // namespace engine::newspaper

#endif // ENGINE_NEWSPAPER_NEWSPAPER_SYSTEM_HPP
