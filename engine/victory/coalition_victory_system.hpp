#ifndef ENGINE_VICTORY_COALITION_VICTORY_SYSTEM_HPP
#define ENGINE_VICTORY_COALITION_VICTORY_SYSTEM_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "engine/ai/diplomacy_system.hpp"
#include "engine/ai/intelligence_system.hpp"
#include "engine/core/error.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/military/military_system.hpp"
#include "engine/politics/historical_politics_system.hpp"
#include "engine/province/province_manager.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/victory/victory_types.hpp"
#include "engine/world/world_types.hpp"

namespace engine::victory {

/// Sistema estratégico determinista de Coaliciones, Índice de Poder Nacional,
/// Puntos de Victoria, Clasificaciones, Condiciones de Victoria/Derrota e Historial.
///
/// Funciona mediante eventos discretos en SimulationManager (sin cálculos costosos por fotograma)
/// y exige equilibrio multipilar (territorio, capacidad militar, estabilidad, tiempo mínimo y
/// permanencia) para evitar victorias instantáneas por inflación de una sola variable.
class CoalitionVictorySystem final : public simulation::ISimulationSubsystem {
public:
    CoalitionVictorySystem() = default;

    std::uint16_t subsystem_id() const noexcept override { return kVictorySubsystemId; }
    const char* subsystem_name() const noexcept override { return "Coaliciones y Victoria"; }

    core::Error initialize(
        world::WorldMap& world,
        simulation::SimulationManager& sim,
        economy::EconomySystem& econ,
        military::MilitarySystem& mil,
        ai::DiplomaticSystem& diplo,
        ai::IntelligenceSystem* intel,
        province::ProvinceManager* pm,
        politics::HistoricalPoliticsSystem* politics,
        std::uint8_t player_nation_id,
        const CoalitionVictoryConfig& config = CoalitionVictoryConfig{}) noexcept;

    void reset() noexcept;

    void on_simulation_event(
        const simulation::SimulationEvent& event,
        const simulation::SimulationTick& tick) override;

    /// Ejecuta inmediatamente un ciclo completo de puntuación, clasificaciones y verificación de victoria.
    void run_scoring_cycle_now(simulation::WorldTime now) noexcept;

    // --- Gestión de coaliciones ---
    core::Error create_coalition(
        std::uint8_t founder_nation,
        const char* name_es,
        std::uint32_t* out_coalition_id = nullptr) noexcept;

    core::Error invite_to_coalition(
        std::uint32_t coalition_id,
        std::uint8_t inviter_nation,
        std::uint8_t invitee_nation,
        std::uint32_t* out_invitation_id = nullptr) noexcept;

    core::Error accept_invitation(
        std::uint32_t invitation_id,
        std::uint8_t actor_nation) noexcept;

    core::Error reject_invitation(
        std::uint32_t invitation_id,
        std::uint8_t actor_nation) noexcept;

    core::Error leave_coalition(
        std::uint8_t member_nation,
        const char* reason_es = nullptr) noexcept;

    core::Error expel_member(
        std::uint8_t leader_nation,
        std::uint8_t target_member,
        const char* reason_es = nullptr) noexcept;

    core::Error dissolve_coalition(
        std::uint32_t coalition_id,
        std::uint8_t actor_nation,
        const char* reason_es = nullptr) noexcept;

    core::Error set_coordinated_target(
        std::uint32_t coalition_id,
        std::uint8_t actor_nation,
        std::uint8_t target_nation,
        std::uint16_t target_province,
        bool mutual_defense,
        bool share_intel) noexcept;

    // --- Configuración y jugador ---
    const CoalitionVictoryConfig& config() const noexcept { return config_; }
    CoalitionVictoryConfig& mutable_config() noexcept { return config_; }
    void set_player_nation(std::uint8_t nation_id) noexcept { player_nation_id_ = nation_id; summary_.player_nation = nation_id; }
    std::uint8_t player_nation() const noexcept { return player_nation_id_; }

    // --- Consultas y clasificaciones ---
    bool is_initialized() const noexcept { return initialized_; }
    std::size_t nation_count() const noexcept { return nation_states_.size(); }
    const NationVictoryState* nation_state(std::uint8_t nation_id) const noexcept;

    const Coalition* find_coalition(std::uint32_t coalition_id) const noexcept;
    const Coalition* nation_coalition(std::uint8_t nation_id) const noexcept;
    std::vector<const Coalition*> active_coalitions() const;
    const std::vector<Coalition>& all_coalitions() const noexcept { return coalitions_; }
    std::vector<CoalitionInvitation> pending_invitations_for(std::uint8_t nation_id) const;
    const std::vector<CoalitionInvitation>& all_invitations() const noexcept { return invitations_; }

    const std::vector<NationRankingEntry>& national_ranking() const noexcept { return national_ranking_; }
    const std::vector<CoalitionRankingEntry>& coalition_ranking() const noexcept { return coalition_ranking_; }

    const CampaignSummary& campaign_summary() const noexcept { return summary_; }
    bool has_ended() const noexcept { return summary_.ended; }

    const std::vector<CampaignResultRecord>& result_history() const noexcept { return result_history_; }
    void clear_result_history() noexcept { result_history_.clear(); next_history_record_id_ = 1U; }

    const VictoryDiagnostics& diagnostics() const noexcept { return diagnostics_; }
    const char* last_status_message() const noexcept { return last_message_; }

    std::string build_summary_report_es() const;

    std::uint64_t compute_checksum() const noexcept;

    /// Serialización binaria determinista (`VIC1` esquema v1).
    bool export_binary(std::vector<std::uint8_t>& out) const noexcept;
    bool import_binary(const std::uint8_t* data, std::size_t size) noexcept;

private:
    Coalition* find_coalition_mut(std::uint32_t coalition_id) noexcept;
    std::size_t active_coalition_count() const noexcept;
    bool is_nation_alive(std::uint8_t nation_id) const noexcept;
    void recompute_power_indices(simulation::WorldTime now) noexcept;
    void refresh_coalition_aggregates_and_dissolutions(simulation::WorldTime now) noexcept;
    void rebuild_rankings() noexcept;
    void evaluate_campaign_outcome(simulation::WorldTime now) noexcept;
    void finalize_campaign(
        CampaignOutcome outcome,
        std::uint8_t winner_nation,
        std::uint32_t winner_coalition_id,
        const char* winner_label_es,
        const char* reason_es,
        simulation::WorldTime now) noexcept;
    void sync_coalition_diplomacy_on_join(Coalition& col, std::uint8_t new_member, simulation::WorldTime now) noexcept;
    void expire_old_invitations(simulation::WorldTime now) noexcept;
    void schedule_next_score_tick(simulation::WorldTime from_time) noexcept;
    void schedule_coalition_sync(simulation::WorldTime when) noexcept;
    void set_status_message(const char* fmt, ...) noexcept;

    world::WorldMap* world_ = nullptr;
    simulation::SimulationManager* sim_ = nullptr;
    economy::EconomySystem* econ_ = nullptr;
    military::MilitarySystem* mil_ = nullptr;
    ai::DiplomaticSystem* diplo_ = nullptr;
    ai::IntelligenceSystem* intel_ = nullptr;
    province::ProvinceManager* pm_ = nullptr;
    politics::HistoricalPoliticsSystem* politics_ = nullptr;

    CoalitionVictoryConfig config_ = {};
    std::uint8_t player_nation_id_ = 0;
    bool initialized_ = false;
    simulation::WorldTime start_time_ = 0;

    std::vector<NationVictoryState> nation_states_;
    std::vector<Coalition> coalitions_;
    std::vector<CoalitionInvitation> invitations_;
    std::vector<NationRankingEntry> national_ranking_;
    std::vector<CoalitionRankingEntry> coalition_ranking_;
    CampaignSummary summary_ = {};
    std::vector<CampaignResultRecord> result_history_;

    std::uint32_t next_coalition_id_ = 1U;
    std::uint32_t next_invitation_id_ = 1U;
    std::uint32_t next_history_record_id_ = 1U;
    simulation::EventId score_tick_event_id_ = simulation::kInvalidEventId;
    simulation::EventId sync_event_id_ = simulation::kInvalidEventId;
    VictoryDiagnostics diagnostics_ = {};
    char last_message_[144] = {};
};

} // namespace engine::victory

#endif // ENGINE_VICTORY_COALITION_VICTORY_SYSTEM_HPP
