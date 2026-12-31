#ifndef ENGINE_POLITICS_HISTORICAL_POLITICS_SYSTEM_HPP
#define ENGINE_POLITICS_HISTORICAL_POLITICS_SYSTEM_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "engine/ai/diplomacy_system.hpp"
#include "engine/core/error.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/military/military_system.hpp"
#include "engine/politics/historical_types.hpp"
#include "engine/province/province_manager.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/world/world_types.hpp"

namespace engine::politics {

/// Sistema determinista y offline de política histórica (1908–1914), estatus políticos
/// con efectos mecánicos reales (Imperio, Monarquía, República, Colonia, Protectorado,
/// Territorio autónomo, Vasallo y Territorio ocupado), relaciones metrópoli–dependiente
/// (tributos, autonomía, obligaciones militares y movimientos independentistas) y
/// acontecimientos históricos documentados e hipotéticos con ramificación real.
///
/// No ejecuta scripts externos ni realiza llamadas de red durante la partida.
class HistoricalPoliticsSystem final : public simulation::ISimulationSubsystem {
public:
    HistoricalPoliticsSystem() = default;

    std::uint16_t subsystem_id() const noexcept override { return kHistoricalSubsystemId; }
    const char* subsystem_name() const noexcept override { return "Política Histórica 1908-1914"; }

    core::Error initialize(
        world::WorldMap& world,
        simulation::SimulationManager& sim,
        economy::EconomySystem& econ,
        military::MilitarySystem& mil,
        ai::DiplomaticSystem& diplo,
        province::ProvinceManager* pm,
        std::uint8_t player_nation_id,
        bool is_real_world_1908) noexcept;

    void set_player_nation(std::uint8_t nation_id) noexcept { player_nation_id_ = nation_id; }
    std::uint8_t player_nation() const noexcept { return player_nation_id_; }

    /// Aplica estatus históricos de enero de 1908, metrópolis, tributos, autonomía y obligaciones.
    bool apply_1908_initial_politics() noexcept;

    void reset() noexcept;

    void on_simulation_event(
        const simulation::SimulationEvent& event,
        const simulation::SimulationTick& tick) override;

    /// Ejecuta un ciclo diario determinista: estatus políticos, tributos, autonomía,
    /// agitación independentista, obligaciones militares y evaluación de eventos.
    void run_daily_cycle_now(simulation::WorldTime now) noexcept;

    /// Evalúa y dispara eventos históricos/hipotéticos cuya fecha y condiciones se cumplan.
    void evaluate_events_now(simulation::WorldTime now) noexcept;

    /// Resuelve un evento pendiente con la opción elegida (por jugador o IA).
    bool resolve_pending_event(
        HistoricalEventId event_id,
        std::uint8_t choice_index,
        bool by_player) noexcept;

    // --- Acciones directas de metrópoli y gestión de estatus ---
    bool set_nation_political_status(
        std::uint8_t nation_id,
        ai::PoliticalStatus1908 status,
        std::uint8_t suzerain_nation,
        const char* reason_es = nullptr) noexcept;

    bool adjust_autonomy(std::uint8_t suzerain, std::uint8_t dependent, std::int32_t delta_pct) noexcept;
    bool adjust_tribute(std::uint8_t suzerain, std::uint8_t dependent, std::int32_t delta_pct) noexcept;
    bool grant_independence(std::uint8_t suzerain, std::uint8_t dependent, const char* reason_es = nullptr) noexcept;
    bool suppress_unrest(std::uint8_t suzerain, std::uint8_t dependent) noexcept;

    /// Permite a pruebas reproducibles forzar agitación o tensión europea dentro de rango válido.
    bool set_unrest_for_test(std::uint8_t nation_id, std::int32_t unrest_pct) noexcept;
    void set_european_tension_for_test(std::int32_t tension) noexcept;
    bool force_trigger_event_for_test(HistoricalEventId id, simulation::WorldTime now) noexcept;

    // --- Consultas ---
    bool is_initialized() const noexcept { return initialized_; }
    bool is_real_world_1908() const noexcept { return is_real_world_1908_; }
    std::size_t nation_count() const noexcept { return nation_count_; }
    const NationPoliticsState& nation_politics(std::uint8_t nation_id) const noexcept;
    std::vector<std::uint8_t> dependents_of(std::uint8_t suzerain_id) const;

    std::int32_t european_tension() const noexcept { return diagnostics_.european_tension; }
    const HistoricalPoliticsDiagnostics& diagnostics() const noexcept { return diagnostics_; }

    /// Catálogo estático compilado offline de eventos históricos e hipotéticos.
    static std::size_t catalog_size() noexcept;
    static const HistoricalEventDef* catalog_at(std::size_t index) noexcept;
    static const HistoricalEventDef* find_event_def(HistoricalEventId id) noexcept;

    const std::vector<PendingHistoricalEvent>& pending_events() const noexcept { return pending_; }
    const PendingHistoricalEvent* active_pending_event() const noexcept;
    std::size_t pending_event_count() const noexcept;

    bool has_event_fired(HistoricalEventId id) const noexcept;
    std::uint8_t event_outcome_choice(HistoricalEventId id) const noexcept;

    const HistoricalLogRecord* recent_log(std::size_t reverse_index) const noexcept;
    std::size_t log_count() const noexcept { return log_count_; }

    std::uint64_t compute_checksum() const noexcept;

    /// Serialización binaria determinista (`HIS1` esquema v1).
    bool export_binary(std::vector<std::uint8_t>& out) const noexcept;
    bool import_binary(const std::uint8_t* data, std::size_t size) noexcept;

private:
    std::int32_t find_nation(const char* fragment) const noexcept;
    void schedule_next_daily(simulation::WorldTime from_time);
    void apply_status_modifiers_to_economy(std::uint8_t nation_id) noexcept;
    void sync_political_meta_to_diplomacy(std::uint8_t nation_id) noexcept;
    void process_tributes_and_unrest(simulation::WorldTime now) noexcept;
    void process_military_obligations(simulation::WorldTime now) noexcept;
    void trigger_event(
        HistoricalEventId id,
        std::uint8_t focus_nation,
        std::uint8_t secondary_nation,
        simulation::WorldTime now,
        const char* dyn_title = nullptr,
        const char* dyn_summary = nullptr) noexcept;
    std::uint8_t choose_ai_option(HistoricalEventId id, std::uint8_t focus_nation) const noexcept;
    void apply_event_effects(
        HistoricalEventId id,
        std::uint8_t choice,
        std::uint8_t focus_nation,
        std::uint8_t secondary_nation,
        simulation::WorldTime now,
        std::string& out_effect_summary) noexcept;
    void append_log(
        HistoricalEventId id,
        EventOrigin origin,
        simulation::WorldTime now,
        std::uint8_t focus_nation,
        std::uint8_t choice,
        bool by_player,
        const char* title,
        const char* source_short,
        const std::string& effect_summary) noexcept;

    void mark_event_fired(HistoricalEventId id, std::uint8_t choice = 0xFFU) noexcept;
    void transfer_money_safe(std::uint8_t from, std::uint8_t to, std::int64_t amount, simulation::WorldTime now) noexcept;

    world::WorldMap* world_ = nullptr;
    simulation::SimulationManager* sim_ = nullptr;
    economy::EconomySystem* econ_ = nullptr;
    military::MilitarySystem* mil_ = nullptr;
    ai::DiplomaticSystem* diplo_ = nullptr;
    province::ProvinceManager* pm_ = nullptr;

    bool initialized_ = false;
    bool is_real_world_1908_ = false;
    std::uint8_t player_nation_id_ = 0;
    std::size_t nation_count_ = 0;
    std::int32_t day_counter_ = 0;

    std::array<NationPoliticsState, kMaxPoliticalNations> states_ = {};
    std::array<std::int32_t, kMaxPoliticalNations> base_tax_applied_ = {};
    std::array<bool, kMaxPoliticalNations> was_at_war_prev_ = {};

    // Registro compacto de eventos disparados (ID <= 255) y opción elegida.
    std::array<std::uint8_t, 256> fired_mask_ = {};
    std::array<std::uint8_t, 256> outcome_choice_ = {};

    std::vector<PendingHistoricalEvent> pending_;
    std::array<HistoricalLogRecord, kMaxHistoricalLogEntries> log_ = {};
    std::size_t log_head_ = 0;
    std::size_t log_count_ = 0;

    HistoricalPoliticsDiagnostics diagnostics_{};
};

} // namespace engine::politics

#endif // ENGINE_POLITICS_HISTORICAL_POLITICS_SYSTEM_HPP
