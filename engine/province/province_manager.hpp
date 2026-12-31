#ifndef ENGINE_PROVINCE_PROVINCE_MANAGER_HPP
#define ENGINE_PROVINCE_PROVINCE_MANAGER_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "engine/ai/diplomacy_system.hpp"
#include "engine/ai/intelligence_system.hpp"
#include "engine/core/error.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/geo/geo_scale.hpp"
#include "engine/geo/geo_types.hpp"
#include "engine/geo/scenario_save.hpp"
#include "engine/military/military_system.hpp"
#include "engine/province/province_types.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/world/world_types.hpp"

namespace engine::province {

/// Gestor provincial integrado con SimulationManager, EconomySystem, MilitarySystem,
/// DiplomaticSystem e IntelligenceSystem. Controla edificios por parcela, colas de obra,
/// moral provincial diaria, capital nacional, distancia administrativa y guardado/carga.
class ProvinceManager final : public simulation::ISimulationSubsystem {
public:
    ProvinceManager() = default;

    std::uint16_t subsystem_id() const noexcept override { return kProvinceSubsystemId; }
    const char* subsystem_name() const noexcept override { return "Gestión Provincial"; }

    core::Error initialize(
        world::WorldMap& world,
        simulation::SimulationManager& sim,
        economy::EconomySystem& econ,
        military::MilitarySystem& mil,
        ai::DiplomaticSystem* diplo = nullptr,
        ai::IntelligenceSystem* intel = nullptr,
        const geo::RealMapContext* real_ctx = nullptr,
        const ProvinceConfig& config = ProvinceConfig{},
        const geo::RealScenarioPeriod* real_period = nullptr) noexcept;

    void reset() noexcept;

    void on_simulation_event(
        const simulation::SimulationEvent& event,
        const simulation::SimulationTick& tick) override;

    // --- Consultas de solo lectura y escala geográfica unificada ---
    const ProvinceConfig& config() const noexcept { return config_; }
    ProvinceConfig& mutable_config() noexcept { return config_; }
    void set_geo_scale(const geo::GeoScaleEngine& scale) noexcept;
    const geo::GeoScaleEngine& geo_scale() const noexcept { return geo_scale_; }
    double province_capital_distance_km(std::uint16_t province_id) const noexcept;
    double evaluate_revolt_chance_pct(std::uint16_t province_id, double garrison_defense_strength) const noexcept;
    const ProvinceDiagnostics& diagnostics() const noexcept { return diagnostics_; }
    std::size_t province_count() const noexcept { return provinces_.size(); }
    const ProvinceState* province_state(std::uint16_t province_id) const noexcept;
    const ProvinceBuildingSlot* find_parcel(std::uint16_t province_id, std::uint8_t parcel_index) const noexcept;
    const ProvinceBuildingSlot* find_building_by_type(std::uint16_t province_id, BuildingType type) const noexcept;
    std::uint8_t building_level(std::uint16_t province_id, BuildingType type) const noexcept;
    std::uint8_t installed_building_level(std::uint16_t province_id, BuildingType type) const noexcept;
    bool is_building_active(std::uint16_t province_id, BuildingType type) const noexcept;
    std::int32_t operational_building_count(std::uint16_t province_id) const noexcept;
    std::int32_t inactive_building_count(std::uint16_t province_id) const noexcept;
    std::int32_t damaged_or_destroyed_count(std::uint16_t province_id) const noexcept;
    bool has_active_construction(std::uint16_t province_id) const noexcept;
    std::size_t total_pending_constructions(std::uint16_t province_id) const noexcept;

    /// Devuelve la capital actual de una nación (o kNoProvince si no tiene provincias).
    std::uint16_t nation_capital(std::uint8_t nation_id) const noexcept;
    bool is_province_capital(std::uint16_t province_id) const noexcept;

    /// Calcula si un tipo de edificio se puede construir/colocar en la parcela indicada.
    bool can_build_in_parcel(
        std::uint8_t nation_id,
        std::uint16_t province_id,
        std::uint8_t parcel_index,
        BuildingType type,
        std::string* out_reason_es = nullptr) const noexcept;

    /// Calcula coste real del siguiente nivel (o reparación si is_repair == true).
    std::array<std::int64_t, economy::kResourceCount> calculate_build_cost(
        BuildingType type,
        std::uint8_t next_level) const noexcept;
    std::array<std::int64_t, economy::kResourceCount> calculate_repair_cost(
        const ProvinceBuildingSlot& slot) const noexcept;
    std::int64_t calculate_build_duration_seconds(
        BuildingType type,
        std::uint8_t next_level,
        std::uint16_t province_id) const noexcept;
    std::array<std::int64_t, economy::kResourceCount> slot_daily_upkeep(
        const ProvinceBuildingSlot& slot) const noexcept;
    BuildingMaintenanceReport calculate_maintenance_savings(
        std::uint8_t nation_id,
        std::uint16_t province_id = world::kNoProvince) const noexcept;
    bool has_unnecessary_building_warning(
        std::uint8_t nation_id,
        std::uint16_t province_id,
        std::uint8_t parcel_index,
        BuildingType type,
        std::string* out_reason_es = nullptr) const noexcept;

    // --- Acciones de construcción y gestión ---
    core::Error start_building(
        std::uint8_t nation_id,
        std::uint16_t province_id,
        std::uint8_t parcel_index,
        BuildingType type,
        std::string* out_reason_es = nullptr) noexcept;

    core::Error upgrade_building(
        std::uint8_t nation_id,
        std::uint16_t province_id,
        std::uint8_t parcel_index,
        std::string* out_reason_es = nullptr) noexcept;

    core::Error repair_building(
        std::uint8_t nation_id,
        std::uint16_t province_id,
        std::uint8_t parcel_index,
        std::string* out_reason_es = nullptr) noexcept;

    core::Error cancel_construction(
        std::uint8_t nation_id,
        std::uint16_t province_id,
        std::uint8_t parcel_index,
        std::uint32_t queue_id = 0,
        std::string* out_reason_es = nullptr) noexcept;

    core::Error demolish_building(
        std::uint8_t nation_id,
        std::uint16_t province_id,
        std::uint8_t parcel_index,
        std::string* out_reason_es = nullptr) noexcept;

    /// Enciende o apaga individualmente un edificio (apagado = 0 beneficios y 0 mantenimiento).
    core::Error set_building_enabled(
        std::uint8_t nation_id,
        std::uint16_t province_id,
        std::uint8_t parcel_index,
        bool enabled,
        std::string* out_reason_es = nullptr) noexcept;

    /// Suspende temporalmente un edificio (conserva nivel/integridad, 0 mantenimiento y 0 efectos).
    core::Error suspend_building(
        std::uint8_t nation_id,
        std::uint16_t province_id,
        std::uint8_t parcel_index,
        const char* reason_es = nullptr,
        std::string* out_reason_es = nullptr) noexcept;

    /// Reconstruye un edificio destruido conservando su historial de incidentes.
    core::Error rebuild_destroyed_building(
        std::uint8_t nation_id,
        std::uint16_t province_id,
        std::uint8_t parcel_index,
        std::string* out_reason_es = nullptr) noexcept;

    /// Reactiva edificios suspendidos cuya manutención diaria pueda cubrirse con reservas actuales.
    std::int32_t reactivate_suspended_buildings(std::uint8_t nation_id) noexcept;

    /// Suspende temporalmente edificios no esenciales con déficit crónico de recursos de mantenimiento.
    std::int32_t suspend_unaffordable_buildings(std::uint8_t nation_id) noexcept;

    /// Traslada la capital nacional a una provincia propia (coste simbólico y recálculo inmediato).
    core::Error move_capital(
        std::uint8_t nation_id,
        std::uint16_t target_province_id,
        std::string* out_reason_es = nullptr) noexcept;

    // --- Integración directa con Milicia, Economía, Inteligencia y Tiempo ---
    bool can_recruit_unit_in_province(
        std::uint8_t nation_id,
        std::uint16_t province_id,
        military::UnitType type,
        std::int64_t base_time_seconds,
        std::int64_t& out_effective_time_seconds,
        const char** out_reason_es = nullptr) const noexcept;

    std::int32_t fortress_damage_reduction_pct(std::uint16_t province_id) const noexcept;
    std::int32_t fortress_concealment_level(std::uint16_t province_id) const noexcept;

    /// Modificador combinado (%) de producción territorial (geografía * moral * fábrica * ferrocarril).
    std::int32_t compute_province_production_modifier_pct(std::uint16_t province_id) const noexcept;
    std::int32_t compute_province_tax_modifier_pct(std::uint16_t province_id) const noexcept;

    /// Sincroniza mantenimiento diario de edificios, modificadores económicos e infraestructura militar.
    void sync_all_province_effects() noexcept;
    void sync_infrastructure_from_military(std::uint16_t province_id) noexcept;
    void on_military_infra_complete(
        std::uint16_t province_id,
        military::InfrastructureType kind,
        simulation::WorldTime now) noexcept;
    void recompute_capital_distances() noexcept;

    /// Reevaluación inmediata de moral (útil tras pruebas deterministas o cambios importantes).
    void run_morale_cycle_now(simulation::WorldTime now) noexcept;

    /// Notificación de captura de provincia (actualiza moral, daña/limpia obras y reubica capital si cae).
    void on_province_captured(
        std::uint16_t province_id,
        std::uint8_t old_owner,
        std::uint8_t new_owner,
        simulation::WorldTime now) noexcept;

    /// Aplica daño colateral de combate o bombardeo sobre fortaleza/instalaciones (puede destruirlas).
    void on_province_battle_damage(
        std::uint16_t province_id,
        std::int32_t battle_damage,
        simulation::WorldTime now) noexcept;

    /// Aplica daño real de sabotaje de inteligencia sobre un edificio provincial operativo.
    bool on_province_sabotage(
        std::uint16_t province_id,
        std::uint8_t actor_nation,
        std::uint8_t target_nation,
        simulation::WorldTime now) noexcept;

    /// Sabotaje dirigido de red de espías (económico o militar) sobre edificios operativos.
    bool on_province_sabotage_targeted(
        std::uint16_t province_id,
        std::uint8_t actor_nation,
        std::uint8_t target_nation,
        bool is_military,
        simulation::WorldTime now) noexcept;

    /// Ajuste moderado de moral por sabotaje persistente o recuperación al expirar.
    bool adjust_province_morale_sabotage(
        std::uint16_t province_id,
        std::int32_t delta) noexcept;

    /// Consulta el estado actual de obra y cola de construcción para misiones de vigilancia.
    bool query_construction_intel(
        std::uint16_t province_id,
        std::int32_t& out_active_type,
        std::int32_t& out_target_level,
        std::int32_t& out_progress_pct,
        std::int32_t& out_queue_count) const noexcept;

    // --- Guardado y carga (formato IFSAV001 v2) ---
    void export_save_state(geo::ScenarioSaveData& out_data) const noexcept;
    core::Error import_save_state(const geo::ScenarioSaveData& data) noexcept;

    // --- Guardado binario exacto (IFSAV001 v3, preserva IDs de eventos y tokens) ---
    bool export_binary(std::vector<std::uint8_t>& out) const noexcept;
    bool import_binary(const std::uint8_t* data, std::size_t size) noexcept;

    // --- Registro reciente de sucesos e incidentes de edificios ---
    const ProvinceEventRecord* recent_event(std::size_t reverse_index) const noexcept;
    std::size_t event_log_count() const noexcept { return log_count_; }
    const BuildingIncidentRecord* recent_incident(std::size_t reverse_index) const noexcept;
    std::size_t incident_log_count() const noexcept { return incident_count_; }
    const char* last_status_message() const noexcept { return last_message_; }

    /// Permite pruebas unitarias de ajuste controlado de moral sin saltar validación.
    bool set_province_morale_for_test(std::uint16_t province_id, std::int32_t new_morale) noexcept;

    /// Coloca un edificio operativo inicial (para configuración de escenario 1908),
    /// respetando parcela canónica, nivel máximo y requisito costero para puertos.
    bool seed_building_direct(
        std::uint16_t province_id,
        BuildingType type,
        std::uint8_t level) noexcept;

    /// Ajusta la moral inicial de una provincia dentro de [10, 100] al preparar el escenario.
    bool adjust_province_morale_direct(
        std::uint16_t province_id,
        std::int32_t delta) noexcept;

private:
    void initialize_capitals(const geo::RealMapContext* real_ctx, const geo::RealScenarioPeriod* real_period) noexcept;
    void ensure_valid_capital_for_nation(std::uint8_t nation_id, bool relocate_if_missing) noexcept;
    std::int32_t count_active_wars(std::uint8_t nation_id) const noexcept;
    std::int32_t garrison_power_in_province(std::uint16_t province_id, std::uint8_t owner) const noexcept;
    MoraleBreakdown evaluate_target_morale(std::uint16_t province_id) const noexcept;
    void schedule_next_morale_cycle(simulation::WorldTime from_time) noexcept;
    void schedule_next_hourly_morale(simulation::WorldTime from_time) noexcept;
    void apply_hourly_morale_tick(simulation::WorldTime now) noexcept;
    void handle_build_complete(const simulation::SimulationEvent& ev, simulation::WorldTime now) noexcept;
    void promote_construction_queue(std::uint16_t province_id, simulation::WorldTime now) noexcept;
    void refund_fraction(
        std::uint8_t nation_id,
        const std::array<std::int64_t, economy::kResourceCount>& paid,
        std::int32_t pct,
        simulation::WorldTime now) noexcept;
    void trigger_revolt_if_needed(ProvinceState& ps, simulation::WorldTime now) noexcept;
    void cancel_slot_event(ProvinceBuildingSlot& slot) noexcept;
    void record_event(
        simulation::WorldTime now,
        std::uint16_t province_id,
        std::uint8_t nation_id,
        bool is_warning,
        const char* fmt,
        ...) noexcept;
    void record_incident(
        simulation::WorldTime now,
        std::uint16_t province_id,
        std::uint8_t parcel_index,
        BuildingType type,
        BuildingIncidentKind kind,
        std::int32_t integrity_after_pct,
        const char* reason_es) noexcept;
    void set_status_message(const char* fmt, ...) noexcept;

    world::WorldMap* world_ = nullptr;
    simulation::SimulationManager* sim_ = nullptr;
    economy::EconomySystem* econ_ = nullptr;
    military::MilitarySystem* mil_ = nullptr;
    ai::DiplomaticSystem* diplo_ = nullptr;
    ai::IntelligenceSystem* intel_ = nullptr;

    ProvinceConfig config_ = {};
    geo::GeoScaleEngine geo_scale_ = {};
    ProvinceDiagnostics diagnostics_ = {};
    std::vector<ProvinceState> provinces_;
    std::vector<double> capital_distance_km_;
    std::vector<std::uint16_t> nation_capitals_;
    std::vector<std::int32_t> base_geo_modifier_pct_;

    std::vector<std::int32_t> morale_hourly_rem_;
    std::uint32_t next_queue_id_ = 1U;
    std::int64_t next_event_token_ = 1LL;
    std::uint64_t next_morale_cycle_ = 1ULL;
    std::uint64_t next_morale_hour_ = 1ULL;
    std::uint32_t morale_hourly_ticks_in_cycle_ = 0U;

    std::array<ProvinceEventRecord, kMoraleEventLogCapacity> log_ = {};
    std::size_t log_head_ = 0;
    std::size_t log_count_ = 0;

    std::array<BuildingIncidentRecord, kBuildingIncidentLogCapacity> incidents_ = {};
    std::size_t incident_head_ = 0;
    std::size_t incident_count_ = 0;

    char last_message_[128] = {};
};

} // namespace engine::province

#endif // ENGINE_PROVINCE_PROVINCE_MANAGER_HPP
