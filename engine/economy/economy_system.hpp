#ifndef ENGINE_ECONOMY_ECONOMY_SYSTEM_HPP
#define ENGINE_ECONOMY_ECONOMY_SYSTEM_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "engine/core/error.hpp"
#include "engine/economy/economy_types.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/world/world_types.hpp"

namespace engine::economy {

/// Sistema económico determinista basado en eventos discretos e integrado con
/// SimulationManager. Gestiona 8 recursos independientes (Grano, Pesca, Madera,
/// Hierro, Carbón, Petróleo, Gas, Dinero), sliders reales de sustitución, presupuesto
/// fiscal, previsiones, insolvencia, corrupción por sobreexpansión y recuperación.
class EconomySystem final : public simulation::ISimulationSubsystem {
public:
    EconomySystem() = default;

    std::uint16_t subsystem_id() const noexcept override { return kEconomySubsystemId; }
    const char* subsystem_name() const noexcept override {
        return localization::tr(localization::StringId::LabelEconomy);
    }

    /// Inicializa la economía nacional y provincial a partir de datos geográficos
    /// procedurales y programa el primer ciclo económico periódico.
    core::Error initialize(
        const world::WorldMap& world,
        simulation::SimulationManager& sim,
        const EconomyConfig& config = EconomyConfig{});

    /// Variante para escenarios reales con asignaciones productivas derivadas
    /// desde datos geográficos verificados.
    core::Error initialize_with_provinces(
        const world::WorldMap& world,
        simulation::SimulationManager& sim,
        const EconomyConfig& config,
        const std::vector<ProvinceEconomy>& province_overrides);

    void reset() noexcept;

    void on_simulation_event(
        const simulation::SimulationEvent& event,
        const simulation::SimulationTick& tick) override;

    // --- Consultas de solo lectura ---
    std::size_t nation_count() const noexcept { return nations_.size(); }
    const NationalEconomy* nation_economy(std::uint8_t nation_id) const noexcept;
    const ProvinceEconomy* province_economy(std::uint16_t province_id) const noexcept;
    const EconomyConfig& config() const noexcept { return config_; }
    const EconomyDiagnostics& diagnostics() const noexcept { return diagnostics_; }

    const EconomicTransaction* recent_transaction(std::size_t reverse_index) const noexcept;
    std::size_t transaction_log_count() const noexcept { return tx_count_; }

    const ShortageWarning* recent_shortage(std::size_t reverse_index) const noexcept;
    std::size_t shortage_log_count() const noexcept { return shortage_count_; }

    /// Recalcula producción, consumo (aplicando sliders), presupuesto, corrupción,
    /// consecuencias de escasez y previsiones fiscales para todas las naciones.
    void recalculate_national_aggregates() noexcept;

    /// Tasa neta aproximada por hora (entera, truncada hacia cero) para UI/diagnóstico.
    std::int64_t hourly_net_rate(std::uint8_t nation_id, ResourceId resource) const noexcept;
    /// Indica si el flujo horario progresivo está activo para el ciclo configurado.
    bool hourly_flows_active() const noexcept;

    // --- Modificadores y sliders reales ---
    bool set_province_modifier_pct(std::uint16_t province_id, std::int32_t modifier_pct) noexcept;
    bool set_province_tax_modifier_pct(std::uint16_t province_id, std::int32_t tax_modifier_pct) noexcept;
    bool set_nation_stock_safe(std::uint8_t nation_id, ResourceId resource, std::int64_t new_stock) noexcept;

    /// Ajusta la distribución del consumo alimentario base entre Grano (0..100 %) y Pesca (100 - Grano).
    bool set_food_consumption_slider(std::uint8_t nation_id, std::int32_t grain_share_pct) noexcept;

    /// Ajusta la distribución del consumo energético base entre Carbón, Petróleo y Gas (suma exacta 100 %).
    bool set_energy_consumption_sliders(
        std::uint8_t nation_id,
        std::int32_t coal_share_pct,
        std::int32_t oil_share_pct) noexcept;

    /// Ajusta el tipo impositivo nacional (50..150 %).
    bool set_tax_rate_pct(std::uint8_t nation_id, std::int32_t tax_rate_pct) noexcept;

    /// Ajusta el racionamiento civil de alimentos/energía (50..125 %).
    bool set_rationing_pct(std::uint8_t nation_id, std::int32_t rationing_pct) noexcept;

    /// Establece corrupción adicional externa (%) (p. ej. lejanía media a capital).
    bool set_nation_extra_corruption_pct(std::uint8_t nation_id, std::int32_t extra_pct) noexcept;

    // --- Capacidad Industrial (CI) y reservas dinámicas (modelo Darkest Hour) ---
    bool set_nation_industrial_base(
        std::uint8_t nation_id,
        std::int32_t factory_levels,
        std::int32_t active_construction_count,
        std::int64_t committed_construction_money) noexcept;

    bool set_nation_military_load(
        std::uint8_t nation_id,
        std::int32_t active_unit_order_count,
        std::int32_t damaged_army_hp_missing,
        std::int32_t upgrade_backlog_units,
        bool at_war) noexcept;

    bool set_ic_slider(std::uint8_t nation_id, IcCategory cat, std::int32_t pct) noexcept;
    bool set_ic_slider_locked(std::uint8_t nation_id, IcCategory cat, bool locked) noexcept;
    bool set_ic_auto_manage(std::uint8_t nation_id, bool enabled) noexcept;
    bool set_ic_priorities(std::uint8_t nation_id, bool prioritize_cg, bool prioritize_reinf) noexcept;
    bool set_nation_reserve_days(
        std::uint8_t nation_id,
        std::int32_t critical_days,
        std::int32_t desired_days,
        std::int32_t max_days) noexcept;
    bool set_nation_flagged_buildings(std::uint8_t nation_id, std::uint32_t count) noexcept;

    // --- Gastos, reembolsos y transferencias ---
    bool can_afford(
        std::uint8_t nation_id,
        const std::array<std::int64_t, kResourceCount>& cost) const noexcept;

    bool spend_resources(
        std::uint8_t nation_id,
        const std::array<std::int64_t, kResourceCount>& cost,
        simulation::WorldTime world_time,
        simulation::EventId event_id = simulation::kInvalidEventId,
        TransactionKind kind = TransactionKind::MilitaryPurchase) noexcept;

    bool refund_resources(
        std::uint8_t nation_id,
        const std::array<std::int64_t, kResourceCount>& amount,
        simulation::WorldTime world_time,
        TransactionKind kind = TransactionKind::Income) noexcept;

    bool set_military_upkeep(
        std::uint8_t nation_id,
        const std::array<std::int64_t, kResourceCount>& upkeep) noexcept;

    bool set_building_upkeep(
        std::uint8_t nation_id,
        const std::array<std::int64_t, kResourceCount>& upkeep) noexcept;

    void transfer_nation_share_on_capital_fall(
        std::uint8_t loser_nation_id,
        std::uint8_t winner_nation_id,
        std::int32_t share_pct,
        simulation::WorldTime world_time = 0) noexcept;

    bool transfer_province_owner(
        std::uint16_t province_id,
        std::uint8_t new_nation_id,
        simulation::WorldTime world_time = 0) noexcept;

    /// Checksum FNV-1a de 64 bits del estado económico completo.
    std::uint64_t compute_checksum() const noexcept;

    /// Serialización binaria completa (`ECO1` esquema v4 con migración desde v2/v3).
    bool export_binary(std::vector<std::uint8_t>& out) const noexcept;
    bool import_binary(const std::uint8_t* data, std::size_t size) noexcept;

private:
    ResourceId assign_primary_resource(
        const world::WorldMap& world,
        const world::Province& province,
        std::uint64_t mean_area) const noexcept;

    void auto_distribute_ic(NationalEconomy& nat) noexcept;
    void normalize_ic_sliders(IcAllocationSliders& s) const noexcept;
    void update_nation_penalties_and_forecast(NationalEconomy& nat) noexcept;
    bool is_duplicate_event(simulation::EventId event_id, std::uint64_t cycle_id) const noexcept;
    void mark_event_processed(simulation::EventId event_id, std::uint64_t cycle_id) noexcept;
    void schedule_next_cycle(simulation::WorldTime from_time);
    void schedule_next_hourly(simulation::WorldTime from_time);
    void apply_hourly_flow(simulation::EventId event_id, std::uint64_t hour_id, simulation::WorldTime world_time);
    void apply_cycle(simulation::EventId event_id, std::uint64_t cycle_id, simulation::WorldTime world_time);

    void record_transaction(
        simulation::EventId event_id,
        simulation::WorldTime world_time,
        std::uint8_t nation_id,
        ResourceId resource,
        std::int64_t delta,
        std::int64_t resulting_stock,
        TransactionKind kind,
        bool error_flag) noexcept;

    void record_shortage(
        std::uint64_t cycle_number,
        simulation::WorldTime world_time,
        std::uint8_t nation_id,
        ResourceId resource,
        std::int64_t deficit) noexcept;

    std::int64_t safe_add_stock(
        std::int64_t base,
        std::int64_t delta,
        bool& out_overflow,
        bool& out_underflow,
        std::int64_t& out_deficit) const noexcept;

    EconomyConfig config_ = {};
    simulation::SimulationManager* sim_ = nullptr;
    std::vector<NationalEconomy> nations_;
    std::vector<ProvinceEconomy> provinces_;

    std::array<simulation::EventId, kRecentEventIdGuardCapacity> seen_event_ids_ = {};
    std::size_t seen_head_ = 0;
    std::size_t seen_count_ = 0;
    std::uint64_t last_applied_cycle_ = 0;
    std::uint64_t next_cycle_number_ = 1;
    std::uint64_t next_tx_id_ = 1;

    std::array<EconomicTransaction, kTransactionLogCapacity> tx_log_ = {};
    std::size_t tx_head_ = 0;
    std::size_t tx_count_ = 0;

    std::array<ShortageWarning, kShortageLogCapacity> shortage_log_ = {};
    std::size_t shortage_head_ = 0;
    std::size_t shortage_count_ = 0;

    EconomyDiagnostics diagnostics_ = {};

    /// Estado interno de acumulación horaria exacta (por nación y recurso).
    struct HourlyAccum {
        std::array<std::int64_t, kResourceCount> prod_rem = {};
        std::array<std::int64_t, kResourceCount> cons_rem = {};
        std::array<std::int64_t, kResourceCount> prod_applied_cycle = {};
        std::array<std::int64_t, kResourceCount> cons_applied_cycle = {};
        std::array<std::int64_t, kResourceCount> deficit_cycle = {};
        std::array<bool, kResourceCount> overflow_cycle = {};
        std::uint32_t ticks_in_cycle = 0;
    };
    std::vector<HourlyAccum> hourly_accum_;
    std::uint64_t next_hour_number_ = 1;
    std::uint64_t last_applied_hour_ = 0;
};

} // namespace engine::economy

#endif // ENGINE_ECONOMY_ECONOMY_SYSTEM_HPP
