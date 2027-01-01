#include "engine/province/province_manager.hpp"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <queue>

#include "engine/logging/logger.hpp"
#include "engine/persistence/binary_codec.hpp"

namespace engine::province {

namespace {

std::int32_t clamp_i32(std::int32_t v, std::int32_t lo, std::int32_t hi) noexcept {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

bool recruit_rule_trampoline(
    void* ctx,
    std::uint8_t nation_id,
    std::uint16_t province_id,
    military::UnitType type,
    std::int64_t base_time_seconds,
    std::int64_t& out_effective_time_seconds,
    const char** out_reason_es) noexcept {
    auto* pm = static_cast<ProvinceManager*>(ctx);
    if (pm == nullptr) {
        out_effective_time_seconds = base_time_seconds;
        return true;
    }
    return pm->can_recruit_unit_in_province(
        nation_id, province_id, type, base_time_seconds, out_effective_time_seconds, out_reason_es);
}

std::int32_t fortress_def_trampoline(void* ctx, std::uint16_t province_id) noexcept {
    auto* pm = static_cast<ProvinceManager*>(ctx);
    return (pm != nullptr) ? pm->fortress_damage_reduction_pct(province_id) : 0;
}

std::int32_t fortress_conceal_trampoline(void* ctx, std::uint16_t province_id) noexcept {
    auto* pm = static_cast<ProvinceManager*>(ctx);
    return (pm != nullptr) ? pm->fortress_concealment_level(province_id) : 0;
}

void province_damage_trampoline(
    void* ctx,
    std::uint16_t province_id,
    std::int32_t damage,
    simulation::WorldTime now) noexcept {
    auto* pm = static_cast<ProvinceManager*>(ctx);
    if (pm != nullptr) {
        pm->on_province_battle_damage(province_id, damage, now);
    }
}

void province_capture_trampoline(
    void* ctx,
    std::uint16_t province_id,
    std::uint8_t prev_owner,
    std::uint8_t new_owner,
    simulation::WorldTime now) noexcept {
    auto* pm = static_cast<ProvinceManager*>(ctx);
    if (pm != nullptr) {
        pm->on_province_captured(province_id, prev_owner, new_owner, now);
    }
}

bool railroad_active_trampoline(void* ctx, std::uint16_t province_id) noexcept {
    auto* pm = static_cast<ProvinceManager*>(ctx);
    return (pm == nullptr) ? true : pm->is_building_active(province_id, BuildingType::Railroad);
}

bool harbor_active_trampoline(void* ctx, std::uint16_t province_id) noexcept {
    auto* pm = static_cast<ProvinceManager*>(ctx);
    return (pm == nullptr) ? true : pm->is_building_active(province_id, BuildingType::Harbor);
}

void infra_complete_trampoline(
    void* ctx,
    std::uint16_t province_id,
    military::InfrastructureType kind,
    simulation::WorldTime now) noexcept {
    auto* pm = static_cast<ProvinceManager*>(ctx);
    if (pm != nullptr) {
        pm->on_military_infra_complete(province_id, kind, now);
    }
}

bool sabotage_building_trampoline(
    void* ctx,
    std::uint16_t province_id,
    std::uint8_t actor_nation,
    std::uint8_t target_nation,
    simulation::WorldTime now) noexcept {
    auto* pm = static_cast<ProvinceManager*>(ctx);
    return (pm != nullptr) ? pm->on_province_sabotage(province_id, actor_nation, target_nation, now) : false;
}

bool targeted_sabotage_trampoline(
    void* ctx,
    std::uint16_t province_id,
    std::uint8_t actor_nation,
    std::uint8_t target_nation,
    bool is_military,
    simulation::WorldTime now) noexcept {
    auto* pm = static_cast<ProvinceManager*>(ctx);
    return (pm != nullptr) ? pm->on_province_sabotage_targeted(province_id, actor_nation, target_nation, is_military, now) : false;
}

bool morale_sabotage_trampoline(
    void* ctx,
    std::uint16_t province_id,
    std::int32_t delta) noexcept {
    auto* pm = static_cast<ProvinceManager*>(ctx);
    return (pm != nullptr) ? pm->adjust_province_morale_sabotage(province_id, delta) : false;
}

bool construction_query_trampoline(
    void* ctx,
    std::uint16_t province_id,
    std::int32_t& out_active_type,
    std::int32_t& out_target_level,
    std::int32_t& out_progress_pct,
    std::int32_t& out_queue_count) noexcept {
    const auto* pm = static_cast<const ProvinceManager*>(ctx);
    return (pm != nullptr) ? pm->query_construction_intel(
        province_id, out_active_type, out_target_level, out_progress_pct, out_queue_count) : false;
}

std::uint16_t capital_query_trampoline(void* ctx, std::uint8_t nation_id) noexcept {
    const auto* pm = static_cast<const ProvinceManager*>(ctx);
    return (pm != nullptr) ? pm->nation_capital(nation_id) : world::kNoProvince;
}

} // namespace

core::Error ProvinceManager::initialize(
    world::WorldMap& world,
    simulation::SimulationManager& sim,
    economy::EconomySystem& econ,
    military::MilitarySystem& mil,
    ai::DiplomaticSystem* diplo,
    ai::IntelligenceSystem* intel,
    const geo::RealMapContext* real_ctx,
    const ProvinceConfig& config,
    const geo::RealScenarioPeriod* real_period) noexcept {
    reset();
    if (world.provinces.empty() || world.nations.empty()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Mundo vacío para inicializar gestión provincial");
    }

    world_ = &world;
    sim_ = &sim;
    econ_ = &econ;
    mil_ = &mil;
    diplo_ = diplo;
    intel_ = intel;
    config_ = config;
    if (config_.morale_cycle_seconds <= 0) {
        config_.morale_cycle_seconds = simulation::kSecondsPerDay;
    }
    if (real_ctx != nullptr && real_ctx->projection.pixels_per_deg > 1e-4f) {
        geo_scale_.bind_projection(real_ctx->projection, geo::MapScaleProfile::Europe10P);
    } else if (mil_ != nullptr) {
        geo_scale_ = mil_->geo_scale();
    } else {
        geo_scale_.bind_reference_scale(geo::GeoScaleEngine::kDefaultReferenceKmPerPx);
    }

    sim_->scheduler().unregister_subsystem(kProvinceSubsystemId);
    sim_->scheduler().register_subsystem(this);

    const std::size_t p_count = world.provinces.size();
    provinces_.resize(p_count);
    morale_hourly_rem_.assign(p_count, 0);
    capital_distance_km_.assign(p_count, -1.0);
    base_geo_modifier_pct_.resize(p_count, 100);
    nation_capitals_.assign(world.nations.size(), world::kNoProvince);

    for (std::size_t pid = 0; pid < p_count; ++pid) {
        const world::Province& wp = world.provinces[pid];
        ProvinceState& ps = provinces_[pid];
        ps.province_id = static_cast<std::uint16_t>(pid);
        ps.core_nation_id = wp.nation_id;
        ps.morale = clamp_i32(config_.initial_core_morale, 10, 100);
        ps.target_morale = ps.morale;

        if (const auto* pe = econ_->province_economy(static_cast<std::uint16_t>(pid))) {
            base_geo_modifier_pct_[pid] = std::max<std::int32_t>(25, pe->modifier_pct);
        }

        for (std::size_t s = 0; s < kMaxProvinceParcels; ++s) {
            ProvinceBuildingSlot& slot = ps.slots[s];
            slot.unique_id = static_cast<std::uint32_t>(pid * 16U + s + 1U);
            slot.province_id = static_cast<std::uint16_t>(pid);
            slot.parcel_index = static_cast<std::uint8_t>(s);
            slot.occupied = false;
            slot.state = BuildingState::Empty;
            slot.integrity_pct = 100;
        }
        // Parcela 0: Centro urbano / Ayuntamiento permanente.
        ps.slots[0].occupied = true;
        ps.slots[0].level = 1;
        ps.slots[0].target_level = 1;
        ps.slots[0].state = BuildingState::Operational;
    }

    initialize_capitals(real_ctx, real_period);
    for (std::size_t pid = 0; pid < p_count; ++pid) {
        sync_infrastructure_from_military(static_cast<std::uint16_t>(pid));
        provinces_[pid].morale_factors = evaluate_target_morale(static_cast<std::uint16_t>(pid));
        provinces_[pid].target_morale = provinces_[pid].morale_factors.clamped_target;
    }

    // Conectar ganchos bidireccionales con Milicia e Inteligencia.
    mil_->set_recruit_rule_predicate(&recruit_rule_trampoline, this);
    mil_->set_fortress_defense_provider(&fortress_def_trampoline, this);
    mil_->set_province_damage_callback(&province_damage_trampoline, this);
    mil_->set_province_capture_callback(&province_capture_trampoline, this);
    mil_->set_railroad_active_predicate(&railroad_active_trampoline, this);
    mil_->set_harbor_active_predicate(&harbor_active_trampoline, this);
    mil_->set_infra_complete_callback(&infra_complete_trampoline, this);
    if (intel_ != nullptr) {
        intel_->set_fortress_concealment_provider(&fortress_conceal_trampoline, this);
        intel_->set_sabotage_building_callback(&sabotage_building_trampoline, this);
        intel_->set_targeted_sabotage_callback(&targeted_sabotage_trampoline, this);
        intel_->set_morale_sabotage_callback(&morale_sabotage_trampoline, this);
        intel_->set_construction_query_callback(&construction_query_trampoline, this);
        intel_->set_capital_query_callback(&capital_query_trampoline, this);
    }

    sync_all_province_effects();
    schedule_next_morale_cycle(sim_->current_time());
    if (config_.enable_hourly_morale) {
        schedule_next_hourly_morale(sim_->current_time());
    }
    set_status_message("Gestión provincial activa (%zu provincias, %zu capitales).",
                       p_count, nation_capitals_.size());

    ENGINE_LOG_INFO(
        "province",
        "ProvinceManager inicializado | provincias=%zu | naciones=%zu | evento_moral=%llu",
        p_count,
        nation_capitals_.size(),
        static_cast<unsigned long long>(diagnostics_.next_morale_event_id));
    return core::Error::ok();
}

void ProvinceManager::reset() noexcept {
    if (sim_ != nullptr) {
        sim_->scheduler().unregister_subsystem(kProvinceSubsystemId);
    }
    if (mil_ != nullptr) {
        mil_->set_recruit_rule_predicate(nullptr, nullptr);
        mil_->set_fortress_defense_provider(nullptr, nullptr);
        mil_->set_province_damage_callback(nullptr, nullptr);
        mil_->set_province_capture_callback(nullptr, nullptr);
        mil_->set_railroad_active_predicate(nullptr, nullptr);
        mil_->set_harbor_active_predicate(nullptr, nullptr);
        mil_->set_infra_complete_callback(nullptr, nullptr);
    }
    if (intel_ != nullptr) {
        intel_->set_fortress_concealment_provider(nullptr, nullptr);
        intel_->set_sabotage_building_callback(nullptr, nullptr);
    }
    world_ = nullptr;
    sim_ = nullptr;
    econ_ = nullptr;
    mil_ = nullptr;
    diplo_ = nullptr;
    intel_ = nullptr;
    provinces_.clear();
    morale_hourly_rem_.clear();
    capital_distance_km_.clear();
    nation_capitals_.clear();
    base_geo_modifier_pct_.clear();
    geo_scale_.bind_reference_scale(geo::GeoScaleEngine::kDefaultReferenceKmPerPx);
    diagnostics_ = {};
    next_queue_id_ = 1U;
    next_event_token_ = 1LL;
    next_morale_cycle_ = 1ULL;
    next_morale_hour_ = 1ULL;
    morale_hourly_ticks_in_cycle_ = 0U;
    log_head_ = 0;
    log_count_ = 0;
    incident_head_ = 0;
    incident_count_ = 0;
    last_message_[0] = '\0';
}

void ProvinceManager::on_simulation_event(
    const simulation::SimulationEvent& event,
    const simulation::SimulationTick& tick) {
    if (event.type == kProvinceMoraleHourlyEvent) {
        apply_hourly_morale_tick(tick.world_time);
        if (config_.enable_hourly_morale) {
            schedule_next_hourly_morale(tick.world_time);
        }
    } else if (event.type == kProvinceMoraleCycleEvent) {
        run_morale_cycle_now(tick.world_time);
        schedule_next_morale_cycle(tick.world_time);
    } else if (event.type == kProvinceBuildCompleteEvent) {
        handle_build_complete(event, tick.world_time);
    }
}

const ProvinceState* ProvinceManager::province_state(std::uint16_t province_id) const noexcept {
    return (province_id < provinces_.size()) ? &provinces_[province_id] : nullptr;
}

const ProvinceBuildingSlot* ProvinceManager::find_parcel(
    std::uint16_t province_id,
    std::uint8_t parcel_index) const noexcept {
    if (province_id >= provinces_.size() || parcel_index >= kMaxProvinceParcels) {
        return nullptr;
    }
    return &provinces_[province_id].slots[parcel_index];
}

const ProvinceBuildingSlot* ProvinceManager::find_building_by_type(
    std::uint16_t province_id,
    BuildingType type) const noexcept {
    if (province_id >= provinces_.size()) {
        return nullptr;
    }
    for (std::size_t s = 1U; s < kMaxProvinceParcels; ++s) {
        const ProvinceBuildingSlot& sl = provinces_[province_id].slots[s];
        if (sl.occupied && sl.type == type) {
            return &sl;
        }
    }
    return nullptr;
}

std::uint8_t ProvinceManager::installed_building_level(std::uint16_t province_id, BuildingType type) const noexcept {
    if (type == BuildingType::Railroad && mil_ != nullptr) {
        const auto* pi = mil_->province_infrastructure(province_id);
        if (pi != nullptr && pi->has_railroad) {
            const ProvinceBuildingSlot* sl = find_building_by_type(province_id, type);
            if (sl != nullptr && sl->state == BuildingState::Destroyed) return 0U;
            return 1U;
        }
        return 0U;
    }
    if (type == BuildingType::Harbor && mil_ != nullptr) {
        const auto* pi = mil_->province_infrastructure(province_id);
        if (pi != nullptr && pi->has_harbor) {
            const ProvinceBuildingSlot* sl = find_building_by_type(province_id, type);
            if (sl != nullptr && sl->state == BuildingState::Destroyed) return 0U;
            return 1U;
        }
        return 0U;
    }
    const ProvinceBuildingSlot* sl = find_building_by_type(province_id, type);
    if (sl == nullptr || sl->state == BuildingState::Empty ||
        sl->state == BuildingState::Destroyed ||
        (sl->state == BuildingState::UnderConstruction && sl->level == 0U)) {
        return 0U;
    }
    return sl->level;
}

bool ProvinceManager::is_building_active(std::uint16_t province_id, BuildingType type) const noexcept {
    if (province_id >= provinces_.size()) return false;
    const ProvinceBuildingSlot* sl = find_building_by_type(province_id, type);
    if (sl == nullptr) {
        if (type == BuildingType::Railroad && mil_ != nullptr) {
            const auto* pi = mil_->province_infrastructure(province_id);
            return (pi != nullptr && pi->has_railroad);
        }
        if (type == BuildingType::Harbor && mil_ != nullptr) {
            const auto* pi = mil_->province_infrastructure(province_id);
            return (pi != nullptr && pi->has_harbor);
        }
        return false;
    }
    if (type == BuildingType::Railroad && mil_ != nullptr) {
        const auto* pi = mil_->province_infrastructure(province_id);
        if (pi == nullptr || !pi->has_railroad) return false;
    }
    if (type == BuildingType::Harbor && mil_ != nullptr) {
        const auto* pi = mil_->province_infrastructure(province_id);
        if (pi == nullptr || !pi->has_harbor) return false;
    }
    return sl->is_active();
}

std::uint8_t ProvinceManager::building_level(std::uint16_t province_id, BuildingType type) const noexcept {
    if (!is_building_active(province_id, type)) {
        return 0U;
    }
    return installed_building_level(province_id, type);
}

std::int32_t ProvinceManager::operational_building_count(std::uint16_t province_id) const noexcept {
    if (province_id >= provinces_.size()) {
        return 0;
    }
    std::int32_t cnt = 0;
    for (std::size_t s = 1U; s < kMaxProvinceParcels; ++s) {
        const ProvinceBuildingSlot& sl = provinces_[province_id].slots[s];
        if (sl.is_active()) {
            ++cnt;
        }
    }
    return cnt;
}

std::int32_t ProvinceManager::inactive_building_count(std::uint16_t province_id) const noexcept {
    if (province_id >= provinces_.size()) {
        return 0;
    }
    std::int32_t cnt = 0;
    for (std::size_t s = 1U; s < kMaxProvinceParcels; ++s) {
        const ProvinceBuildingSlot& sl = provinces_[province_id].slots[s];
        if (sl.occupied && sl.level > 0U &&
            (sl.state == BuildingState::Disabled || sl.state == BuildingState::Suspended ||
             !sl.enabled || sl.auto_suspended)) {
            ++cnt;
        }
    }
    return cnt;
}

std::int32_t ProvinceManager::damaged_or_destroyed_count(std::uint16_t province_id) const noexcept {
    if (province_id >= provinces_.size()) {
        return 0;
    }
    std::int32_t cnt = 0;
    for (std::size_t s = 1U; s < kMaxProvinceParcels; ++s) {
        const ProvinceBuildingSlot& sl = provinces_[province_id].slots[s];
        if (sl.occupied && (sl.state == BuildingState::Destroyed ||
                            (sl.level > 0U && sl.integrity_pct < 100))) {
            ++cnt;
        }
    }
    return cnt;
}

bool ProvinceManager::has_active_construction(std::uint16_t province_id) const noexcept {
    if (province_id >= provinces_.size()) {
        return false;
    }
    for (std::size_t s = 1U; s < kMaxProvinceParcels; ++s) {
        if (provinces_[province_id].slots[s].is_busy()) {
            return true;
        }
    }
    if (mil_ != nullptr) {
        if (const auto* pi = mil_->province_infrastructure(province_id)) {
            if (pi->railroad_building || pi->harbor_building) {
                return true;
            }
        }
    }
    return false;
}

std::size_t ProvinceManager::total_pending_constructions(std::uint16_t province_id) const noexcept {
    if (province_id >= provinces_.size()) {
        return 0U;
    }
    std::size_t total = provinces_[province_id].construction_queue.size();
    for (std::size_t s = 1U; s < kMaxProvinceParcels; ++s) {
        if (provinces_[province_id].slots[s].is_busy()) {
            ++total;
        }
    }
    return total;
}

std::uint16_t ProvinceManager::nation_capital(std::uint8_t nation_id) const noexcept {
    return (nation_id < nation_capitals_.size()) ? nation_capitals_[nation_id] : world::kNoProvince;
}

bool ProvinceManager::is_province_capital(std::uint16_t province_id) const noexcept {
    return (province_id < provinces_.size()) ? provinces_[province_id].is_capital : false;
}

bool ProvinceManager::can_build_in_parcel(
    std::uint8_t nation_id,
    std::uint16_t province_id,
    std::uint8_t parcel_index,
    BuildingType type,
    std::string* out_reason_es) const noexcept {
    auto reject = [&](const char* msg) -> bool {
        if (out_reason_es != nullptr) *out_reason_es = msg;
        return false;
    };
    if (world_ == nullptr || sim_ == nullptr || econ_ == nullptr || mil_ == nullptr) {
        return reject("Gestor provincial no inicializado.");
    }
    if (province_id >= provinces_.size() || parcel_index == 0U || parcel_index >= kMaxProvinceParcels) {
        return reject("Parcela o provincia no válida para construcción.");
    }
    const world::Province& wp = world_->provinces[province_id];
    if (wp.nation_id != nation_id) {
        return reject("Solo puedes construir en provincias propias.");
    }
    const ParcelLayoutPoint& layout = default_parcel_layout()[parcel_index];
    if (layout.is_rail_corridor && type != BuildingType::Railroad) {
        return reject("El corredor ferroviario es exclusivo para Ferrocarril.");
    }
    if (!layout.is_rail_corridor && type == BuildingType::Railroad) {
        return reject("El Ferrocarril debe construirse en su corredor ferroviario.");
    }
    if (layout.is_coastal_dock && type != BuildingType::Harbor) {
        return reject("El muelle costero está reservado para el Puerto.");
    }
    if (!layout.is_coastal_dock && type == BuildingType::Harbor) {
        return reject("El Puerto debe construirse en el muelle costero.");
    }

    const BuildingSpec& spec = building_spec(type);
    if (spec.requires_coast && !wp.is_coastal) {
        return reject("Esta provincia interior no tiene costa para construir Puerto.");
    }
    if (type == BuildingType::Harbor && harbor_disabled_for_province(province_id)) {
        // Las provincias en kHarborDisabledProvinces spawnean barcos en
        // cuencas marítimas aisladas, sin ruta hacia las masas principales
        // (Báltico/Atlántico/Mediterráneo/Mar Negro/Canal de Suez). Se bloquea
        // la obra para no dar una apariencia falsa de capacidad naval.
        // Ver docs/navegacion_maritima.md (Provincias con puertos inhabilitados).
        return reject("Esta provincia no admite Puerto: su cuenca marítima está aislada del océano principal.");
    }
    const std::int32_t current_day = static_cast<std::int32_t>(
        std::max<std::int64_t>(0, sim_->current_time()) / simulation::kSecondsPerDay) + 1;
    if (current_day < spec.unlock_day) {
        if (out_reason_es != nullptr) {
            char buf[96];
            std::snprintf(buf, sizeof(buf), "%s disponible a partir del Día %d.",
                          building_name_es(type), spec.unlock_day);
            *out_reason_es = buf;
        }
        return false;
    }

    const ProvinceState& ps = provinces_[province_id];
    if (ps.morale < spec.min_morale_to_build) {
        return reject("Moral provincial insuficiente para iniciar la obra.");
    }
    const ProvinceBuildingSlot& slot = ps.slots[parcel_index];
    if (slot.occupied) {
        return reject("La parcela seleccionada ya está ocupada.");
    }
    if (const auto* existing = find_building_by_type(province_id, type)) {
        if (existing->state == BuildingState::Destroyed) {
            return reject("Hay escombros de este edificio; selecciónalo para reconstruir o limpiar.");
        }
        if (existing->state == BuildingState::Disabled || existing->state == BuildingState::Suspended) {
            return reject("Ya existe apagado o suspendido; reactívalo en lugar de construir otro.");
        }
        return reject("Ya existe un edificio de este tipo en la provincia; selecciónalo para mejorarlo.");
    }
    for (const QueuedConstruction& q : ps.construction_queue) {
        if (q.parcel_index == parcel_index || q.type == type) {
            return reject("Este edificio o parcela ya figura en la cola de construcción.");
        }
    }
    if (ps.construction_queue.size() >= kMaxConstructionQueuePerProvince) {
        return reject("La cola de construcción provincial está llena.");
    }
    return true;
}

std::array<std::int64_t, economy::kResourceCount> ProvinceManager::calculate_build_cost(
    BuildingType type,
    std::uint8_t next_level) const noexcept {
    const BuildingSpec& spec = building_spec(type);
    std::array<std::int64_t, economy::kResourceCount> cost = spec.base_cost;
    const std::int64_t scale_pct = 100LL + static_cast<std::int64_t>(std::max<int>(0, static_cast<int>(next_level) - 1)) * 55LL;
    for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
        cost[r] = (cost[r] * scale_pct) / 100LL;
    }
    return cost;
}

std::array<std::int64_t, economy::kResourceCount> ProvinceManager::calculate_repair_cost(
    const ProvinceBuildingSlot& slot) const noexcept {
    const std::int32_t missing = clamp_i32(100 - slot.integrity_pct, 0, 100);
    if (missing == 0) {
        return {};
    }
    const std::uint8_t eff_lvl = std::max<std::uint8_t>(1U, slot.level);
    auto base = calculate_build_cost(slot.type, eff_lvl);
    // Coste proporcional al daño x escala (25%): reparar al 100% de daño = 25% del precio base,
    // sin suelo del 10% que encarecía las reparaciones menores.
    for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
        std::int64_t v = (base[r] * static_cast<std::int64_t>(missing) *
                          static_cast<std::int64_t>(config_.repair_cost_scale_pct)) / 10000LL;
        if (base[r] > 0 && v == 0) v = 1;
        base[r] = v;
    }
    return base;
}

std::int64_t ProvinceManager::calculate_build_duration_seconds(
    BuildingType type,
    std::uint8_t next_level,
    std::uint16_t province_id) const noexcept {
    (void)next_level; // En Supremacy 1914 cada nivel comparte la misma duración base (ajustada por moral).
    const BuildingSpec& spec = building_spec(type);
    std::int64_t dur = spec.base_build_seconds;
    if (province_id < provinces_.size()) {
        // Curva lineal canónica de Supremacy 1914 (post-2023):
        // 0% moral -> 20% velocidad (5x tiempo), 80% moral -> 100% velocidad (1x), 100% moral -> 110% velocidad.
        const std::int32_t m = clamp_i32(provinces_[province_id].morale, 0, 100);
        const std::int32_t morale_speed_pct = (m <= 80) ? (20 + m) : (100 + (m - 80) / 2);
        dur = (dur * 100LL) / static_cast<std::int64_t>(std::max<std::int32_t>(20, morale_speed_pct));
        if (econ_ != nullptr && world_ != nullptr && province_id < world_->provinces.size()) {
            if (const auto* ne = econ_->nation_economy(world_->provinces[province_id].nation_id)) {
                if (ne->ic.production_speed_pct > 0 && ne->ic.production_speed_pct != 100) {
                    dur = (dur * 100LL) / static_cast<std::int64_t>(ne->ic.production_speed_pct);
                }
            }
        }
    }
    return std::max<std::int64_t>(60, dur);
}

std::array<std::int64_t, economy::kResourceCount> ProvinceManager::slot_daily_upkeep(
    const ProvinceBuildingSlot& slot) const noexcept {
    std::array<std::int64_t, economy::kResourceCount> out = {};
    if (!slot.occupied || slot.level == 0U) return out;
    if (slot.type == BuildingType::Railroad && mil_ != nullptr) {
        return mil_->config().railroad_upkeep_per_day;
    }
    const BuildingSpec& spec = building_spec(slot.type);
    for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
        out[r] = spec.upkeep_per_level[r] * static_cast<std::int64_t>(slot.level);
    }
    return out;
}

BuildingMaintenanceReport ProvinceManager::calculate_maintenance_savings(
    std::uint8_t nation_id,
    std::uint16_t province_id) const noexcept {
    BuildingMaintenanceReport rep = {};
    if (world_ == nullptr) return rep;
    const std::size_t start_p = (province_id < provinces_.size()) ? province_id : 0U;
    const std::size_t end_p = (province_id < provinces_.size()) ? (province_id + 1U) : provinces_.size();

    for (std::size_t pid = start_p; pid < end_p; ++pid) {
        if (world_->provinces[pid].nation_id != nation_id) continue;
        for (std::size_t s = 1U; s < kMaxProvinceParcels; ++s) {
            const ProvinceBuildingSlot& sl = provinces_[pid].slots[s];
            if (!sl.occupied) continue;
            if (sl.state == BuildingState::Destroyed) {
                ++rep.destroyed_count;
                continue;
            }
            if (sl.level == 0U) continue;
            const auto full = slot_daily_upkeep(sl);
            for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
                rep.potential_full_upkeep[r] += full[r];
            }
            if (sl.integrity_pct < 100) {
                ++rep.damaged_count;
            }
            if (sl.is_active()) {
                ++rep.active_count;
                for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
                    rep.active_upkeep[r] += full[r];
                }
            } else if (sl.state == BuildingState::Suspended || sl.auto_suspended) {
                ++rep.suspended_count;
                for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
                    rep.saved_upkeep[r] += full[r];
                }
            } else {
                ++rep.disabled_count;
                for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
                    rep.saved_upkeep[r] += full[r];
                }
            }
        }
    }
    return rep;
}

bool ProvinceManager::has_unnecessary_building_warning(
    std::uint8_t nation_id,
    std::uint16_t province_id,
    std::uint8_t parcel_index,
    BuildingType type,
    std::string* out_reason_es) const noexcept {
    auto warn = [&](const char* msg) {
        if (out_reason_es != nullptr) *out_reason_es = msg;
        return true;
    };
    if (world_ == nullptr || econ_ == nullptr || province_id >= provinces_.size()) return false;
    (void)parcel_index;
    const auto* ne = econ_->nation_economy(nation_id);
    if (type == BuildingType::Railroad && mil_ != nullptr && !mil_->nation_has_coal_for_rail(nation_id)) {
        return warn("Aviso: sin reservas de Carbón el ferrocarril no acelerará tropas.");
    }
    if (ne != nullptr && type == BuildingType::Barracks) {
        const auto& grain = ne->resources[static_cast<std::size_t>(economy::ResourceId::Grain)];
        if (grain.last_deficit > 0) {
            return warn("Aviso: déficit de Grano; un Cuartel adicional agravará el consumo.");
        }
    }
    if (ne != nullptr && type == BuildingType::Factory) {
        const auto& coal = ne->resources[static_cast<std::size_t>(economy::ResourceId::Coal)];
        const auto& gas = ne->resources[static_cast<std::size_t>(economy::ResourceId::Gas)];
        if (coal.last_deficit > 0 || gas.last_deficit > 0) {
            return warn("Aviso: escasez de Carbón o Gas; la nueva Fábrica puede quedar suspendida.");
        }
    }
    if (ne != nullptr && type == BuildingType::Aerodrome) {
        const auto& oil = ne->resources[static_cast<std::size_t>(economy::ResourceId::Oil)];
        if (oil.last_deficit > 0) {
            return warn("Aviso: déficit de Petróleo para mantener un nuevo Aeródromo.");
        }
    }
    return false;
}

core::Error ProvinceManager::start_building(
    std::uint8_t nation_id,
    std::uint16_t province_id,
    std::uint8_t parcel_index,
    BuildingType type,
    std::string* out_reason_es) noexcept {
    std::string reason;
    if (!can_build_in_parcel(nation_id, province_id, parcel_index, type, &reason)) {
        if (out_reason_es != nullptr) *out_reason_es = reason;
        set_status_message("%s", reason.c_str());
        return core::Error::make(core::ErrorCode::InvalidState, reason.c_str());
    }

    if (const auto* ne = econ_->nation_economy(nation_id)) {
        if (ne->crisis.blocks_new_commitments && type != BuildingType::Fortress) {
            if (out_reason_es != nullptr) {
                *out_reason_es = "Protocolo de recuperación fiscal activo: nuevas obras no esenciales bloqueadas.";
            }
            set_status_message("Recuperación fiscal: obra bloqueada (%s).", building_name_es(type));
            return core::Error::make(core::ErrorCode::BudgetExceeded, "Compromiso bloqueado por crisis fiscal");
        }
        if (ne->crisis.blocks_non_essential_investments && type == BuildingType::Aerodrome) {
            if (out_reason_es != nullptr) {
                *out_reason_es = "Crisis fiscal: inversión no esencial (aeródromo) detenida temporalmente.";
            }
            set_status_message("Crisis fiscal: inversión no esencial detenida (%s).", building_name_es(type));
            return core::Error::make(core::ErrorCode::BudgetExceeded, "Inversión no esencial detenida por crisis");
        }
    }

    const BuildingSpec& spec = building_spec(type);
    const std::array<std::int64_t, economy::kResourceCount> cost = calculate_build_cost(type, 1U);
    if (!econ_->can_afford(nation_id, cost)) {
        if (out_reason_es != nullptr) *out_reason_es = "Recursos insuficientes en reservas nacionales.";
        set_status_message("Recursos insuficientes para %s.", building_name_es(type));
        return core::Error::make(core::ErrorCode::BudgetExceeded, "Recursos insuficientes para construir");
    }

    ProvinceState& ps = provinces_[province_id];
    const simulation::WorldTime now = sim_->current_time();
    const bool busy = has_active_construction(province_id);

    // Si es infraestructura delegada y no hay otra obra activa, delegar directamente en MilitarySystem.
    if (!busy && spec.delegates_to_military_infra) {
        core::Error err = (type == BuildingType::Railroad)
            ? mil_->order_railroad_construction(nation_id, province_id)
            : mil_->order_harbor_construction(nation_id, province_id);
        if (err) {
            if (out_reason_es != nullptr) *out_reason_es = mil_->last_status_message();
            return err;
        }
        sync_infrastructure_from_military(province_id);
        ProvinceBuildingSlot& sl = ps.slots[parcel_index];
        sl.paid_cost = cost;
        record_event(now, province_id, nation_id, false,
                     "Iniciada obra de %s en %s",
                     building_name_es(type), world_->provinces[province_id].name.c_str());
        return core::Error::ok();
    }

    if (!econ_->spend_resources(nation_id, cost, now, simulation::kInvalidEventId,
                                economy::TransactionKind::Construction)) {
        if (out_reason_es != nullptr) *out_reason_es = "No se pudieron descontar los recursos.";
        return core::Error::make(core::ErrorCode::BudgetExceeded, "Error al gastar recursos");
    }

    const std::int64_t dur = calculate_build_duration_seconds(type, 1U, province_id);
    if (busy) {
        QueuedConstruction qc = {};
        qc.queue_id = next_queue_id_++;
        qc.province_id = province_id;
        qc.parcel_index = parcel_index;
        qc.type = type;
        qc.kind = ConstructionOrderKind::BuildNew;
        qc.target_level = 1U;
        qc.duration_seconds = dur;
        qc.paid_cost = cost;
        ps.construction_queue.push_back(qc);
        if (out_reason_es != nullptr) *out_reason_es = "Añadido a la cola de construcción provincial.";
        set_status_message("%s en cola (#%zu) en %s.",
                           building_name_es(type), ps.construction_queue.size(),
                           world_->provinces[province_id].name.c_str());
        return core::Error::ok();
    }

    ProvinceBuildingSlot& sl = ps.slots[parcel_index];
    sl.occupied = true;
    sl.type = type;
    sl.level = 0U;
    sl.target_level = 1U;
    sl.integrity_pct = 100;
    sl.state = BuildingState::UnderConstruction;
    sl.build_start_time = now;
    sl.build_complete_time = now + dur;
    sl.paid_cost = cost;
    sl.event_token = next_event_token_++;
    sl.active_event_id = sim_->schedule_in(
        dur,
        kProvinceBuildCompleteEvent,
        kProvinceSubsystemId,
        14,
        static_cast<std::uint64_t>(province_id) | (static_cast<std::uint64_t>(parcel_index) << 16U),
        sl.event_token,
        "Obra provincial");

    set_status_message("Construyendo %s (Nv 1) en %s.",
                       building_name_es(type), world_->provinces[province_id].name.c_str());
    record_event(now, province_id, nation_id, false,
                 "Obra iniciada: %s en %s",
                 building_name_es(type), world_->provinces[province_id].name.c_str());
    return core::Error::ok();
}

core::Error ProvinceManager::upgrade_building(
    std::uint8_t nation_id,
    std::uint16_t province_id,
    std::uint8_t parcel_index,
    std::string* out_reason_es) noexcept {
    auto fail = [&](core::ErrorCode code, const char* msg) {
        if (out_reason_es != nullptr) *out_reason_es = msg;
        set_status_message("%s", msg);
        return core::Error::make(code, msg);
    };
    if (world_ == nullptr || sim_ == nullptr || econ_ == nullptr) {
        return fail(core::ErrorCode::NotInitialized, "Gestor provincial no inicializado.");
    }
    if (province_id >= provinces_.size() || parcel_index == 0U || parcel_index >= kMaxProvinceParcels) {
        return fail(core::ErrorCode::InvalidArgument, "Parcela no ampliable.");
    }
    if (world_->provinces[province_id].nation_id != nation_id) {
        return fail(core::ErrorCode::InvalidState, "La provincia no pertenece a tu nación.");
    }
    ProvinceState& ps = provinces_[province_id];
    ProvinceBuildingSlot& sl = ps.slots[parcel_index];
    if (!sl.occupied || sl.level == 0U) {
        return fail(core::ErrorCode::InvalidState, "La parcela no tiene un edificio operativo aún.");
    }
    if (sl.is_busy()) {
        return fail(core::ErrorCode::InvalidState, "Este edificio ya está en obra o reparación.");
    }
    const BuildingSpec& spec = building_spec(sl.type);
    if (sl.level >= spec.max_level) {
        return fail(core::ErrorCode::InvalidState, "El edificio ya alcanzó su nivel máximo.");
    }
    if (sl.integrity_pct < 50) {
        return fail(core::ErrorCode::InvalidState, "Repara los daños graves antes de ampliar el edificio.");
    }
    for (const QueuedConstruction& q : ps.construction_queue) {
        if (q.parcel_index == parcel_index) {
            return fail(core::ErrorCode::InvalidState, "Ya hay una obra en cola para esta parcela.");
        }
    }

    const std::uint8_t next_lvl = static_cast<std::uint8_t>(sl.level + 1U);
    const auto cost = calculate_build_cost(sl.type, next_lvl);
    const simulation::WorldTime now = sim_->current_time();
    if (!econ_->spend_resources(nation_id, cost, now, simulation::kInvalidEventId,
                                economy::TransactionKind::Construction)) {
        return fail(core::ErrorCode::BudgetExceeded, "Recursos insuficientes para mejorar el edificio.");
    }

    const std::int64_t dur = calculate_build_duration_seconds(sl.type, next_lvl, province_id);
    if (has_active_construction(province_id)) {
        if (ps.construction_queue.size() >= kMaxConstructionQueuePerProvince) {
            econ_->refund_resources(nation_id, cost, now);
            return fail(core::ErrorCode::BudgetExceeded, "Cola de construcción llena.");
        }
        QueuedConstruction qc = {};
        qc.queue_id = next_queue_id_++;
        qc.province_id = province_id;
        qc.parcel_index = parcel_index;
        qc.type = sl.type;
        qc.kind = ConstructionOrderKind::Upgrade;
        qc.target_level = next_lvl;
        qc.duration_seconds = dur;
        qc.paid_cost = cost;
        ps.construction_queue.push_back(qc);
        set_status_message("Mejora de %s Nv %u puesta en cola.",
                           building_name_es(sl.type), static_cast<unsigned>(next_lvl));
        return core::Error::ok();
    }

    sl.target_level = next_lvl;
    sl.state = BuildingState::UnderConstruction;
    sl.build_start_time = now;
    sl.build_complete_time = now + dur;
    sl.paid_cost = cost;
    sl.event_token = next_event_token_++;
    sl.active_event_id = sim_->schedule_in(
        dur,
        kProvinceBuildCompleteEvent,
        kProvinceSubsystemId,
        14,
        static_cast<std::uint64_t>(province_id) | (static_cast<std::uint64_t>(parcel_index) << 16U),
        sl.event_token,
        "Mejora provincial");
    set_status_message("Mejorando %s a nivel %u en %s.",
                       building_name_es(sl.type), static_cast<unsigned>(next_lvl),
                       world_->provinces[province_id].name.c_str());
    return core::Error::ok();
}

core::Error ProvinceManager::repair_building(
    std::uint8_t nation_id,
    std::uint16_t province_id,
    std::uint8_t parcel_index,
    std::string* out_reason_es) noexcept {
    auto fail = [&](core::ErrorCode code, const char* msg) {
        if (out_reason_es != nullptr) *out_reason_es = msg;
        set_status_message("%s", msg);
        return core::Error::make(code, msg);
    };
    if (world_ == nullptr || sim_ == nullptr || econ_ == nullptr) {
        return fail(core::ErrorCode::NotInitialized, "Gestor provincial no inicializado.");
    }
    if (province_id >= provinces_.size() || parcel_index == 0U || parcel_index >= kMaxProvinceParcels) {
        return fail(core::ErrorCode::InvalidArgument, "Parcela no válida.");
    }
    if (world_->provinces[province_id].nation_id != nation_id) {
        return fail(core::ErrorCode::InvalidState, "La provincia no pertenece a tu nación.");
    }
    ProvinceState& ps = provinces_[province_id];
    ProvinceBuildingSlot& sl = ps.slots[parcel_index];
    if (!sl.occupied || sl.level == 0U || sl.integrity_pct >= 100) {
        return fail(core::ErrorCode::InvalidState, "El edificio no presenta daños que reparar.");
    }
    if (sl.is_busy()) {
        return fail(core::ErrorCode::InvalidState, "El edificio ya está en obra.");
    }

    const auto cost = calculate_repair_cost(sl);
    const simulation::WorldTime now = sim_->current_time();
    if (!econ_->spend_resources(nation_id, cost, now, simulation::kInvalidEventId,
                                economy::TransactionKind::Construction)) {
        return fail(core::ErrorCode::BudgetExceeded, "Recursos insuficientes para reparar.");
    }

    // Tiempos de obra ya reducidos a la mitad => reparación de fortaleza al 50% del tiempo original.
    const std::int64_t base_dur = calculate_build_duration_seconds(sl.type, sl.level, province_id);
    const std::int64_t dur = std::max<std::int64_t>(
        600, (base_dur * static_cast<std::int64_t>(100 - sl.integrity_pct)) / 180LL);

    if (has_active_construction(province_id)) {
        QueuedConstruction qc = {};
        qc.queue_id = next_queue_id_++;
        qc.province_id = province_id;
        qc.parcel_index = parcel_index;
        qc.type = sl.type;
        qc.kind = ConstructionOrderKind::Repair;
        qc.target_level = sl.level;
        qc.duration_seconds = dur;
        qc.paid_cost = cost;
        ps.construction_queue.push_back(qc);
        set_status_message("Reparación de %s puesta en cola.", building_name_es(sl.type));
        return core::Error::ok();
    }

    sl.target_level = sl.level;
    sl.state = BuildingState::Repairing;
    sl.build_start_time = now;
    sl.build_complete_time = now + dur;
    sl.paid_cost = cost;
    sl.event_token = next_event_token_++;
    sl.active_event_id = sim_->schedule_in(
        dur,
        kProvinceBuildCompleteEvent,
        kProvinceSubsystemId,
        14,
        static_cast<std::uint64_t>(province_id) | (static_cast<std::uint64_t>(parcel_index) << 16U),
        sl.event_token,
        "Reparación provincial");
    set_status_message("Reparando %s (%d %% integridad).",
                       building_name_es(sl.type), sl.integrity_pct);
    return core::Error::ok();
}

core::Error ProvinceManager::cancel_construction(
    std::uint8_t nation_id,
    std::uint16_t province_id,
    std::uint8_t parcel_index,
    std::uint32_t queue_id,
    std::string* out_reason_es) noexcept {
    auto fail = [&](core::ErrorCode code, const char* msg) {
        if (out_reason_es != nullptr) *out_reason_es = msg;
        set_status_message("%s", msg);
        return core::Error::make(code, msg);
    };
    if (world_ == nullptr || sim_ == nullptr || econ_ == nullptr || mil_ == nullptr) {
        return fail(core::ErrorCode::NotInitialized, "Gestor provincial no inicializado.");
    }
    if (province_id >= provinces_.size()) {
        return fail(core::ErrorCode::InvalidArgument, "Provincia inválida.");
    }
    if (world_->provinces[province_id].nation_id != nation_id) {
        return fail(core::ErrorCode::InvalidState, "La provincia no pertenece a tu nación.");
    }
    ProvinceState& ps = provinces_[province_id];
    const simulation::WorldTime now = sim_->current_time();

    if (queue_id != 0U) {
        for (auto it = ps.construction_queue.begin(); it != ps.construction_queue.end(); ++it) {
            if (it->queue_id == queue_id) {
                econ_->refund_resources(nation_id, it->paid_cost, now);
                const BuildingType btype = it->type;
                ps.construction_queue.erase(it);
                ++diagnostics_.buildings_cancelled;
                set_status_message("Orden en cola (%s) cancelada con reembolso íntegro.",
                                   building_name_es(btype));
                return core::Error::ok();
            }
        }
        return fail(core::ErrorCode::InvalidArgument, "Elemento en cola no encontrado.");
    }

    if (parcel_index == 0U || parcel_index >= kMaxProvinceParcels) {
        return fail(core::ErrorCode::InvalidArgument, "Parcela inválida.");
    }
    ProvinceBuildingSlot& sl = ps.slots[parcel_index];
    if (!sl.is_busy()) {
        return fail(core::ErrorCode::InvalidState, "No hay ninguna construcción activa en esta parcela.");
    }

    const BuildingSpec& spec = building_spec(sl.type);
    if (spec.delegates_to_military_infra) {
        core::Error err = (sl.type == BuildingType::Railroad)
            ? mil_->cancel_railroad_construction(nation_id, province_id, config_.cancel_refund_pct)
            : mil_->cancel_harbor_construction(nation_id, province_id, config_.cancel_refund_pct);
        if (err) {
            return fail(err.code, err.message);
        }
        sync_infrastructure_from_military(province_id);
        ++diagnostics_.buildings_cancelled;
        promote_construction_queue(province_id, now);
        return core::Error::ok();
    }

    cancel_slot_event(sl);
    refund_fraction(nation_id, sl.paid_cost, config_.cancel_refund_pct, now);
    sl.paid_cost = {};
    if (sl.level == 0U) {
        sl.occupied = false;
        sl.state = BuildingState::Empty;
        sl.target_level = 0U;
        sl.integrity_pct = 100;
    } else {
        sl.target_level = sl.level;
        sl.state = (sl.integrity_pct < 100) ? BuildingState::Damaged : BuildingState::Operational;
    }
    ++diagnostics_.buildings_cancelled;
    set_status_message("Obra cancelada en %s (%d %% reembolsado).",
                       world_->provinces[province_id].name.c_str(), config_.cancel_refund_pct);
    promote_construction_queue(province_id, now);
    return core::Error::ok();
}

core::Error ProvinceManager::demolish_building(
    std::uint8_t nation_id,
    std::uint16_t province_id,
    std::uint8_t parcel_index,
    std::string* out_reason_es) noexcept {
    auto fail = [&](core::ErrorCode code, const char* msg) {
        if (out_reason_es != nullptr) *out_reason_es = msg;
        set_status_message("%s", msg);
        return core::Error::make(code, msg);
    };
    if (world_ == nullptr || sim_ == nullptr || econ_ == nullptr || mil_ == nullptr) {
        return fail(core::ErrorCode::NotInitialized, "Gestor provincial no inicializado.");
    }
    if (province_id >= provinces_.size() || parcel_index == 0U || parcel_index >= kMaxProvinceParcels) {
        return fail(core::ErrorCode::InvalidArgument, "No es posible demoler el núcleo cívico.");
    }
    if (world_->provinces[province_id].nation_id != nation_id) {
        return fail(core::ErrorCode::InvalidState, "La provincia no pertenece a tu nación.");
    }
    ProvinceState& ps = provinces_[province_id];
    ProvinceBuildingSlot& sl = ps.slots[parcel_index];
    const bool clearing_rubble = (sl.occupied && sl.state == BuildingState::Destroyed);
    if (!clearing_rubble && ps.morale < config_.demolish_min_morale) {
        return fail(core::ErrorCode::InvalidState, "Moral demasiado baja para demoler estructuras.");
    }
    if (!sl.occupied || (sl.level == 0U && !clearing_rubble)) {
        return fail(core::ErrorCode::InvalidState, "No hay estructura operativa que demoler.");
    }
    if (sl.is_busy()) {
        return fail(core::ErrorCode::InvalidState, "Cancela primero la obra o reparación activa.");
    }

    const simulation::WorldTime now = sim_->current_time();
    const BuildingType btype = sl.type;
    const BuildingSpec& spec = building_spec(btype);
    const std::int32_t refund_pct = clearing_rubble ? 0 : config_.demolish_refund_pct;
    if (spec.delegates_to_military_infra) {
        const auto* pi = mil_->province_infrastructure(province_id);
        const bool exists_in_mil = (pi != nullptr) &&
            ((btype == BuildingType::Railroad) ? pi->has_railroad : pi->has_harbor);
        if (exists_in_mil) {
            core::Error err = (btype == BuildingType::Railroad)
                ? mil_->demolish_railroad(nation_id, province_id, refund_pct)
                : mil_->demolish_harbor(nation_id, province_id, refund_pct);
            if (err) {
                return fail(err.code, err.message);
            }
        }
        sl.occupied = false;
        sl.level = 0U;
        sl.target_level = 0U;
        sl.integrity_pct = 100;
        sl.state = BuildingState::Empty;
        sl.enabled = true;
        sl.auto_suspended = false;
        sl.paid_cost = {};
        sync_infrastructure_from_military(province_id);
        ++diagnostics_.buildings_demolished;
        recompute_capital_distances();
        sync_all_province_effects();
        if (clearing_rubble) {
            set_status_message("Escombros de %s despejados en %s.",
                               building_name_es(btype), world_->provinces[province_id].name.c_str());
        }
        return core::Error::ok();
    }

    if (!clearing_rubble) {
        const auto salvage_base = calculate_build_cost(btype, 1U);
        refund_fraction(nation_id, salvage_base, refund_pct, now);
    }
    sl.occupied = false;
    sl.level = 0U;
    sl.target_level = 0U;
    sl.integrity_pct = 100;
    sl.state = BuildingState::Empty;
    sl.enabled = true;
    sl.auto_suspended = false;
    sl.paid_cost = {};
    ++diagnostics_.buildings_demolished;

    sync_all_province_effects();
    if (clearing_rubble) {
        set_status_message("Escombros de %s despejados en %s.",
                           building_name_es(btype), world_->provinces[province_id].name.c_str());
    } else {
        set_status_message("%s demolido en %s (+%d %% recuperación).",
                           building_name_es(btype), world_->provinces[province_id].name.c_str(),
                           refund_pct);
    }
    return core::Error::ok();
}

core::Error ProvinceManager::set_building_enabled(
    std::uint8_t nation_id,
    std::uint16_t province_id,
    std::uint8_t parcel_index,
    bool enabled,
    std::string* out_reason_es) noexcept {
    auto fail = [&](core::ErrorCode code, const char* msg) {
        if (out_reason_es != nullptr) *out_reason_es = msg;
        set_status_message("%s", msg);
        return core::Error::make(code, msg);
    };
    if (world_ == nullptr || sim_ == nullptr || econ_ == nullptr) {
        return fail(core::ErrorCode::NotInitialized, "Gestor provincial no inicializado.");
    }
    if (province_id >= provinces_.size() || parcel_index == 0U || parcel_index >= kMaxProvinceParcels) {
        return fail(core::ErrorCode::InvalidArgument, "Parcela no válida.");
    }
    if (world_->provinces[province_id].nation_id != nation_id) {
        return fail(core::ErrorCode::InvalidState, "La provincia no pertenece a tu nación.");
    }
    ProvinceBuildingSlot& sl = provinces_[province_id].slots[parcel_index];
    if (!sl.occupied || sl.level == 0U) {
        return fail(core::ErrorCode::InvalidState, "No hay un edificio construido en esta parcela.");
    }
    if (sl.state == BuildingState::Destroyed) {
        return fail(core::ErrorCode::InvalidState, "El edificio está destruido; reconstrúyelo primero.");
    }
    if (sl.is_busy()) {
        return fail(core::ErrorCode::InvalidState, "Espera a que finalice la obra o reparación activa.");
    }

    const simulation::WorldTime now = sim_->current_time();
    if (enabled) {
        const auto upkeep = slot_daily_upkeep(sl);
        bool has_any_upkeep = false;
        for (std::int64_t v : upkeep) {
            if (v > 0) { has_any_upkeep = true; break; }
        }
        if (has_any_upkeep && !econ_->can_afford(nation_id, upkeep)) {
            return fail(core::ErrorCode::BudgetExceeded,
                        "Recursos insuficientes para reactivar el mantenimiento diario.");
        }
        if (sl.enabled && !sl.auto_suspended &&
            sl.state != BuildingState::Disabled && sl.state != BuildingState::Suspended) {
            return fail(core::ErrorCode::InvalidState, "El edificio ya está encendido.");
        }
        const bool was_suspended = (sl.state == BuildingState::Suspended || sl.auto_suspended);
        sl.enabled = true;
        sl.auto_suspended = false;
        sl.state = (sl.integrity_pct < 100) ? BuildingState::Damaged : BuildingState::Operational;
        ++diagnostics_.buildings_reactivated;
        record_incident(now, province_id, parcel_index, sl.type,
                        was_suspended ? BuildingIncidentKind::Reactivated : BuildingIncidentKind::Enabled,
                        sl.integrity_pct, was_suspended ? "Reactivado con reservas" : "Encendido manual");
        set_status_message("%s reactivado en %s.",
                           building_name_es(sl.type), world_->provinces[province_id].name.c_str());
    } else {
        if (!sl.enabled && sl.state == BuildingState::Disabled) {
            return fail(core::ErrorCode::InvalidState, "El edificio ya está apagado.");
        }
        sl.enabled = false;
        sl.auto_suspended = false;
        sl.state = BuildingState::Disabled;
        ++diagnostics_.buildings_disabled;
        record_incident(now, province_id, parcel_index, sl.type,
                        BuildingIncidentKind::Disabled, sl.integrity_pct, "Apagado manual");
        set_status_message("%s apagado en %s (ahorro de mantenimiento activo).",
                           building_name_es(sl.type), world_->provinces[province_id].name.c_str());
    }

    recompute_capital_distances();
    provinces_[province_id].morale_factors = evaluate_target_morale(province_id);
    provinces_[province_id].target_morale = provinces_[province_id].morale_factors.clamped_target;
    sync_all_province_effects();
    return core::Error::ok();
}

core::Error ProvinceManager::suspend_building(
    std::uint8_t nation_id,
    std::uint16_t province_id,
    std::uint8_t parcel_index,
    const char* reason_es,
    std::string* out_reason_es) noexcept {
    auto fail = [&](core::ErrorCode code, const char* msg) {
        if (out_reason_es != nullptr) *out_reason_es = msg;
        set_status_message("%s", msg);
        return core::Error::make(code, msg);
    };
    if (world_ == nullptr || sim_ == nullptr) {
        return fail(core::ErrorCode::NotInitialized, "Gestor provincial no inicializado.");
    }
    if (province_id >= provinces_.size() || parcel_index == 0U || parcel_index >= kMaxProvinceParcels) {
        return fail(core::ErrorCode::InvalidArgument, "Parcela no válida.");
    }
    if (world_->provinces[province_id].nation_id != nation_id) {
        return fail(core::ErrorCode::InvalidState, "La provincia no pertenece a tu nación.");
    }
    ProvinceBuildingSlot& sl = provinces_[province_id].slots[parcel_index];
    if (!sl.occupied || sl.level == 0U) {
        return fail(core::ErrorCode::InvalidState, "No hay un edificio construido en esta parcela.");
    }
    if (sl.state == BuildingState::Destroyed) {
        return fail(core::ErrorCode::InvalidState, "El edificio está destruido.");
    }
    if (sl.is_busy()) {
        return fail(core::ErrorCode::InvalidState, "Cancela primero la obra activa.");
    }
    if (sl.state == BuildingState::Suspended && sl.auto_suspended) {
        return fail(core::ErrorCode::InvalidState, "El edificio ya está suspendido.");
    }

    const char* why = (reason_es != nullptr && reason_es[0] != '\0')
                          ? reason_es
                          : "Suspensión temporal";
    sl.auto_suspended = true;
    sl.state = BuildingState::Suspended;
    ++diagnostics_.buildings_suspended;
    record_incident(sim_->current_time(), province_id, parcel_index, sl.type,
                    BuildingIncidentKind::Suspended, sl.integrity_pct, why);
    recompute_capital_distances();
    provinces_[province_id].morale_factors = evaluate_target_morale(province_id);
    provinces_[province_id].target_morale = provinces_[province_id].morale_factors.clamped_target;
    sync_all_province_effects();
    set_status_message("%s suspendido temporalmente en %s.",
                       building_name_es(sl.type), world_->provinces[province_id].name.c_str());
    return core::Error::ok();
}

core::Error ProvinceManager::rebuild_destroyed_building(
    std::uint8_t nation_id,
    std::uint16_t province_id,
    std::uint8_t parcel_index,
    std::string* out_reason_es) noexcept {
    auto fail = [&](core::ErrorCode code, const char* msg) {
        if (out_reason_es != nullptr) *out_reason_es = msg;
        set_status_message("%s", msg);
        return core::Error::make(code, msg);
    };
    if (world_ == nullptr || sim_ == nullptr || econ_ == nullptr || mil_ == nullptr) {
        return fail(core::ErrorCode::NotInitialized, "Gestor provincial no inicializado.");
    }
    if (province_id >= provinces_.size() || parcel_index == 0U || parcel_index >= kMaxProvinceParcels) {
        return fail(core::ErrorCode::InvalidArgument, "Parcela no válida.");
    }
    if (world_->provinces[province_id].nation_id != nation_id) {
        return fail(core::ErrorCode::InvalidState, "La provincia no pertenece a tu nación.");
    }
    ProvinceState& ps = provinces_[province_id];
    ProvinceBuildingSlot& sl = ps.slots[parcel_index];
    if (!sl.occupied || sl.state != BuildingState::Destroyed) {
        return fail(core::ErrorCode::InvalidState, "No hay escombros destruidos que reconstruir.");
    }
    const BuildingType btype = sl.type;
    const BuildingSpec& spec = building_spec(btype);
    if (spec.requires_coast && !world_->provinces[province_id].is_coastal) {
        return fail(core::ErrorCode::InvalidState, "La provincia no es costera.");
    }
    if (btype == BuildingType::Harbor && harbor_disabled_for_province(province_id)) {
        // Puerto inhabilitado por cuenca marítima aislada: no se permite ni
        // construir ni reconstruir. Ver docs/navegacion_maritima.md.
        return fail(core::ErrorCode::InvalidState,
                    "Esta provincia no admite Puerto: su cuenca marítima está aislada del océano principal.");
    }
    const std::int32_t current_day = static_cast<std::int32_t>(
        std::max<std::int64_t>(0, sim_->current_time()) / simulation::kSecondsPerDay) + 1;
    if (current_day < spec.unlock_day) {
        return fail(core::ErrorCode::InvalidState, "Requisito tecnológico (día de campaña) no alcanzado.");
    }
    const auto cost = calculate_build_cost(btype, 1U);
    if (!econ_->spend_resources(nation_id, cost, sim_->current_time(),
                                simulation::kInvalidEventId, economy::TransactionKind::Construction)) {
        return fail(core::ErrorCode::BudgetExceeded, "Recursos insuficientes para reconstruir.");
    }

    const simulation::WorldTime now = sim_->current_time();
    const std::int64_t dur = calculate_build_duration_seconds(btype, 1U, province_id);
    sl.level = 0U;
    sl.target_level = 1U;
    sl.integrity_pct = 100;
    sl.enabled = true;
    sl.auto_suspended = false;
    sl.paid_cost = cost;
    sl.state = BuildingState::UnderConstruction;
    sl.build_start_time = now;
    sl.build_complete_time = now + dur;
    sl.event_token = next_event_token_++;
    sl.active_event_id = sim_->schedule_in(
        dur,
        kProvinceBuildCompleteEvent,
        kProvinceSubsystemId,
        14,
        static_cast<std::uint64_t>(province_id) | (static_cast<std::uint64_t>(parcel_index) << 16U),
        sl.event_token,
        "Reconstrucción");
    record_incident(now, province_id, parcel_index, btype,
                    BuildingIncidentKind::Rebuilt, 100, "Reconstrucción iniciada");
    set_status_message("Reconstruyendo %s en %s.",
                       building_name_es(btype), world_->provinces[province_id].name.c_str());
    return core::Error::ok();
}

std::int32_t ProvinceManager::reactivate_suspended_buildings(std::uint8_t nation_id) noexcept {
    if (world_ == nullptr || sim_ == nullptr || econ_ == nullptr) return 0;
    std::int32_t count = 0;
    const simulation::WorldTime now = sim_->current_time();
    for (std::size_t pid = 0; pid < provinces_.size(); ++pid) {
        if (world_->provinces[pid].nation_id != nation_id) continue;
        for (std::size_t s = 1U; s < kMaxProvinceParcels; ++s) {
            ProvinceBuildingSlot& sl = provinces_[pid].slots[s];
            if (!sl.occupied || sl.level == 0U || sl.state != BuildingState::Suspended || !sl.enabled) {
                continue;
            }
            const auto upkeep = slot_daily_upkeep(sl);
            // Margen de prudencia: al menos 2 ciclos de reservas antes de reactivar
            std::array<std::int64_t, economy::kResourceCount> required = {};
            for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
                required[r] = upkeep[r] * 2LL;
            }
            if (econ_->can_afford(nation_id, required)) {
                sl.auto_suspended = false;
                sl.state = (sl.integrity_pct < 100) ? BuildingState::Damaged : BuildingState::Operational;
                ++diagnostics_.buildings_reactivated;
                ++count;
                record_incident(now, static_cast<std::uint16_t>(pid), static_cast<std::uint8_t>(s),
                                sl.type, BuildingIncidentKind::Reactivated, sl.integrity_pct,
                                "Reactivación automática");
            }
        }
    }
    if (count > 0) {
        recompute_capital_distances();
        sync_all_province_effects();
        set_status_message("%d edificio(s) reactivado(s) al recuperarse las reservas.", count);
    }
    return count;
}

std::int32_t ProvinceManager::suspend_unaffordable_buildings(std::uint8_t nation_id) noexcept {
    if (world_ == nullptr || sim_ == nullptr || econ_ == nullptr) return 0;
    const auto* ne = econ_->nation_economy(nation_id);
    if (ne == nullptr) return 0;

    // Prioridad de suspensión: no esenciales primero (Aeródromo > Fábrica > Cuartel > Oficina > Puerto > Ferrocarril).
    // Las fortalezas nunca se suspenden automáticamente.
    static constexpr BuildingType kPriority[] = {
        BuildingType::Aerodrome,
        BuildingType::Factory,
        BuildingType::Barracks,
        BuildingType::RecruitingOffice,
        BuildingType::Harbor,
        BuildingType::Railroad
    };

    std::int32_t suspended = 0;
    const simulation::WorldTime now = sim_->current_time();
    for (BuildingType bt : kPriority) {
        for (std::size_t pid = 0; pid < provinces_.size(); ++pid) {
            if (world_->provinces[pid].nation_id != nation_id) continue;
            for (std::size_t s = 1U; s < kMaxProvinceParcels; ++s) {
                ProvinceBuildingSlot& sl = provinces_[pid].slots[s];
                if (!sl.is_active() || sl.type != bt || sl.is_busy()) continue;
                const auto upkeep = slot_daily_upkeep(sl);
                bool shortage = false;
                for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
                    if (upkeep[r] > 0 && ne->resources[r].stock <= 0 && ne->resources[r].last_deficit > 0) {
                        shortage = true;
                        break;
                    }
                }
                if (shortage) {
                    sl.auto_suspended = true;
                    sl.state = BuildingState::Suspended;
                    ++diagnostics_.buildings_suspended;
                    ++suspended;
                    record_incident(now, static_cast<std::uint16_t>(pid), static_cast<std::uint8_t>(s),
                                    sl.type, BuildingIncidentKind::Suspended, sl.integrity_pct,
                                    "Déficit de mantenimiento");
                    sync_all_province_effects();
                }
            }
        }
    }
    return suspended;
}

core::Error ProvinceManager::move_capital(
    std::uint8_t nation_id,
    std::uint16_t target_province_id,
    std::string* out_reason_es) noexcept {
    auto fail = [&](core::ErrorCode code, const char* msg) {
        if (out_reason_es != nullptr) *out_reason_es = msg;
        set_status_message("%s", msg);
        return core::Error::make(code, msg);
    };
    if (world_ == nullptr || sim_ == nullptr || econ_ == nullptr) {
        return fail(core::ErrorCode::NotInitialized, "Gestor provincial no inicializado.");
    }
    if (nation_id >= nation_capitals_.size() || target_province_id >= provinces_.size()) {
        return fail(core::ErrorCode::InvalidArgument, "Nación o provincia destino inválida.");
    }
    if (world_->provinces[target_province_id].nation_id != nation_id) {
        return fail(core::ErrorCode::InvalidState, "La nueva capital debe pertenecer a tu nación.");
    }
    if (nation_capitals_[nation_id] == target_province_id) {
        return fail(core::ErrorCode::InvalidState, "Esta provincia ya es la capital nacional.");
    }
    ProvinceState& target = provinces_[target_province_id];
    if (target.morale < 45) {
        return fail(core::ErrorCode::InvalidState, "La provincia necesita al menos 45 % de moral para ser capital.");
    }
    const std::array<std::int64_t, economy::kResourceCount> cost = {0, 0, 0, 0, 0, 0, 0, 150};
    if (!econ_->spend_resources(nation_id, cost, sim_->current_time(),
                                simulation::kInvalidEventId, economy::TransactionKind::Expense)) {
        return fail(core::ErrorCode::BudgetExceeded, "Se requieren $150 para trasladar la sede de gobierno.");
    }

    const std::uint16_t old_cap = nation_capitals_[nation_id];
    if (old_cap < provinces_.size()) {
        provinces_[old_cap].is_capital = false;
    }
    target.is_capital = true;
    nation_capitals_[nation_id] = target_province_id;
    ++diagnostics_.capitals_moved;

    recompute_capital_distances();
    for (std::size_t pid = 0; pid < provinces_.size(); ++pid) {
        if (world_->provinces[pid].nation_id == nation_id) {
            provinces_[pid].morale_factors = evaluate_target_morale(static_cast<std::uint16_t>(pid));
            provinces_[pid].target_morale = provinces_[pid].morale_factors.clamped_target;
        }
    }
    sync_all_province_effects();
    record_event(sim_->current_time(), target_province_id, nation_id, false,
                 "Capital trasladada a %s", world_->provinces[target_province_id].name.c_str());
    set_status_message("Capital trasladada a %s.", world_->provinces[target_province_id].name.c_str());
    return core::Error::ok();
}

bool ProvinceManager::can_recruit_unit_in_province(
    std::uint8_t nation_id,
    std::uint16_t province_id,
    military::UnitType type,
    std::int64_t base_time_seconds,
    std::int64_t& out_effective_time_seconds,
    const char** out_reason_es) const noexcept {
    out_effective_time_seconds = base_time_seconds;
    if (world_ == nullptr || sim_ == nullptr || province_id >= provinces_.size() ||
        world_->provinces[province_id].nation_id != nation_id) {
        if (out_reason_es != nullptr) *out_reason_es = "La provincia no pertenece a la nación.";
        return false;
    }

    if (config_.enforce_unit_chronology_and_buildings) {
        const UnitTechRequirement& req = unit_tech_requirement(type);
        if (is_naval_unit_type(type) && harbor_disabled_for_province(province_id)) {
            // Provincias con cuenca marítima AISLADA: no se permite reclutar
            // buques, independientemente del día o requisitos tecnológicos.
            // Ver docs/navegacion_maritima.md.
            if (out_reason_es != nullptr) {
                *out_reason_es = "Esta provincia no admite buques: su cuenca marítima está aislada del océano principal.";
            }
            return false;
        }
        const std::int32_t current_day = static_cast<std::int32_t>(
            std::max<std::int64_t>(0, sim_->current_time()) / simulation::kSecondsPerDay) + 1;
        if (current_day < req.min_day) {
            if (out_reason_es != nullptr) *out_reason_es = req.requirement_label_es;
            return false;
        }
        const std::uint8_t fac = building_level(province_id, BuildingType::Factory);
        if (fac < req.min_factory_level) {
            if (out_reason_es != nullptr) *out_reason_es = req.requirement_label_es;
            return false;
        }
        if (req.requires_railroad && building_level(province_id, BuildingType::Railroad) == 0U) {
            if (out_reason_es != nullptr) *out_reason_es = req.requirement_label_es;
            return false;
        }
        if (req.requires_harbor && building_level(province_id, BuildingType::Harbor) == 0U) {
            if (out_reason_es != nullptr) *out_reason_es = req.requirement_label_es;
            return false;
        }
        if (req.requires_aerodrome && building_level(province_id, BuildingType::Aerodrome) == 0U) {
            if (out_reason_es != nullptr) *out_reason_es = req.requirement_label_es;
            return false;
        }
    }

    // Escalado canónico de Supremacy 1914 (1x):
    // - Infantería: doble recurso = 2x velocidad (16 h vs 32 h base a moral 100%).
    //   Cuartel Nv 1 = +50 % velocidad (150 %), Cuartel Nv 2 = +150 % velocidad (250 %).
    // - Caballería: Cuartel Nv 1 = 150 %, Cuartel Nv 2 = 250 %.
    // - Unidades mecánicas/navales/aéreas: escalan inversamente con el nivel de Fábrica
    //   respecto al nivel de referencia de la tabla canónica de Supremacy 1914.
    std::int32_t speed_pct = 100;
    if (type == military::UnitType::Infantry || type == military::UnitType::Cavalry) {
        const std::uint8_t bar = building_level(province_id, BuildingType::Barracks);
        if (bar >= 2U) {
            speed_pct = 250; // +150 % velocidad en Cuartel Nv 2
        } else if (bar == 1U) {
            speed_pct = 150; // +50 % velocidad en Cuartel Nv 1
        }
        if (type == military::UnitType::Infantry && econ_ != nullptr) {
            if (const auto* pe = econ_->province_economy(province_id)) {
                if (pe->has_secondary_resource) {
                    speed_pct *= 2; // Provincia de doble recurso: 2x velocidad (16 h vs 32 h)
                }
            }
        }
        // Curva lineal de moral normalizada a 100% moral = 100% de la tabla wiki de reclutamiento
        const std::int32_t m = clamp_i32(provinces_[province_id].morale, 0, 100);
        const std::int32_t m_speed = (m <= 80) ? (20 + m) : (100 + (m - 80) / 2);
        const std::int64_t scaled =
            (base_time_seconds * 100LL * 110LL) /
            (static_cast<std::int64_t>(std::max<std::int32_t>(1, speed_pct)) *
             static_cast<std::int64_t>(std::max<std::int32_t>(20, m_speed)));
        out_effective_time_seconds = std::max<std::int64_t>(60, scaled);
    } else if (type == military::UnitType::Transport) {
        const std::int32_t m = clamp_i32(provinces_[province_id].morale, 0, 100);
        const std::int32_t m_speed = (m <= 80) ? (20 + m) : (100 + (m - 80) / 2);
        out_effective_time_seconds = std::max<std::int64_t>(
            60, (base_time_seconds * 100LL) / static_cast<std::int64_t>(std::max<std::int32_t>(20, m_speed)));
    } else {
        const std::uint8_t fac = std::max<std::uint8_t>(1U, building_level(province_id, BuildingType::Factory));
        std::int64_t ref_fac = 1LL;
        switch (type) {
            case military::UnitType::Fighter:
            case military::UnitType::Bomber:
                ref_fac = 2LL; // Tabla S1914 referenciada a Fábrica Nv 2
                break;
            case military::UnitType::Battleship:
            case military::UnitType::RailroadGun:
                ref_fac = 3LL; // Tabla S1914 referenciada a Fábrica Nv 3
                break;
            case military::UnitType::Tank:
                ref_fac = 4LL; // Desbloqueo Fábrica Nv 4 en Iron Front
                break;
            default:
                ref_fac = 1LL; // Artillería, Blindado, Submarino, Crucero, Globo (ref. F1 -> F2=2x, F3=3x, F4=4x)
                break;
        }
        std::int64_t scaled = (base_time_seconds * ref_fac) / static_cast<std::int64_t>(fac);
        const std::int32_t m = clamp_i32(provinces_[province_id].morale, 0, 100);
        const std::int32_t m_speed = (m <= 80) ? (20 + m) : (100 + (m - 80) / 2);
        scaled = (scaled * 100LL) / static_cast<std::int64_t>(std::max<std::int32_t>(20, m_speed));
        out_effective_time_seconds = std::max<std::int64_t>(60, scaled);
    }

    if (intel_ != nullptr) {
        const std::int32_t mil_sab_delay_pct = intel_->province_military_sabotage_delay_pct(province_id);
        if (mil_sab_delay_pct > 0) {
            out_effective_time_seconds = std::max<std::int64_t>(
                60, (out_effective_time_seconds * static_cast<std::int64_t>(100 + mil_sab_delay_pct)) / 100LL);
        }
    }
    return true;
}

std::int32_t ProvinceManager::fortress_damage_reduction_pct(std::uint16_t province_id) const noexcept {
    if (province_id >= provinces_.size()) return 0;
    const ProvinceBuildingSlot* sl = find_building_by_type(province_id, BuildingType::Fortress);
    if (sl == nullptr || !sl->is_active()) return 0;
    // Tabla canónica Supremacy 1914 (a 100% de integridad): Nv 1..5 -> 67/80/86/89/91 %
    static constexpr std::array<std::int32_t, 6> kFortRedPct = {{0, 67, 80, 86, 89, 91}};
    const std::size_t lvl = std::min<std::size_t>(static_cast<std::size_t>(sl->level), 5U);
    const std::int32_t raw = kFortRedPct[lvl];
    return clamp_i32((raw * sl->integrity_pct) / 100, 0, 91);
}

std::int32_t ProvinceManager::fortress_concealment_level(std::uint16_t province_id) const noexcept {
    if (province_id >= provinces_.size()) return 0;
    const ProvinceBuildingSlot* sl = find_building_by_type(province_id, BuildingType::Fortress);
    if (sl == nullptr || !sl->is_active() || sl->integrity_pct < 25) return 0;
    return static_cast<std::int32_t>(sl->level);
}

std::int32_t ProvinceManager::compute_province_production_modifier_pct(std::uint16_t province_id) const noexcept {
    if (province_id >= provinces_.size()) return 100;
    const ProvinceState& ps = provinces_[province_id];
    const std::int32_t geo_mod = base_geo_modifier_pct_[province_id];
    // Moral: 100% -> 105%, 50% -> 65%, 20% -> 41%
    const std::int32_t morale_factor_pct = clamp_i32(25 + (ps.morale * 80) / 100, 25, 115);

    std::int32_t bld_bonus_pct = 0;
    if (const auto* fac = find_building_by_type(province_id, BuildingType::Factory)) {
        if (fac->is_active()) {
            bld_bonus_pct += (static_cast<std::int32_t>(fac->level) *
                              building_spec(BuildingType::Factory).production_bonus_pct_per_level *
                              fac->integrity_pct) / 100;
        }
    }
    if (building_level(province_id, BuildingType::Railroad) > 0U) {
        bld_bonus_pct += building_spec(BuildingType::Railroad).production_bonus_pct_per_level;
    }
    std::int32_t combined = (geo_mod * morale_factor_pct * (100 + bld_bonus_pct)) / 10000;
    if (intel_ != nullptr) {
        const std::int32_t sab_pen = intel_->province_economic_sabotage_penalty_pct(province_id);
        if (sab_pen > 0) {
            combined = std::max(55, combined - sab_pen);
        }
    }
    return clamp_i32(combined, 15, 400);
}

std::int32_t ProvinceManager::compute_province_tax_modifier_pct(std::uint16_t province_id) const noexcept {
    if (province_id >= provinces_.size()) return 100;
    const ProvinceState& ps = provinces_[province_id];
    const std::int32_t morale_tax = clamp_i32(30 + (ps.morale * 75) / 100, 25, 110);
    std::int32_t bonus = 0;
    if (building_level(province_id, BuildingType::Harbor) > 0U) {
        bonus += building_spec(BuildingType::Harbor).tax_bonus_pct_per_level;
    }
    if (const auto* fac = find_building_by_type(province_id, BuildingType::Factory)) {
        if (fac->is_active()) {
            bonus += static_cast<std::int32_t>(fac->level) * building_spec(BuildingType::Factory).tax_bonus_pct_per_level;
        }
    }
    if (ps.is_capital) {
        bonus += 15;
    }
    return clamp_i32((morale_tax * (100 + bonus)) / 100, 20, 300);
}

void ProvinceManager::sync_all_province_effects() noexcept {
    if (world_ == nullptr || econ_ == nullptr) return;

    std::vector<std::array<std::int64_t, economy::kResourceCount>> nation_bld_upkeep(
        world_->nations.size());
    std::vector<std::int32_t> nation_factory_levels(world_->nations.size(), 0);
    std::vector<std::int32_t> nation_active_constructions(world_->nations.size(), 0);
    std::vector<std::int64_t> nation_committed_money(world_->nations.size(), 0);
    std::vector<std::uint32_t> nation_flagged_buildings(world_->nations.size(), 0U);

    for (std::size_t pid = 0; pid < provinces_.size(); ++pid) {
        const std::uint16_t p = static_cast<std::uint16_t>(pid);
        sync_infrastructure_from_military(p);
        econ_->set_province_modifier_pct(p, compute_province_production_modifier_pct(p));
        econ_->set_province_tax_modifier_pct(p, compute_province_tax_modifier_pct(p));

        const std::uint8_t owner = world_->provinces[pid].nation_id;
        if (owner < nation_bld_upkeep.size()) {
            const std::size_t idx_money = static_cast<std::size_t>(economy::ResourceId::Money);
            for (std::size_t s = 1U; s < kMaxProvinceParcels; ++s) {
                const ProvinceBuildingSlot& sl = provinces_[pid].slots[s];
                if (sl.is_busy()) {
                    ++nation_active_constructions[owner];
                    nation_committed_money[owner] += std::max<std::int64_t>(0, sl.paid_cost[idx_money]);
                }
                if (sl.state == BuildingState::Suspended && sl.auto_suspended) {
                    ++nation_flagged_buildings[owner];
                }
                if (!sl.is_active()) continue; // Apagado / suspendido / destruido => 0 mantenimiento
                if (sl.type == BuildingType::Factory) {
                    nation_factory_levels[owner] += static_cast<std::int32_t>(sl.level);
                }
                const BuildingSpec& spec = building_spec(sl.type);
                if (spec.delegates_to_military_infra && sl.type == BuildingType::Railroad) {
                    continue; // El carbón ferroviario ya lo reporta MilitarySystem::nation_upkeep
                }
                for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
                    nation_bld_upkeep[owner][r] += spec.upkeep_per_level[r] * static_cast<std::int64_t>(sl.level);
                }
            }
            for (const QueuedConstruction& qc : provinces_[pid].construction_queue) {
                ++nation_active_constructions[owner];
                nation_committed_money[owner] += std::max<std::int64_t>(0, qc.paid_cost[idx_money]);
            }
        }
    }

    for (std::size_t n = 0; n < nation_bld_upkeep.size(); ++n) {
        const std::uint8_t nid = static_cast<std::uint8_t>(n);
        econ_->set_building_upkeep(nid, nation_bld_upkeep[n]);
        econ_->set_nation_industrial_base(
            nid,
            nation_factory_levels[n],
            nation_active_constructions[n],
            nation_committed_money[n]);
        econ_->set_nation_flagged_buildings(nid, nation_flagged_buildings[n]);
        if (const auto* ne = econ_->nation_economy(nid)) {
            econ_->set_nation_military_load(
                nid,
                ne->ic.active_unit_order_count,
                ne->ic.damaged_army_hp_missing,
                ne->ic.upgrade_backlog_units,
                count_active_wars(nid) > 0);
        }
    }
    if (mil_ != nullptr) {
        mil_->sync_all_nation_upkeep();
    }
}

void ProvinceManager::sync_infrastructure_from_military(std::uint16_t province_id) noexcept {
    if (mil_ == nullptr || province_id >= provinces_.size()) return;
    const auto* pi = mil_->province_infrastructure(province_id);
    if (pi == nullptr) return;

    // Parcela 5: Ferrocarril
    ProvinceBuildingSlot& rail = provinces_[province_id].slots[5];
    rail.type = BuildingType::Railroad;
    if (pi->has_railroad) {
        rail.occupied = true;
        if (rail.state != BuildingState::Destroyed && rail.state != BuildingState::Repairing) {
            rail.level = 1U;
            rail.target_level = 1U;
            if (rail.state == BuildingState::Disabled || !rail.enabled) {
                rail.state = BuildingState::Disabled;
            } else if (rail.state == BuildingState::Suspended || rail.auto_suspended) {
                rail.state = BuildingState::Suspended;
            } else {
                rail.state = (rail.integrity_pct < 100) ? BuildingState::Damaged : BuildingState::Operational;
            }
        }
        rail.build_complete_time = 0;
    } else if (pi->railroad_building) {
        rail.occupied = true;
        rail.level = 0U;
        rail.target_level = 1U;
        rail.state = BuildingState::UnderConstruction;
        rail.build_complete_time = pi->railroad_complete_time;
        if (rail.build_start_time == 0 && sim_ != nullptr) {
            rail.build_start_time = sim_->current_time();
        }
    } else if (!rail.is_busy() && rail.state != BuildingState::Destroyed) {
        rail.occupied = false;
        rail.level = 0U;
        rail.target_level = 0U;
        rail.enabled = true;
        rail.auto_suspended = false;
        rail.state = BuildingState::Empty;
        rail.build_complete_time = 0;
    }

    // Parcela 6: Puerto marítimo
    ProvinceBuildingSlot& harb = provinces_[province_id].slots[6];
    harb.type = BuildingType::Harbor;
    if (pi->has_harbor) {
        harb.occupied = true;
        if (harb.state != BuildingState::Destroyed && harb.state != BuildingState::Repairing) {
            harb.level = 1U;
            harb.target_level = 1U;
            if (harb.state == BuildingState::Disabled || !harb.enabled) {
                harb.state = BuildingState::Disabled;
            } else if (harb.state == BuildingState::Suspended || harb.auto_suspended) {
                harb.state = BuildingState::Suspended;
            } else {
                harb.state = (harb.integrity_pct < 100) ? BuildingState::Damaged : BuildingState::Operational;
            }
        }
        harb.build_complete_time = 0;
    } else if (pi->harbor_building) {
        harb.occupied = true;
        harb.level = 0U;
        harb.target_level = 1U;
        harb.state = BuildingState::UnderConstruction;
        harb.build_complete_time = pi->harbor_complete_time;
        if (harb.build_start_time == 0 && sim_ != nullptr) {
            harb.build_start_time = sim_->current_time();
        }
    } else if (!harb.is_busy() && harb.state != BuildingState::Destroyed) {
        harb.occupied = false;
        harb.level = 0U;
        harb.target_level = 0U;
        harb.enabled = true;
        harb.auto_suspended = false;
        harb.state = BuildingState::Empty;
        harb.build_complete_time = 0;
    }
}

void ProvinceManager::on_military_infra_complete(
    std::uint16_t province_id,
    military::InfrastructureType kind,
    simulation::WorldTime now) noexcept {
    if (world_ == nullptr || province_id >= provinces_.size()) return;
    sync_infrastructure_from_military(province_id);
    const BuildingType btype = (kind == military::InfrastructureType::Railroad)
        ? BuildingType::Railroad : BuildingType::Harbor;
    const std::uint8_t p_idx = (kind == military::InfrastructureType::Railroad) ? 5U : 6U;
    ProvinceBuildingSlot& sl = provinces_[province_id].slots[p_idx];
    sl.paid_cost = {};
    sl.active_event_id = simulation::kInvalidEventId;
    sl.build_complete_time = 0;
    ++diagnostics_.buildings_completed;
    record_event(now, province_id, world_->provinces[province_id].nation_id, false,
                 "Finalizado: %s Nv 1 en %s",
                 building_name_es(btype), world_->provinces[province_id].name.c_str());
    set_status_message("%s operativo en %s.",
                       building_name_es(btype), world_->provinces[province_id].name.c_str());
    recompute_capital_distances();
    provinces_[province_id].morale_factors = evaluate_target_morale(province_id);
    provinces_[province_id].target_morale = provinces_[province_id].morale_factors.clamped_target;
    sync_all_province_effects();
    promote_construction_queue(province_id, now);
}

void ProvinceManager::set_geo_scale(const geo::GeoScaleEngine& scale) noexcept {
    geo_scale_ = scale;
    if (world_ != nullptr) {
        recompute_capital_distances();
        for (std::size_t pid = 0; pid < provinces_.size(); ++pid) {
            provinces_[pid].morale_factors = evaluate_target_morale(static_cast<std::uint16_t>(pid));
            provinces_[pid].target_morale = provinces_[pid].morale_factors.clamped_target;
        }
    }
}

double ProvinceManager::province_capital_distance_km(std::uint16_t province_id) const noexcept {
    if (province_id >= capital_distance_km_.size()) {
        return -1.0;
    }
    return capital_distance_km_[province_id];
}

double ProvinceManager::evaluate_revolt_chance_pct(
    std::uint16_t province_id,
    double garrison_defense_strength) const noexcept {
    if (province_id >= provinces_.size()) {
        return 0.0;
    }
    return geo::GeoScaleEngine::revolt_chance_pct(
        static_cast<double>(provinces_[province_id].morale),
        garrison_defense_strength);
}

void ProvinceManager::recompute_capital_distances() noexcept {
    if (world_ == nullptr) return;
    const std::size_t p_count = world_->provinces.size();
    capital_distance_km_.assign(p_count, -1.0);

    for (std::size_t pid = 0; pid < p_count; ++pid) {
        provinces_[pid].capital_distance_hops = -1;
        provinces_[pid].capital_link_by_rail = false;
        provinces_[pid].is_capital = false;
    }

    for (std::size_t nid = 0; nid < nation_capitals_.size(); ++nid) {
        ensure_valid_capital_for_nation(static_cast<std::uint8_t>(nid), true);
        const std::uint16_t cap = nation_capitals_[nid];
        if (cap == world::kNoProvince || cap >= p_count) continue;
        provinces_[cap].is_capital = true;

        // Dijkstra entero en medios saltos (ferrocarril = 1, vía normal = 2; ruta naval costera = +4).
        std::vector<std::int32_t> dist_half(p_count, -1);
        using Node = std::pair<std::int32_t, std::uint16_t>;
        std::priority_queue<Node, std::vector<Node>, std::greater<Node>> pq;
        dist_half[cap] = 0;
        pq.push({0, cap});

        std::vector<std::uint16_t> owned_ports;
        for (std::size_t pid = 0; pid < p_count; ++pid) {
            if (world_->provinces[pid].nation_id == nid && world_->provinces[pid].is_coastal) {
                owned_ports.push_back(static_cast<std::uint16_t>(pid));
            }
        }

        while (!pq.empty()) {
            const auto [d, u] = pq.top();
            pq.pop();
            if (d != dist_half[u]) continue;

            const bool u_rail = (building_level(u, BuildingType::Railroad) > 0U);
            for (const world::ProvinceNeighbor& nb : world_->provinces[u].neighbors) {
                if (nb.province_id >= p_count) continue;
                if (world_->provinces[nb.province_id].nation_id != nid) continue;
                const bool v_rail = (building_level(nb.province_id, BuildingType::Railroad) > 0U);
                const std::int32_t step = (u_rail && v_rail) ? 1 : 2;
                const std::int32_t nd = d + step;
                if (dist_half[nb.province_id] < 0 || nd < dist_half[nb.province_id]) {
                    dist_half[nb.province_id] = nd;
                    provinces_[nb.province_id].capital_link_by_rail = (u_rail || v_rail);
                    pq.push({nd, nb.province_id});
                }
            }

            // Enlace marítimo entre provincias costeras propias (islas o colonias conectadas por mar).
            if (world_->provinces[u].is_coastal) {
                const std::int32_t sea_step = (building_level(u, BuildingType::Harbor) > 0U) ? 3 : 5;
                for (const std::uint16_t vp : owned_ports) {
                    if (vp == u) continue;
                    const std::int32_t nd = d + sea_step;
                    if (dist_half[vp] < 0 || nd < dist_half[vp]) {
                        dist_half[vp] = nd;
                        pq.push({nd, vp});
                    }
                }
            }
        }

        const auto& cap_p = world_->provinces[cap];
        for (std::size_t pid = 0; pid < p_count; ++pid) {
            if (world_->provinces[pid].nation_id == nid && dist_half[pid] >= 0) {
                provinces_[pid].capital_distance_hops = (dist_half[pid] + 1) / 2;
                const auto& wp = world_->provinces[pid];
                const double raw_km = geo_scale_.distance_km_map(
                    cap_p.center_x, cap_p.center_y, wp.center_x, wp.center_y);
                const bool has_harbor = wp.is_coastal && (building_level(static_cast<std::uint16_t>(pid), BuildingType::Harbor) > 0U);
                capital_distance_km_[pid] = geo::GeoScaleEngine::effective_capital_distance_km(
                    raw_km, provinces_[pid].capital_link_by_rail, has_harbor);
            }
        }
    }
}

void ProvinceManager::apply_hourly_morale_tick(simulation::WorldTime now) noexcept {
    (void)now;
    if (world_ == nullptr || sim_ == nullptr || econ_ == nullptr || !config_.enable_hourly_morale) return;
    if (morale_hourly_rem_.size() != provinces_.size()) {
        morale_hourly_rem_.assign(provinces_.size(), 0);
    }
    const std::int32_t hours_per_day = std::max<std::int32_t>(
        1,
        static_cast<std::int32_t>(
            std::max<std::int64_t>(1, config_.morale_cycle_seconds) /
            std::max<std::int64_t>(1, config_.hourly_morale_interval_seconds)));
    bool any_changed = false;
    for (std::size_t pid = 0; pid < provinces_.size(); ++pid) {
        ProvinceState& ps = provinces_[pid];
        ps.morale_factors = evaluate_target_morale(static_cast<std::uint16_t>(pid));
        ps.target_morale = ps.morale_factors.clamped_target;

        const std::int32_t diff = ps.target_morale - ps.morale;
        if (diff == 0) {
            morale_hourly_rem_[pid] = 0;
            ps.morale_delta = 0;
            continue;
        }
        const std::int32_t daily_step = clamp_i32(diff, -config_.max_morale_step_per_day, config_.max_morale_step_per_day);
        ps.morale_delta = daily_step;

        std::int32_t rem = morale_hourly_rem_[pid] + daily_step;
        std::int32_t step = rem / hours_per_day;
        rem -= step * hours_per_day;
        if (step != 0) {
            const std::int32_t prev = ps.morale;
            if ((diff > 0 && ps.morale + step > ps.target_morale) ||
                (diff < 0 && ps.morale + step < ps.target_morale)) {
                ps.morale = ps.target_morale;
                rem = 0;
            } else {
                ps.morale = clamp_i32(ps.morale + step, 0, 100);
            }
            if (ps.morale != prev) {
                any_changed = true;
            }
        }
        morale_hourly_rem_[pid] = rem;
    }
    ++morale_hourly_ticks_in_cycle_;
    if (any_changed) {
        sync_all_province_effects();
    }
}

void ProvinceManager::run_morale_cycle_now(simulation::WorldTime now) noexcept {
    if (world_ == nullptr || sim_ == nullptr || econ_ == nullptr) return;
    recompute_capital_distances();

    const bool hourly_already_applied =
        config_.enable_hourly_morale && morale_hourly_ticks_in_cycle_ > 0U;
    morale_hourly_ticks_in_cycle_ = 0U;

    for (std::size_t pid = 0; pid < provinces_.size(); ++pid) {
        ProvinceState& ps = provinces_[pid];
        if (ps.recent_occupation_days > 0) {
            --ps.recent_occupation_days;
        }
        ps.morale_factors = evaluate_target_morale(static_cast<std::uint16_t>(pid));
        ps.target_morale = ps.morale_factors.clamped_target;

        // Día de moral baja: cuenta si la provincia entró al ciclo por debajo del umbral
        // de revuelta, aunque el paso diario (ahora 30/día) la saque del umbral ese mismo día.
        // El riesgo de revuelta se evalúa con la moral de entrada (la que acumuló el malestar).
        const std::int32_t morale_at_cycle_start = ps.morale;
        const bool low_at_cycle_start = morale_at_cycle_start < config_.revolt_morale_threshold;
        if (!hourly_already_applied) {
            const std::int32_t prev = ps.morale;
            const std::int32_t diff = ps.target_morale - ps.morale;
            const std::int32_t step = clamp_i32(diff, -config_.max_morale_step_per_day, config_.max_morale_step_per_day);
            ps.morale = clamp_i32(ps.morale + step, 0, 100);
            ps.morale_delta = ps.morale - prev;
        }

        if (low_at_cycle_start || ps.morale < config_.revolt_morale_threshold) {
            ++ps.low_morale_days;
            if (low_at_cycle_start && ps.morale >= config_.revolt_morale_threshold) {
                const std::int32_t recovered_morale = ps.morale;
                const std::uint64_t revolts_before = diagnostics_.revolts_triggered;
                ps.morale = morale_at_cycle_start;
                trigger_revolt_if_needed(ps, now);
                if (diagnostics_.revolts_triggered == revolts_before) {
                    ps.morale = recovered_morale;
                }
            } else {
                trigger_revolt_if_needed(ps, now);
            }
        } else {
            ps.low_morale_days = 0;
            ps.revolt_risk_pct = 0;
        }
    }

    if (config_.auto_reactivate_when_affordable || config_.auto_suspend_on_shortage) {
        for (std::size_t n = 0; n < world_->nations.size(); ++n) {
            const std::uint8_t nid = static_cast<std::uint8_t>(n);
            if (config_.auto_reactivate_when_affordable) {
                reactivate_suspended_buildings(nid);
            }
            if (config_.auto_suspend_on_shortage) {
                suspend_unaffordable_buildings(nid);
            }
            // En crisis fiscal severa (etapa >= 5), suspender un edificio no esencial de alto mantenimiento
            // sin destruirlo, para contener el sangrado presupuestario.
            if (econ_ != nullptr) {
                if (const auto* ne = econ_->nation_economy(nid);
                    ne != nullptr && ne->crisis.review_high_upkeep_buildings && ne->balance < 0) {
                    std::uint16_t best_pid = world::kNoProvince;
                    std::uint8_t best_slot = 0U;
                    std::int64_t best_cost = 0;
                    for (std::size_t pid = 0; pid < provinces_.size(); ++pid) {
                        if (world_->provinces[pid].nation_id != nid) continue;
                        for (std::size_t s = 1U; s < kMaxProvinceParcels; ++s) {
                            const ProvinceBuildingSlot& sl = provinces_[pid].slots[s];
                            if (!sl.is_active() || sl.is_busy() || sl.type == BuildingType::Fortress) {
                                continue;
                            }
                            if (sl.type != BuildingType::Aerodrome && sl.type != BuildingType::Barracks &&
                                sl.type != BuildingType::RecruitingOffice && sl.type != BuildingType::Factory) {
                                continue;
                            }
                            const auto upk = slot_daily_upkeep(sl);
                            const std::int64_t money_upk = upk[static_cast<std::size_t>(economy::ResourceId::Money)];
                            if (money_upk > best_cost) {
                                best_cost = money_upk;
                                best_pid = static_cast<std::uint16_t>(pid);
                                best_slot = static_cast<std::uint8_t>(s);
                            }
                        }
                    }
                    if (best_pid != world::kNoProvince && best_slot != 0U) {
                        ProvinceBuildingSlot& sl = provinces_[best_pid].slots[best_slot];
                        sl.auto_suspended = true;
                        sl.state = BuildingState::Suspended;
                        ++diagnostics_.buildings_suspended;
                        record_incident(now, best_pid, best_slot, sl.type,
                                        BuildingIncidentKind::Suspended, sl.integrity_pct,
                                        "Suspensión fiscal por crisis");
                    }
                }
            }
        }
    }

    sync_all_province_effects();
    ++diagnostics_.morale_cycles_processed;
}

void ProvinceManager::on_province_captured(
    std::uint16_t province_id,
    std::uint8_t old_owner,
    std::uint8_t new_owner,
    simulation::WorldTime now) noexcept {
    if (world_ == nullptr || province_id >= provinces_.size()) return;
    ProvinceState& ps = provinces_[province_id];

    // Cancelar obras no ferroviarias/portuarias pendientes del anterior dueño (sin reembolso al enemigo).
    for (std::size_t s = 1U; s < kMaxProvinceParcels; ++s) {
        ProvinceBuildingSlot& sl = ps.slots[s];
        if (sl.is_busy()) {
            cancel_slot_event(sl);
            if (sl.level == 0U) {
                sl.occupied = false;
                sl.state = BuildingState::Empty;
            } else {
                sl.target_level = sl.level;
                sl.state = (sl.integrity_pct < 100) ? BuildingState::Damaged : BuildingState::Operational;
            }
        }
    }
    ps.construction_queue.clear();
    sync_infrastructure_from_military(province_id);

    // Daño menor de conquista sobre fortaleza y moral inicial de ocupación.
    if (ps.slots[4].occupied && ps.slots[4].type == BuildingType::Fortress) {
        ps.slots[4].integrity_pct = std::max(25, ps.slots[4].integrity_pct - 25);
        if (ps.slots[4].integrity_pct < 100 && ps.slots[4].level > 0U) {
            ps.slots[4].state = BuildingState::Damaged;
        }
    } else if (auto* fort = const_cast<ProvinceBuildingSlot*>(find_building_by_type(province_id, BuildingType::Fortress))) {
        fort->integrity_pct = std::max(25, fort->integrity_pct - 25);
        if (fort->integrity_pct < 100 && fort->level > 0U) {
            fort->state = BuildingState::Damaged;
        }
    }

    ps.morale = clamp_i32(
        (new_owner == ps.core_nation_id) ? config_.initial_core_morale - 15 : config_.initial_occupied_morale,
        15, 90);
    // Shock de ocupación reducido ~50% (4 -> 2 días => -16 -> -8 moral) para frenar bola de nieve.
    ps.recent_occupation_days = (new_owner == ps.core_nation_id) ? 1 : 2;
    ps.low_morale_days = 0;

    // Si cayó la capital nacional del anterior dueño: conmoción general, saqueo parcial y reubicación.
    if (old_owner < nation_capitals_.size() && nation_capitals_[old_owner] == province_id) {
        ps.is_capital = false;
        nation_capitals_[old_owner] = world::kNoProvince;
        if (econ_ != nullptr && new_owner < world_->nations.size()) {
            econ_->transfer_nation_share_on_capital_fall(
                old_owner, new_owner, config_.capital_fall_stock_plunder_pct, now);
        }
        for (std::size_t pid = 0; pid < provinces_.size(); ++pid) {
            if (world_->provinces[pid].nation_id == old_owner) {
                provinces_[pid].morale = clamp_i32(
                    provinces_[pid].morale - config_.capital_fall_morale_shock, 5, 100);
            }
        }
        ensure_valid_capital_for_nation(old_owner, true);
        const std::uint16_t relocated = nation_capitals_[old_owner];
        if (relocated < provinces_.size()) {
            record_event(now, relocated, old_owner, true,
                         "¡Capital caída! Gobierno reubicado en %s",
                         world_->provinces[relocated].name.c_str());
        } else {
            record_event(now, province_id, old_owner, true,
                         "¡Capital nacional capturada en %s!",
                         world_->provinces[province_id].name.c_str());
        }
    }

    recompute_capital_distances();
    ps.morale_factors = evaluate_target_morale(province_id);
    ps.target_morale = ps.morale_factors.clamped_target;
    sync_all_province_effects();
}

void ProvinceManager::on_province_battle_damage(
    std::uint16_t province_id,
    std::int32_t battle_damage,
    simulation::WorldTime now) noexcept {
    if (province_id >= provinces_.size() || battle_damage <= 0) return;
    ProvinceState& ps = provinces_[province_id];
    const std::int32_t hit = std::max(2, battle_damage / 18);
    ProvinceBuildingSlot* target = nullptr;

    for (std::size_t s = 1U; s < kMaxProvinceParcels; ++s) {
        ProvinceBuildingSlot& sl = ps.slots[s];
        if (!sl.occupied || sl.level == 0U || sl.is_busy() || sl.state == BuildingState::Destroyed) continue;
        if (sl.type == BuildingType::Fortress) {
            target = &sl;
            break;
        }
    }
    if (target == nullptr) {
        for (std::size_t s = 1U; s < kMaxProvinceParcels; ++s) {
            ProvinceBuildingSlot& sl = ps.slots[s];
            if (sl.occupied && sl.level > 0U && !sl.is_busy() && sl.state != BuildingState::Destroyed) {
                target = &sl;
                break;
            }
        }
    }
    if (target == nullptr) return;

    const std::int32_t eff_hit = (target->type == BuildingType::Fortress) ? hit : std::max(1, hit / 2);
    target->integrity_pct = std::max(0, target->integrity_pct - eff_hit);
    ++target->damage_events;
    ++diagnostics_.battle_damages_applied;

    if (target->integrity_pct <= 0) {
        target->integrity_pct = 0;
        target->state = BuildingState::Destroyed;
        target->level = 0U;
        target->enabled = false;
        ++target->times_destroyed;
        ++diagnostics_.buildings_destroyed;
        record_incident(now, province_id, target->parcel_index, target->type,
                        BuildingIncidentKind::Destroyed, 0, "Destruido por combate");
        if (world_ != nullptr) {
            record_event(now, province_id, world_->provinces[province_id].nation_id, true,
                         "%s destruido por combate en %s",
                         building_name_es(target->type), world_->provinces[province_id].name.c_str());
        }
    } else if (target->state != BuildingState::Disabled && target->state != BuildingState::Suspended) {
        target->state = BuildingState::Damaged;
        record_incident(now, province_id, target->parcel_index, target->type,
                        BuildingIncidentKind::BattleDamage, target->integrity_pct, "Impacto de combate");
    } else {
        record_incident(now, province_id, target->parcel_index, target->type,
                        BuildingIncidentKind::BattleDamage, target->integrity_pct, "Impacto en reserva");
    }

    recompute_capital_distances();
    sync_all_province_effects();
}

bool ProvinceManager::on_province_sabotage(
    std::uint16_t province_id,
    std::uint8_t actor_nation,
    std::uint8_t target_nation,
    simulation::WorldTime now) noexcept {
    return on_province_sabotage_targeted(province_id, actor_nation, target_nation, false, now);
}

bool ProvinceManager::on_province_sabotage_targeted(
    std::uint16_t province_id,
    std::uint8_t actor_nation,
    std::uint8_t target_nation,
    bool is_military,
    simulation::WorldTime now) noexcept {
    if (world_ == nullptr || province_id >= provinces_.size()) return false;
    (void)actor_nation;
    ProvinceState& ps = provinces_[province_id];

    static constexpr BuildingType kEconomicOrder[] = {
        BuildingType::Factory,
        BuildingType::Railroad,
        BuildingType::Harbor,
        BuildingType::Aerodrome,
        BuildingType::Barracks,
        BuildingType::RecruitingOffice,
        BuildingType::Fortress
    };
    static constexpr BuildingType kMilitaryOrder[] = {
        BuildingType::Barracks,
        BuildingType::RecruitingOffice,
        BuildingType::Aerodrome,
        BuildingType::Fortress,
        BuildingType::Factory,
        BuildingType::Railroad,
        BuildingType::Harbor
    };
    const BuildingType* order = is_military ? kMilitaryOrder : kEconomicOrder;
    ProvinceBuildingSlot* target = nullptr;
    for (std::size_t oi = 0U; oi < 7U; ++oi) {
        const BuildingType bt = order[oi];
        for (std::size_t s = 1U; s < kMaxProvinceParcels; ++s) {
            ProvinceBuildingSlot& sl = ps.slots[s];
            if (sl.occupied && sl.level > 0U && sl.type == bt &&
                !sl.is_busy() && sl.state != BuildingState::Destroyed) {
                target = &sl;
                break;
            }
        }
        if (target != nullptr) break;
    }
    if (target == nullptr) return false;

    const std::int32_t dmg = is_military ? 25 : 30;
    target->integrity_pct = std::max(0, target->integrity_pct - dmg);
    ++target->sabotage_events;
    ++diagnostics_.buildings_sabotaged;

    if (target->integrity_pct <= 0) {
        target->integrity_pct = 0;
        target->state = BuildingState::Destroyed;
        target->level = 0U;
        target->enabled = false;
        ++target->times_destroyed;
        ++diagnostics_.buildings_destroyed;
        record_incident(now, province_id, target->parcel_index, target->type,
                        BuildingIncidentKind::Destroyed, 0,
                        is_military ? "Sabotaje militar catastrófico" : "Sabotaje económico catastrófico");
        record_event(now, province_id, target_nation, true,
                     "¡Sabotaje! %s destruido en %s",
                     building_name_es(target->type), world_->provinces[province_id].name.c_str());
    } else {
        if (target->state != BuildingState::Disabled && target->state != BuildingState::Suspended) {
            target->state = BuildingState::Damaged;
        }
        record_incident(now, province_id, target->parcel_index, target->type,
                        BuildingIncidentKind::Sabotage, target->integrity_pct,
                        is_military ? "Sabotaje militar enemigo" : "Sabotaje económico enemigo");
        record_event(now, province_id, target_nation, true,
                     "Sabotaje en %s (%s, %d%%)",
                     world_->provinces[province_id].name.c_str(),
                     building_name_es(target->type), target->integrity_pct);
    }

    recompute_capital_distances();
    sync_all_province_effects();
    return true;
}

bool ProvinceManager::adjust_province_morale_sabotage(
    std::uint16_t province_id,
    std::int32_t delta) noexcept {
    if (province_id >= provinces_.size() || delta == 0) return false;
    ProvinceState& ps = provinces_[province_id];
    const std::int32_t prev = ps.morale;
    ps.morale = clamp_i32(ps.morale + delta, 15, 100);
    ps.morale_delta = ps.morale - prev;
    if (ps.morale < config_.revolt_morale_threshold) {
        ps.revolt_risk_pct = clamp_i32((config_.revolt_morale_threshold - ps.morale) * 3, 5, 90);
    } else {
        ps.revolt_risk_pct = 0;
    }
    sync_all_province_effects();
    return ps.morale != prev;
}

bool ProvinceManager::query_construction_intel(
    std::uint16_t province_id,
    std::int32_t& out_active_type,
    std::int32_t& out_target_level,
    std::int32_t& out_progress_pct,
    std::int32_t& out_queue_count) const noexcept {
    out_active_type = -1;
    out_target_level = 0;
    out_progress_pct = 0;
    out_queue_count = 0;
    if (province_id >= provinces_.size()) return false;
    const ProvinceState& ps = provinces_[province_id];
    out_queue_count = static_cast<std::int32_t>(ps.construction_queue.size());
    const simulation::WorldTime now = (sim_ != nullptr) ? sim_->current_time() : 0;
    for (std::size_t s = 1U; s < kMaxProvinceParcels; ++s) {
        const ProvinceBuildingSlot& sl = ps.slots[s];
        if (sl.is_busy()) {
            out_active_type = static_cast<std::int32_t>(sl.type);
            out_target_level = static_cast<std::int32_t>(sl.target_level);
            const std::int64_t span = sl.build_complete_time - sl.build_start_time;
            if (span > 0) {
                const std::int64_t elapsed = std::max<std::int64_t>(0, now - sl.build_start_time);
                out_progress_pct = clamp_i32(static_cast<std::int32_t>((elapsed * 100LL) / span), 0, 100);
            } else {
                out_progress_pct = 100;
            }
            return true;
        }
    }
    return out_queue_count > 0;
}

void ProvinceManager::export_save_state(geo::ScenarioSaveData& out_data) const noexcept {
    out_data.nation_capitals = nation_capitals_;
    out_data.province_details.clear();
    out_data.province_details.reserve(provinces_.size());
    const simulation::WorldTime now = (sim_ != nullptr) ? sim_->current_time() : 0;

    for (const ProvinceState& ps : provinces_) {
        geo::SavedProvinceDetailRecord det = {};
        det.province_id = ps.province_id;
        det.core_nation_id = ps.core_nation_id;
        det.is_capital = ps.is_capital;
        det.morale = ps.morale;
        det.low_morale_days = ps.low_morale_days;
        det.recent_occupation_days = ps.recent_occupation_days;
        det.has_railroad = (building_level(ps.province_id, BuildingType::Railroad) > 0U);
        det.has_harbor = (building_level(ps.province_id, BuildingType::Harbor) > 0U);

        for (std::size_t s = 1U; s < kMaxProvinceParcels; ++s) {
            const ProvinceBuildingSlot& sl = ps.slots[s];
            if (!sl.occupied && sl.level == 0U && sl.state == BuildingState::Empty) {
                continue;
            }
            geo::SavedBuildingSlotRecord rec = {};
            rec.parcel_index = sl.parcel_index;
            rec.occupied = sl.occupied;
            rec.type = static_cast<std::uint8_t>(sl.type);
            rec.level = sl.level;
            rec.target_level = sl.target_level;
            rec.integrity_pct = sl.integrity_pct;
            rec.state = static_cast<std::uint8_t>(sl.state);
            rec.remaining_seconds = sl.is_busy() ? std::max<std::int64_t>(0, sl.build_complete_time - now) : 0;
            rec.total_seconds = sl.is_busy() ? std::max<std::int64_t>(0, sl.build_complete_time - sl.build_start_time) : 0;
            rec.paid_cost = {
                sl.paid_cost[0] + sl.paid_cost[1],
                sl.paid_cost[2],
                sl.paid_cost[3],
                sl.paid_cost[4],
                sl.paid_cost[5],
                sl.paid_cost[7]
            };
            det.slots.push_back(rec);
        }

        for (const QueuedConstruction& q : ps.construction_queue) {
            geo::SavedQueuedConstructionRecord qr = {};
            qr.parcel_index = q.parcel_index;
            qr.type = static_cast<std::uint8_t>(q.type);
            qr.kind = static_cast<std::uint8_t>(q.kind);
            qr.target_level = q.target_level;
            qr.duration_seconds = q.duration_seconds;
            qr.paid_cost = {
                q.paid_cost[0] + q.paid_cost[1],
                q.paid_cost[2],
                q.paid_cost[3],
                q.paid_cost[4],
                q.paid_cost[5],
                q.paid_cost[7]
            };
            det.queue.push_back(qr);
        }
        out_data.province_details.push_back(std::move(det));
    }
}

core::Error ProvinceManager::import_save_state(const geo::ScenarioSaveData& data) noexcept {
    if (world_ == nullptr || sim_ == nullptr || mil_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Gestor provincial no inicializado");
    }
    if (data.version < 2U || data.province_details.empty()) {
        return core::Error::ok(); // Guardado v1 heredado: mantener estado base válido
    }

    const simulation::WorldTime now = sim_->current_time();
    if (data.nation_capitals.size() == nation_capitals_.size()) {
        nation_capitals_ = data.nation_capitals;
    }

    for (const geo::SavedProvinceDetailRecord& det : data.province_details) {
        if (det.province_id >= provinces_.size()) continue;
        ProvinceState& ps = provinces_[det.province_id];
        ps.core_nation_id = det.core_nation_id;
        ps.is_capital = det.is_capital;
        ps.morale = clamp_i32(det.morale, 0, 100);
        ps.low_morale_days = det.low_morale_days;
        ps.recent_occupation_days = det.recent_occupation_days;
        ps.construction_queue.clear();

        for (std::size_t s = 1U; s < kMaxProvinceParcels; ++s) {
            cancel_slot_event(ps.slots[s]);
            ps.slots[s].occupied = false;
            ps.slots[s].level = 0U;
            ps.slots[s].target_level = 0U;
            ps.slots[s].integrity_pct = 100;
            ps.slots[s].state = BuildingState::Empty;
            ps.slots[s].paid_cost = {};
        }

        mil_->grant_infrastructure_direct(det.province_id, det.has_railroad, det.has_harbor);

        for (const geo::SavedBuildingSlotRecord& rec : det.slots) {
            if (rec.parcel_index == 0U || rec.parcel_index >= kMaxProvinceParcels) continue;
            ProvinceBuildingSlot& sl = ps.slots[rec.parcel_index];
            sl.occupied = rec.occupied;
            sl.type = (rec.type < kBuildingTypeCount)
                ? static_cast<BuildingType>(rec.type)
                : BuildingType::RecruitingOffice;
            sl.level = rec.level;
            sl.target_level = rec.target_level;
            sl.integrity_pct = clamp_i32(rec.integrity_pct, 0, 100);
            sl.state = (rec.state <= static_cast<std::uint8_t>(BuildingState::Repairing))
                ? static_cast<BuildingState>(rec.state)
                : BuildingState::Empty;
            sl.paid_cost = {
                rec.paid_cost[0], 0,
                rec.paid_cost[1], rec.paid_cost[2],
                rec.paid_cost[3], rec.paid_cost[4], 0,
                rec.paid_cost[5]
            };

            if (sl.is_busy()) {
                const std::int64_t rem = std::max<std::int64_t>(60, rec.remaining_seconds);
                const BuildingSpec& spec = building_spec(sl.type);
                if (spec.delegates_to_military_infra) {
                    // Reanudar infraestructura sin doble cobro restaurando como evento provincial sincronizado
                    sl.build_start_time = now;
                    sl.build_complete_time = now + rem;
                    sl.event_token = next_event_token_++;
                    sl.active_event_id = sim_->schedule_in(
                        rem,
                        kProvinceBuildCompleteEvent,
                        kProvinceSubsystemId,
                        14,
                        static_cast<std::uint64_t>(det.province_id) | (static_cast<std::uint64_t>(rec.parcel_index) << 16U),
                        sl.event_token,
                        "Infraestructura reanudada");
                } else {
                    sl.build_start_time = now - std::max<std::int64_t>(0, rec.total_seconds - rem);
                    sl.build_complete_time = now + rem;
                    sl.event_token = next_event_token_++;
                    sl.active_event_id = sim_->schedule_in(
                        rem,
                        kProvinceBuildCompleteEvent,
                        kProvinceSubsystemId,
                        14,
                        static_cast<std::uint64_t>(det.province_id) | (static_cast<std::uint64_t>(rec.parcel_index) << 16U),
                        sl.event_token,
                        "Obra reanudada");
                }
            }
        }

        for (const geo::SavedQueuedConstructionRecord& qr : det.queue) {
            if (qr.parcel_index == 0U || qr.parcel_index >= kMaxProvinceParcels) continue;
            QueuedConstruction qc = {};
            qc.queue_id = next_queue_id_++;
            qc.province_id = det.province_id;
            qc.parcel_index = qr.parcel_index;
            qc.type = (qr.type < kBuildingTypeCount) ? static_cast<BuildingType>(qr.type) : BuildingType::RecruitingOffice;
            qc.kind = (qr.kind <= static_cast<std::uint8_t>(ConstructionOrderKind::Repair))
                ? static_cast<ConstructionOrderKind>(qr.kind)
                : ConstructionOrderKind::BuildNew;
            qc.target_level = qr.target_level;
            qc.duration_seconds = std::max<std::int64_t>(60, qr.duration_seconds);
            qc.paid_cost = {
                qr.paid_cost[0], 0,
                qr.paid_cost[1], qr.paid_cost[2],
                qr.paid_cost[3], qr.paid_cost[4], 0,
                qr.paid_cost[5]
            };
            ps.construction_queue.push_back(qc);
        }
    }

    recompute_capital_distances();
    for (std::size_t pid = 0; pid < provinces_.size(); ++pid) {
        provinces_[pid].morale_factors = evaluate_target_morale(static_cast<std::uint16_t>(pid));
        provinces_[pid].target_morale = provinces_[pid].morale_factors.clamped_target;
    }
    sync_all_province_effects();
    set_status_message("Estado provincial y construcciones restaurados.");
    return core::Error::ok();
}

const ProvinceEventRecord* ProvinceManager::recent_event(std::size_t reverse_index) const noexcept {
    if (reverse_index >= log_count_) return nullptr;
    const std::size_t idx = (log_head_ + kMoraleEventLogCapacity - 1U - reverse_index) % kMoraleEventLogCapacity;
    return &log_[idx];
}

const BuildingIncidentRecord* ProvinceManager::recent_incident(std::size_t reverse_index) const noexcept {
    if (reverse_index >= incident_count_) return nullptr;
    const std::size_t idx = (incident_head_ + kBuildingIncidentLogCapacity - 1U - reverse_index) % kBuildingIncidentLogCapacity;
    return &incidents_[idx];
}

bool ProvinceManager::set_province_morale_for_test(std::uint16_t province_id, std::int32_t new_morale) noexcept {
    if (province_id >= provinces_.size()) return false;
    provinces_[province_id].morale = clamp_i32(new_morale, 0, 100);
    if (provinces_[province_id].morale < config_.revolt_morale_threshold) {
        provinces_[province_id].revolt_risk_pct =
            clamp_i32((config_.revolt_morale_threshold - provinces_[province_id].morale) * 3, 1, 95);
    } else {
        provinces_[province_id].revolt_risk_pct = 0;
        provinces_[province_id].low_morale_days = 0;
    }
    sync_all_province_effects();
    return true;
}

bool ProvinceManager::seed_building_direct(
    std::uint16_t province_id,
    BuildingType type,
    std::uint8_t level) noexcept {
    if (world_ == nullptr || province_id >= provinces_.size() || province_id >= world_->provinces.size()) {
        return false;
    }
    const BuildingSpec& spec = building_spec(type);
    if (level == 0U) return false;
    const auto clamped_lvl = static_cast<std::uint8_t>(std::min<std::uint8_t>(level, spec.max_level));
    if (spec.requires_coast && !world_->provinces[province_id].is_coastal) {
        return false;
    }

    ProvinceState& ps = provinces_[province_id];

    // Ferrocarril (parcela 5) y Puerto (parcela 6) se sincronizan directamente con MilitarySystem.
    if (type == BuildingType::Railroad || type == BuildingType::Harbor) {
        if (mil_ == nullptr) return false;
        const auto* pi = mil_->province_infrastructure(province_id);
        const bool cur_rail = (pi != nullptr) && pi->has_railroad;
        const bool cur_harb = (pi != nullptr) && pi->has_harbor;
        const bool next_rail = cur_rail || (type == BuildingType::Railroad);
        const bool next_harb = cur_harb || (type == BuildingType::Harbor);
        if ((type == BuildingType::Railroad && cur_rail) ||
            (type == BuildingType::Harbor && cur_harb)) {
            return false;
        }
        mil_->grant_infrastructure_direct(province_id, next_rail, next_harb);
        sync_infrastructure_from_military(province_id);
        return true;
    }

    // Buscar parcela existente del mismo tipo o la primera parcela general libre (1, 2, 3, 4, 7).
    ProvinceBuildingSlot* target = nullptr;
    for (std::size_t idx : {1U, 2U, 3U, 4U, 7U}) {
        if (ps.slots[idx].occupied && ps.slots[idx].type == type) {
            target = &ps.slots[idx];
            break;
        }
    }
    if (target == nullptr) {
        for (std::size_t idx : {1U, 2U, 3U, 4U, 7U}) {
            if (!ps.slots[idx].occupied && ps.slots[idx].state == BuildingState::Empty) {
                target = &ps.slots[idx];
                break;
            }
        }
    }
    if (target == nullptr) return false;

    if (target->occupied && target->type == type && target->level >= clamped_lvl &&
        target->state == BuildingState::Operational) {
        return false;
    }

    cancel_slot_event(*target);
    target->occupied = true;
    target->type = type;
    target->level = clamped_lvl;
    target->target_level = clamped_lvl;
    target->integrity_pct = 100;
    target->enabled = true;
    target->auto_suspended = false;
    target->state = BuildingState::Operational;
    target->build_start_time = 0;
    target->build_complete_time = 0;
    return true;
}

bool ProvinceManager::adjust_province_morale_direct(
    std::uint16_t province_id,
    std::int32_t delta) noexcept {
    if (province_id >= provinces_.size() || delta == 0) return false;
    ProvinceState& ps = provinces_[province_id];
    ps.morale = clamp_i32(ps.morale + delta, 10, 100);
    if (ps.morale < config_.revolt_morale_threshold) {
        ps.revolt_risk_pct =
            clamp_i32((config_.revolt_morale_threshold - ps.morale) * 3, 1, 95);
    } else {
        ps.revolt_risk_pct = 0;
        ps.low_morale_days = 0;
    }
    return true;
}

void ProvinceManager::initialize_capitals(
    const geo::RealMapContext* real_ctx,
    const geo::RealScenarioPeriod* real_period) noexcept {
    if (world_ == nullptr) return;
    if (real_ctx != nullptr && real_period != nullptr && !real_ctx->cities.empty()) {
        for (const geo::ProjectedCityMarker& cm : real_ctx->cities) {
            if (cm.city_idx >= real_period->cities.size()) continue;
            const geo::GeoCity& c = real_period->cities[cm.city_idx];
            if (!c.is_national_capital) continue;
            const std::uint16_t pid = world_->province_at(cm.mx, cm.my);
            if (pid < world_->provinces.size()) {
                const std::uint8_t nid = world_->provinces[pid].nation_id;
                if (nid < nation_capitals_.size() && nation_capitals_[nid] == world::kNoProvince) {
                    nation_capitals_[nid] = pid;
                }
            }
        }
    }

    for (std::size_t nid = 0; nid < nation_capitals_.size(); ++nid) {
        ensure_valid_capital_for_nation(static_cast<std::uint8_t>(nid), true);
    }
    recompute_capital_distances();
}

void ProvinceManager::ensure_valid_capital_for_nation(
    std::uint8_t nation_id,
    bool relocate_if_missing) noexcept {
    if (world_ == nullptr || nation_id >= nation_capitals_.size()) return;
    const std::uint16_t cur = nation_capitals_[nation_id];
    if (cur < world_->provinces.size() && world_->provinces[cur].nation_id == nation_id) {
        provinces_[cur].is_capital = true;
        return;
    }
    nation_capitals_[nation_id] = world::kNoProvince;
    if (!relocate_if_missing) return;

    const world::Nation& nat = world_->nations[nation_id];
    if (nat.anchor_province_id < world_->provinces.size() &&
        world_->provinces[nat.anchor_province_id].nation_id == nation_id) {
        nation_capitals_[nation_id] = nat.anchor_province_id;
        provinces_[nat.anchor_province_id].is_capital = true;
        return;
    }
    std::uint16_t best_pid = world::kNoProvince;
    std::uint32_t best_area = 0;
    for (const std::uint16_t pid : nat.provinces) {
        if (pid < world_->provinces.size() && world_->provinces[pid].nation_id == nation_id) {
            if (world_->provinces[pid].area_pixels >= best_area) {
                best_area = world_->provinces[pid].area_pixels;
                best_pid = pid;
            }
        }
    }
    if (best_pid != world::kNoProvince) {
        nation_capitals_[nation_id] = best_pid;
        provinces_[best_pid].is_capital = true;
    }
}

std::int32_t ProvinceManager::count_active_wars(std::uint8_t nation_id) const noexcept {
    if (diplo_ == nullptr || world_ == nullptr || nation_id >= ai::kMaxAINations) return 0;
    std::int32_t wars = 0;
    const std::size_t ncount = std::min<std::size_t>(world_->nations.size(), ai::kMaxAINations);
    for (std::size_t i = 0; i < ncount; ++i) {
        if (i == nation_id) continue;
        if (diplo_->is_at_war(nation_id, static_cast<std::uint8_t>(i))) {
            ++wars;
        }
    }
    return wars;
}

std::int32_t ProvinceManager::garrison_power_in_province(
    std::uint16_t province_id,
    std::uint8_t owner) const noexcept {
    if (mil_ == nullptr) return 0;
    std::int32_t power = 0;
    for (const military::Army& a : mil_->armies()) {
        if (a.is_alive() && a.location_province == province_id && a.owner_nation == owner) {
            power += a.total_quantity() * 8;
        }
    }
    return power;
}

MoraleBreakdown ProvinceManager::evaluate_target_morale(std::uint16_t province_id) const noexcept {
    MoraleBreakdown b = {};
    if (world_ == nullptr || econ_ == nullptr || province_id >= provinces_.size()) return b;

    const world::Province& wp = world_->provinces[province_id];
    const ProvinceState& ps = provinces_[province_id];
    const std::uint8_t owner = wp.nation_id;

    b.base_core_or_occupied = (owner == ps.core_nation_id) ? 85 : 62;

    if (!ps.is_capital) {
        if (ps.capital_distance_hops < 0) {
            b.capital_distance_penalty = -config_.disconnected_capital_penalty;
        } else if (geo_scale_.is_bound_to_projection() && province_id < capital_distance_km_.size() &&
                   capital_distance_km_[province_id] >= 0.0) {
            b.capital_distance_penalty = geo::GeoScaleEngine::capital_distance_morale_penalty(
                capital_distance_km_[province_id]);
        } else {
            b.capital_distance_penalty = -std::min(
                config_.capital_distance_max_penalty,
                ps.capital_distance_hops * config_.capital_distance_penalty_per_hop);
        }
    }

    if (const auto* ne = econ_->nation_economy(owner)) {
        const auto& grain = ne->resources[static_cast<std::size_t>(economy::ResourceId::Grain)];
        const auto& fish = ne->resources[static_cast<std::size_t>(economy::ResourceId::Fish)];
        std::int32_t food_pen = 0;
        if (grain.last_deficit > 0 && fish.last_deficit > 0) {
            food_pen = -16;
        } else if (grain.last_deficit > 0 || fish.last_deficit > 0) {
            food_pen = -10;
        } else if ((grain.net_variation < 0 && grain.stock < std::max<std::int64_t>(20, grain.consumption)) ||
                   (fish.net_variation < 0 && fish.stock < std::max<std::int64_t>(20, fish.consumption))) {
            food_pen = -6;
        }
        b.food_shortage_penalty = food_pen + ne->rationing_morale_delta_day;

        const auto& coal = ne->resources[static_cast<std::size_t>(economy::ResourceId::Coal)];
        const auto& oil = ne->resources[static_cast<std::size_t>(economy::ResourceId::Oil)];
        const auto& gas = ne->resources[static_cast<std::size_t>(economy::ResourceId::Gas)];
        const auto& money = ne->resources[static_cast<std::size_t>(economy::ResourceId::Money)];
        std::int32_t em_pen = 0;
        if (coal.last_deficit > 0 || oil.last_deficit > 0 || gas.last_deficit > 0 || money.last_deficit > 0) {
            em_pen = -10;
        }
        // Impacto fiscal, de disenso civil y de escasez prolongada (con signo).
        const std::int32_t dissent_morale = (ne->ic.dissent_pct > 0) ? -std::min<std::int32_t>(10, ne->ic.dissent_pct / 4) : 0;
        b.energy_money_penalty = em_pen + ne->tax_morale_delta_day + ne->shortage_morale_penalty_day + dissent_morale;
    }

    const std::int32_t wars = count_active_wars(owner);
    b.war_weariness_penalty = -std::min(12, wars * 3);
    b.occupation_shock_penalty = -std::min(20, ps.recent_occupation_days * 4);

    const std::int32_t g_power = garrison_power_in_province(province_id, owner);
    if (ps.morale < 45 && g_power >= 24) {
        b.garrison_effect = std::min(12, g_power / 8);
    } else if (owner != ps.core_nation_id && g_power < 16) {
        b.garrison_effect = -4;
    }

    std::int32_t bld = 0;
    if (const auto* fort = find_building_by_type(province_id, BuildingType::Fortress)) {
        if (fort->is_active()) {
            bld += (static_cast<std::int32_t>(fort->level) *
                    building_spec(BuildingType::Fortress).target_morale_bonus_per_level *
                    fort->integrity_pct) / 100;
        }
    }
    if (building_level(province_id, BuildingType::Railroad) > 0U) {
        bld += building_spec(BuildingType::Railroad).target_morale_bonus_per_level;
    }
    if (building_level(province_id, BuildingType::Harbor) > 0U) {
        bld += building_spec(BuildingType::Harbor).target_morale_bonus_per_level;
    }
    if (ps.is_capital) {
        bld += 5;
    }
    b.building_bonus = bld;

    if (!wp.neighbors.empty()) {
        std::int32_t sum_diff = 0;
        std::int32_t cnt = 0;
        for (const auto& nb : wp.neighbors) {
            if (nb.province_id < provinces_.size()) {
                sum_diff += provinces_[nb.province_id].morale - ps.morale;
                ++cnt;
            }
        }
        if (cnt > 0) {
            b.neighbor_pull = clamp_i32((sum_diff / cnt) / 6, -5, 5);
        }
    }

    const std::int32_t raw = b.base_core_or_occupied + b.capital_distance_penalty +
                             b.food_shortage_penalty + b.energy_money_penalty +
                             b.war_weariness_penalty + b.occupation_shock_penalty +
                             b.garrison_effect + b.building_bonus + b.neighbor_pull;
    b.clamped_target = clamp_i32(raw, 5, 100);
    return b;
}

void ProvinceManager::schedule_next_morale_cycle(simulation::WorldTime from_time) noexcept {
    if (sim_ == nullptr) return;
    const std::int64_t interval = config_.morale_cycle_seconds;
    const simulation::WorldTime next_time = ((from_time / interval) + 1) * interval;
    const std::uint64_t cycle_id = next_morale_cycle_++;
    diagnostics_.next_morale_event_id = sim_->schedule_event(
        next_time,
        kProvinceMoraleCycleEvent,
        kProvinceSubsystemId,
        18,
        cycle_id,
        interval,
        "Moral provincial");
    diagnostics_.next_morale_time = next_time;
}

void ProvinceManager::schedule_next_hourly_morale(simulation::WorldTime from_time) noexcept {
    if (sim_ == nullptr || !config_.enable_hourly_morale) return;
    const std::int64_t interval = std::max<std::int64_t>(60, config_.hourly_morale_interval_seconds);
    const simulation::WorldTime next_time = ((from_time / interval) + 1) * interval;
    const std::uint64_t hour_id = next_morale_hour_++;
    sim_->schedule_event(
        next_time,
        kProvinceMoraleHourlyEvent,
        kProvinceSubsystemId,
        17,
        hour_id,
        interval,
        "Moral provincial horaria");
}

void ProvinceManager::handle_build_complete(
    const simulation::SimulationEvent& ev,
    simulation::WorldTime now) noexcept {
    const std::uint16_t pid = static_cast<std::uint16_t>(ev.payload_a & 0xFFFFU);
    const std::uint8_t parcel = static_cast<std::uint8_t>((ev.payload_a >> 16U) & 0xFFU);
    if (world_ == nullptr || pid >= provinces_.size() || parcel == 0U || parcel >= kMaxProvinceParcels) {
        return;
    }
    ProvinceState& ps = provinces_[pid];
    ProvinceBuildingSlot& sl = ps.slots[parcel];
    if (!sl.is_busy() || sl.event_token != ev.payload_b) {
        return;
    }

    const BuildingState prev_state = sl.state;
    sl.active_event_id = simulation::kInvalidEventId;
    sl.build_complete_time = 0;
    sl.paid_cost = {};

    if (prev_state == BuildingState::Repairing) {
        sl.integrity_pct = 100;
        if (!sl.enabled) {
            sl.state = BuildingState::Disabled;
        } else if (sl.auto_suspended) {
            sl.state = BuildingState::Suspended;
        } else {
            sl.state = BuildingState::Operational;
        }
        ++diagnostics_.buildings_repaired;
        record_incident(now, pid, parcel, sl.type,
                        BuildingIncidentKind::Repaired, 100, "Reparación completada");
        record_event(now, pid, world_->provinces[pid].nation_id, false,
                     "Reparación completada: %s en %s",
                     building_name_es(sl.type), world_->provinces[pid].name.c_str());
        set_status_message("%s reparado en %s.",
                           building_name_es(sl.type), world_->provinces[pid].name.c_str());
    } else {
        sl.level = std::max<std::uint8_t>(1U, sl.target_level);
        sl.integrity_pct = 100;
        sl.enabled = true;
        sl.auto_suspended = false;
        sl.state = BuildingState::Operational;
        if (sl.type == BuildingType::Railroad && mil_ != nullptr) {
            mil_->grant_infrastructure_direct(pid, true, building_level(pid, BuildingType::Harbor) > 0U);
        } else if (sl.type == BuildingType::Harbor && mil_ != nullptr) {
            mil_->grant_infrastructure_direct(pid, building_level(pid, BuildingType::Railroad) > 0U, true);
        }
        const BuildingSpec& spec = building_spec(sl.type);
        if (spec.flat_morale_on_complete > 0) {
            ps.morale = clamp_i32(ps.morale + spec.flat_morale_on_complete, 0, 100);
        }
        ++diagnostics_.buildings_completed;
        record_event(now, pid, world_->provinces[pid].nation_id, false,
                     "Finalizado: %s Nv %u en %s",
                     building_name_es(sl.type), static_cast<unsigned>(sl.level),
                     world_->provinces[pid].name.c_str());
        set_status_message("%s (Nv %u) operativo en %s.",
                           building_name_es(sl.type), static_cast<unsigned>(sl.level),
                           world_->provinces[pid].name.c_str());
    }

    recompute_capital_distances();
    ps.morale_factors = evaluate_target_morale(pid);
    ps.target_morale = ps.morale_factors.clamped_target;
    sync_all_province_effects();
    promote_construction_queue(pid, now);
}

void ProvinceManager::promote_construction_queue(std::uint16_t province_id, simulation::WorldTime now) noexcept {
    if (world_ == nullptr || sim_ == nullptr || province_id >= provinces_.size()) return;
    ProvinceState& ps = provinces_[province_id];
    const std::uint8_t owner = world_->provinces[province_id].nation_id;

    while (!ps.construction_queue.empty() && !has_active_construction(province_id)) {
        const QueuedConstruction qc = ps.construction_queue.front();
        ps.construction_queue.erase(ps.construction_queue.begin());
        if (qc.parcel_index == 0U || qc.parcel_index >= kMaxProvinceParcels) {
            if (econ_ != nullptr) econ_->refund_resources(owner, qc.paid_cost, now);
            continue;
        }

        ProvinceBuildingSlot& sl = ps.slots[qc.parcel_index];
        const BuildingSpec& spec = building_spec(qc.type);

        // Validar que el elemento en cola siga siendo aplicable; si no, reembolsar y seguir con el siguiente.
        if (qc.kind == ConstructionOrderKind::Repair) {
            if (!sl.occupied || sl.level == 0U || sl.integrity_pct >= 100 || sl.state == BuildingState::Destroyed) {
                if (econ_ != nullptr) econ_->refund_resources(owner, qc.paid_cost, now);
                continue;
            }
        } else if (qc.kind == ConstructionOrderKind::BuildNew) {
            if (sl.occupied) {
                if (econ_ != nullptr) econ_->refund_resources(owner, qc.paid_cost, now);
                continue;
            }
        } else if (qc.kind == ConstructionOrderKind::Upgrade) {
            if (!sl.occupied || sl.level == 0U || sl.level >= spec.max_level || sl.state == BuildingState::Destroyed) {
                if (econ_ != nullptr) econ_->refund_resources(owner, qc.paid_cost, now);
                continue;
            }
        }

        const std::int64_t dur = std::max<std::int64_t>(60, qc.duration_seconds);
        if (qc.kind == ConstructionOrderKind::BuildNew && spec.delegates_to_military_infra && mil_ != nullptr) {
            const auto infra_kind = (qc.type == BuildingType::Railroad)
                ? military::InfrastructureType::Railroad
                : military::InfrastructureType::Harbor;
            if (mil_->start_delegated_infra_from_queue(owner, province_id, infra_kind, dur).is_ok()) {
                sync_infrastructure_from_military(province_id);
                sl.paid_cost = qc.paid_cost;
                sl.build_start_time = now;
                record_event(now, province_id, owner, false,
                             "Cola iniciada: %s en %s",
                             building_name_es(qc.type), world_->provinces[province_id].name.c_str());
                return;
            }
            if (econ_ != nullptr) econ_->refund_resources(owner, qc.paid_cost, now);
            continue;
        }

        sl.occupied = true;
        sl.type = qc.type;
        if (qc.kind == ConstructionOrderKind::Repair) {
            sl.state = BuildingState::Repairing;
            sl.target_level = sl.level;
        } else {
            sl.state = BuildingState::UnderConstruction;
            sl.target_level = std::max<std::uint8_t>(1U, qc.target_level);
        }
        sl.build_start_time = now;
        sl.build_complete_time = now + dur;
        sl.paid_cost = qc.paid_cost;
        sl.event_token = next_event_token_++;
        sl.active_event_id = sim_->schedule_in(
            dur,
            kProvinceBuildCompleteEvent,
            kProvinceSubsystemId,
            14,
            static_cast<std::uint64_t>(province_id) | (static_cast<std::uint64_t>(qc.parcel_index) << 16U),
            sl.event_token,
            "Obra de cola");
        record_event(now, province_id, owner, false,
                     "Cola iniciada: %s Nv %u en %s",
                     building_name_es(sl.type), static_cast<unsigned>(sl.target_level),
                     world_->provinces[province_id].name.c_str());
        return;
    }
}

void ProvinceManager::refund_fraction(
    std::uint8_t nation_id,
    const std::array<std::int64_t, economy::kResourceCount>& paid,
    std::int32_t pct,
    simulation::WorldTime now) noexcept {
    if (econ_ == nullptr || pct <= 0) return;
    const std::int32_t c = clamp_i32(pct, 0, 100);
    std::array<std::int64_t, economy::kResourceCount> out = {};
    for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
        out[r] = (paid[r] * static_cast<std::int64_t>(c)) / 100LL;
    }
    econ_->refund_resources(nation_id, out, now);
}

void ProvinceManager::trigger_revolt_if_needed(ProvinceState& ps, simulation::WorldTime now) noexcept {
    if (world_ == nullptr || sim_ == nullptr || econ_ == nullptr) return;
    const std::uint16_t pid = ps.province_id;
    const std::uint8_t owner = world_->provinces[pid].nation_id;
    if (owner >= world_->nations.size()) return;

    const std::int32_t g_power = garrison_power_in_province(pid, owner);
    const double revolt_pct = evaluate_revolt_chance_pct(pid, static_cast<double>(g_power) / 3.0);
    ps.revolt_risk_pct = clamp_i32(static_cast<std::int32_t>(std::lround(revolt_pct)), 0, 95);

    if (ps.low_morale_days < config_.revolt_min_consecutive_days || ps.revolt_risk_pct <= 0) {
        return;
    }
    // No provocar revuelta si es la última provincia de la nación o hay batalla activa.
    if (world_->nations[owner].provinces.size() <= 1U) {
        return;
    }
    const std::uint32_t roll = sim_->rng().next_bounded(100U);
    if (static_cast<std::int32_t>(roll) >= ps.revolt_risk_pct) {
        return;
    }

    // Determinar nación receptora de la revuelta (nación de origen si distinta, o vecino más cercano).
    std::uint8_t new_owner = world::kNoNation;
    if (ps.core_nation_id != owner && ps.core_nation_id < world_->nations.size() &&
        !world_->nations[ps.core_nation_id].provinces.empty()) {
        new_owner = ps.core_nation_id;
    } else {
        for (const auto& nb : world_->provinces[pid].neighbors) {
            if (nb.province_id < world_->provinces.size()) {
                const std::uint8_t cand = world_->provinces[nb.province_id].nation_id;
                if (cand != owner && cand < world_->nations.size()) {
                    new_owner = cand;
                    break;
                }
            }
        }
    }
    if (new_owner >= world_->nations.size() || new_owner == owner) {
        return;
    }

    // Aplicar cambio de lealtad por revuelta popular.
    world::Province& wp = world_->provinces[pid];
    auto& old_list = world_->nations[owner].provinces;
    old_list.erase(std::remove(old_list.begin(), old_list.end(), pid), old_list.end());
    wp.nation_id = new_owner;
    world_->nations[new_owner].provinces.push_back(pid);
    econ_->transfer_province_owner(pid, new_owner, now);
    if (mil_ != nullptr) {
        mil_->cancel_invalid_neutral_transits_to(pid, new_owner);
    }

    ps.morale = 46;
    ps.low_morale_days = 0;
    ps.revolt_risk_pct = 0;
    ps.recent_occupation_days = 2;
    ++diagnostics_.revolts_triggered;

    if (nation_capitals_[owner] == pid) {
        ps.is_capital = false;
        nation_capitals_[owner] = world::kNoProvince;
        ensure_valid_capital_for_nation(owner, true);
    }
    recompute_capital_distances();
    record_event(now, pid, owner, true,
                 "¡Revuelta en %s! Se une a %s",
                 wp.name.c_str(), world_->nations[new_owner].name.c_str());
    set_status_message("¡Revuelta en %s por baja moral!", wp.name.c_str());
}

void ProvinceManager::cancel_slot_event(ProvinceBuildingSlot& slot) noexcept {
    if (sim_ != nullptr && slot.active_event_id != simulation::kInvalidEventId) {
        sim_->cancel_event(slot.active_event_id);
    }
    slot.active_event_id = simulation::kInvalidEventId;
    ++slot.event_token;
}

void ProvinceManager::record_event(
    simulation::WorldTime now,
    std::uint16_t province_id,
    std::uint8_t nation_id,
    bool is_warning,
    const char* fmt,
    ...) noexcept {
    ProvinceEventRecord& rec = log_[log_head_];
    rec.world_time = now;
    rec.province_id = province_id;
    rec.nation_id = nation_id;
    rec.is_warning = is_warning;
    std::va_list args;
    va_start(args, fmt);
    std::vsnprintf(rec.text, sizeof(rec.text), fmt, args);
    va_end(args);
    log_head_ = (log_head_ + 1U) % kMoraleEventLogCapacity;
    if (log_count_ < kMoraleEventLogCapacity) {
        ++log_count_;
    }
}

void ProvinceManager::record_incident(
    simulation::WorldTime now,
    std::uint16_t province_id,
    std::uint8_t parcel_index,
    BuildingType type,
    BuildingIncidentKind kind,
    std::int32_t integrity_after_pct,
    const char* reason_es) noexcept {
    BuildingIncidentRecord& rec = incidents_[incident_head_];
    rec.world_time = now;
    rec.province_id = province_id;
    rec.parcel_index = parcel_index;
    rec.building_type = type;
    rec.kind = kind;
    rec.integrity_after_pct = integrity_after_pct;
    std::snprintf(rec.reason, sizeof(rec.reason), "%s", (reason_es != nullptr) ? reason_es : "");
    incident_head_ = (incident_head_ + 1U) % kBuildingIncidentLogCapacity;
    if (incident_count_ < kBuildingIncidentLogCapacity) {
        ++incident_count_;
    }
    if (province_id < provinces_.size() && parcel_index < kMaxProvinceParcels) {
        ProvinceBuildingSlot& sl = provinces_[province_id].slots[parcel_index];
        sl.last_incident_time = now;
        std::snprintf(sl.last_incident_reason, sizeof(sl.last_incident_reason), "%s",
                      (reason_es != nullptr) ? reason_es : "");
    }
}

void ProvinceManager::set_status_message(const char* fmt, ...) noexcept {
    std::va_list args;
    va_start(args, fmt);
    std::vsnprintf(last_message_, sizeof(last_message_), fmt, args);
    va_end(args);
}

bool ProvinceManager::export_binary(std::vector<std::uint8_t>& out) const noexcept {
    try {
        out.clear();
        persistence::BinaryWriter w(out);
        w.write_u32(2U); // schema PRV1 v2 (gestión operativa e incidentes persistentes)

        w.write_u32(static_cast<std::uint32_t>(nation_capitals_.size()));
        for (const std::uint16_t cap : nation_capitals_) {
            w.write_u16(cap);
        }

        w.write_u32(static_cast<std::uint32_t>(base_geo_modifier_pct_.size()));
        for (const std::int32_t m : base_geo_modifier_pct_) {
            w.write_i32(m);
        }

        w.write_u32(static_cast<std::uint32_t>(provinces_.size()));
        for (const ProvinceState& ps : provinces_) {
            w.write_u16(ps.province_id);
            w.write_u8(ps.core_nation_id);
            w.write_bool(ps.is_capital);
            w.write_i32(ps.capital_distance_hops);
            w.write_bool(ps.capital_link_by_rail);
            w.write_i32(ps.morale);
            w.write_i32(ps.target_morale);
            w.write_i32(ps.morale_delta);
            w.write_i32(ps.low_morale_days);
            w.write_i32(ps.recent_occupation_days);
            w.write_i32(ps.revolt_risk_pct);
            w.write_i32(ps.morale_factors.base_core_or_occupied);
            w.write_i32(ps.morale_factors.capital_distance_penalty);
            w.write_i32(ps.morale_factors.food_shortage_penalty);
            w.write_i32(ps.morale_factors.energy_money_penalty);
            w.write_i32(ps.morale_factors.war_weariness_penalty);
            w.write_i32(ps.morale_factors.occupation_shock_penalty);
            w.write_i32(ps.morale_factors.garrison_effect);
            w.write_i32(ps.morale_factors.building_bonus);
            w.write_i32(ps.morale_factors.neighbor_pull);
            w.write_i32(ps.morale_factors.clamped_target);

            for (std::size_t s = 0; s < kMaxProvinceParcels; ++s) {
                const ProvinceBuildingSlot& sl = ps.slots[s];
                w.write_u32(sl.unique_id);
                w.write_u16(sl.province_id);
                w.write_u8(sl.parcel_index);
                w.write_bool(sl.occupied);
                w.write_u8(static_cast<std::uint8_t>(sl.type));
                w.write_u8(sl.level);
                w.write_u8(sl.target_level);
                w.write_i32(sl.integrity_pct);
                w.write_u8(static_cast<std::uint8_t>(sl.state));
                w.write_i64(sl.build_start_time);
                w.write_i64(sl.build_complete_time);
                w.write_u64(sl.active_event_id);
                w.write_i64(sl.event_token);
                w.write_bool(sl.enabled);
                w.write_bool(sl.auto_suspended);
                w.write_u16(sl.damage_events);
                w.write_u16(sl.sabotage_events);
                w.write_u16(sl.times_destroyed);
                w.write_i64(sl.last_incident_time);
                w.write_fixed_cstr(sl.last_incident_reason, sizeof(sl.last_incident_reason));
                for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
                    w.write_i64(sl.paid_cost[r]);
                }
            }

            w.write_u32(static_cast<std::uint32_t>(ps.construction_queue.size()));
            for (const QueuedConstruction& qc : ps.construction_queue) {
                w.write_u32(qc.queue_id);
                w.write_u16(qc.province_id);
                w.write_u8(qc.parcel_index);
                w.write_u8(static_cast<std::uint8_t>(qc.type));
                w.write_u8(static_cast<std::uint8_t>(qc.kind));
                w.write_u8(qc.target_level);
                w.write_i64(qc.duration_seconds);
                for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
                    w.write_i64(qc.paid_cost[r]);
                }
            }
        }

        w.write_u32(next_queue_id_);
        w.write_i64(next_event_token_);
        w.write_u64(next_morale_cycle_);

        w.write_u64(diagnostics_.morale_cycles_processed);
        w.write_u64(diagnostics_.buildings_completed);
        w.write_u64(diagnostics_.buildings_cancelled);
        w.write_u64(diagnostics_.buildings_repaired);
        w.write_u64(diagnostics_.buildings_demolished);
        w.write_u64(diagnostics_.revolts_triggered);
        w.write_u64(diagnostics_.capitals_moved);
        w.write_u64(diagnostics_.battle_damages_applied);
        w.write_u64(diagnostics_.next_morale_event_id);
        w.write_i64(diagnostics_.next_morale_time);

        w.write_u32(static_cast<std::uint32_t>(log_head_));
        w.write_u32(static_cast<std::uint32_t>(log_count_));
        for (std::size_t i = 0; i < kMoraleEventLogCapacity; ++i) {
            const ProvinceEventRecord& rec = log_[i];
            w.write_i64(rec.world_time);
            w.write_u16(rec.province_id);
            w.write_u8(rec.nation_id);
            w.write_bool(rec.is_warning);
            w.write_fixed_cstr(rec.text, sizeof(rec.text));
        }
        w.write_u64(diagnostics_.buildings_disabled);
        w.write_u64(diagnostics_.buildings_suspended);
        w.write_u64(diagnostics_.buildings_reactivated);
        w.write_u64(diagnostics_.buildings_destroyed);
        w.write_u64(diagnostics_.buildings_sabotaged);
        w.write_u32(static_cast<std::uint32_t>(incident_head_));
        w.write_u32(static_cast<std::uint32_t>(incident_count_));
        for (std::size_t i = 0; i < kBuildingIncidentLogCapacity; ++i) {
            const BuildingIncidentRecord& ir = incidents_[i];
            w.write_i64(ir.world_time);
            w.write_u16(ir.province_id);
            w.write_u8(ir.parcel_index);
            w.write_u8(static_cast<std::uint8_t>(ir.building_type));
            w.write_u8(static_cast<std::uint8_t>(ir.kind));
            w.write_i32(ir.integrity_after_pct);
            w.write_fixed_cstr(ir.reason, sizeof(ir.reason));
        }
        w.write_fixed_cstr(last_message_, sizeof(last_message_));
        w.write_u64(next_morale_hour_);
        w.write_u32(morale_hourly_ticks_in_cycle_);
        w.write_u32(static_cast<std::uint32_t>(morale_hourly_rem_.size()));
        for (std::int32_t rem : morale_hourly_rem_) {
            w.write_i32(rem);
        }
        return true;
    } catch (...) {
        return false;
    }
}

bool ProvinceManager::import_binary(const std::uint8_t* data, std::size_t size) noexcept {
    if (data == nullptr || size == 0U) return false;
    try {
        persistence::BinaryReader r(data, size);
        std::uint32_t schema = 0;
        if (!r.read_u32(schema) || (schema != 1U && schema != 2U)) return false;

        std::uint32_t cap_count = 0;
        if (!r.read_u32(cap_count) || cap_count > 256U) return false;
        std::vector<std::uint16_t> caps(cap_count);
        for (std::uint32_t i = 0; i < cap_count; ++i) {
            if (!r.read_u16(caps[i])) return false;
        }

        std::uint32_t geo_count = 0;
        if (!r.read_u32(geo_count) || geo_count > 10000U) return false;
        std::vector<std::int32_t> geo_mods(geo_count);
        for (std::uint32_t i = 0; i < geo_count; ++i) {
            if (!r.read_i32(geo_mods[i])) return false;
        }

        std::uint32_t pcount = 0;
        if (!r.read_u32(pcount) || pcount > 10000U) return false;
        std::vector<ProvinceState> provs(pcount);
        for (std::uint32_t i = 0; i < pcount; ++i) {
            ProvinceState& ps = provs[i];
            if (!r.read_u16(ps.province_id) || !r.read_u8(ps.core_nation_id) ||
                !r.read_bool(ps.is_capital) || !r.read_i32(ps.capital_distance_hops) ||
                !r.read_bool(ps.capital_link_by_rail) || !r.read_i32(ps.morale) ||
                !r.read_i32(ps.target_morale) || !r.read_i32(ps.morale_delta) ||
                !r.read_i32(ps.low_morale_days) || !r.read_i32(ps.recent_occupation_days) ||
                !r.read_i32(ps.revolt_risk_pct) ||
                !r.read_i32(ps.morale_factors.base_core_or_occupied) ||
                !r.read_i32(ps.morale_factors.capital_distance_penalty) ||
                !r.read_i32(ps.morale_factors.food_shortage_penalty) ||
                !r.read_i32(ps.morale_factors.energy_money_penalty) ||
                !r.read_i32(ps.morale_factors.war_weariness_penalty) ||
                !r.read_i32(ps.morale_factors.occupation_shock_penalty) ||
                !r.read_i32(ps.morale_factors.garrison_effect) ||
                !r.read_i32(ps.morale_factors.building_bonus) ||
                !r.read_i32(ps.morale_factors.neighbor_pull) ||
                !r.read_i32(ps.morale_factors.clamped_target)) {
                return false;
            }
            ps.morale = clamp_i32(ps.morale, 0, 100);
            ps.target_morale = clamp_i32(ps.target_morale, 0, 100);

            for (std::size_t s = 0; s < kMaxProvinceParcels; ++s) {
                ProvinceBuildingSlot& sl = ps.slots[s];
                std::uint8_t type_u8 = 0, state_u8 = 0;
                if (!r.read_u32(sl.unique_id) || !r.read_u16(sl.province_id) ||
                    !r.read_u8(sl.parcel_index) || !r.read_bool(sl.occupied) ||
                    !r.read_u8(type_u8) || !r.read_u8(sl.level) || !r.read_u8(sl.target_level) ||
                    !r.read_i32(sl.integrity_pct) || !r.read_u8(state_u8) ||
                    !r.read_i64(sl.build_start_time) || !r.read_i64(sl.build_complete_time) ||
                    !r.read_u64(sl.active_event_id) || !r.read_i64(sl.event_token)) {
                    return false;
                }
                sl.type = (type_u8 < kBuildingTypeCount) ? static_cast<BuildingType>(type_u8) : BuildingType::RecruitingOffice;
                sl.state = (state_u8 <= static_cast<std::uint8_t>(BuildingState::Destroyed))
                    ? static_cast<BuildingState>(state_u8) : BuildingState::Empty;
                sl.integrity_pct = clamp_i32(sl.integrity_pct, 0, 100);
                if (schema >= 2U) {
                    if (!r.read_bool(sl.enabled) || !r.read_bool(sl.auto_suspended) ||
                        !r.read_u16(sl.damage_events) || !r.read_u16(sl.sabotage_events) ||
                        !r.read_u16(sl.times_destroyed) || !r.read_i64(sl.last_incident_time) ||
                        !r.read_fixed_cstr(sl.last_incident_reason, sizeof(sl.last_incident_reason))) {
                        return false;
                    }
                } else {
                    sl.enabled = (sl.state != BuildingState::Disabled && sl.state != BuildingState::Destroyed);
                    sl.auto_suspended = (sl.state == BuildingState::Suspended);
                }
                for (std::size_t ri = 0; ri < economy::kResourceCount; ++ri) {
                    if (!r.read_i64(sl.paid_cost[ri])) return false;
                }
            }

            std::uint32_t qcount = 0;
            if (!r.read_u32(qcount) || qcount > 64U) return false;
            ps.construction_queue.resize(qcount);
            for (std::uint32_t qi = 0; qi < qcount; ++qi) {
                QueuedConstruction& qc = ps.construction_queue[qi];
                std::uint8_t type_u8 = 0, kind_u8 = 0;
                if (!r.read_u32(qc.queue_id) || !r.read_u16(qc.province_id) ||
                    !r.read_u8(qc.parcel_index) || !r.read_u8(type_u8) ||
                    !r.read_u8(kind_u8) || !r.read_u8(qc.target_level) ||
                    !r.read_i64(qc.duration_seconds)) {
                    return false;
                }
                qc.type = (type_u8 < kBuildingTypeCount) ? static_cast<BuildingType>(type_u8) : BuildingType::RecruitingOffice;
                qc.kind = (kind_u8 <= static_cast<std::uint8_t>(ConstructionOrderKind::Repair))
                    ? static_cast<ConstructionOrderKind>(kind_u8) : ConstructionOrderKind::BuildNew;
                for (std::size_t ri = 0; ri < economy::kResourceCount; ++ri) {
                    if (!r.read_i64(qc.paid_cost[ri])) return false;
                }
            }
        }

        std::uint32_t nqid = 1U;
        std::int64_t netok = 1LL;
        std::uint64_t nmcyc = 1ULL;
        if (!r.read_u32(nqid) || !r.read_i64(netok) || !r.read_u64(nmcyc)) return false;

        ProvinceDiagnostics diag = {};
        if (!r.read_u64(diag.morale_cycles_processed) || !r.read_u64(diag.buildings_completed) ||
            !r.read_u64(diag.buildings_cancelled) || !r.read_u64(diag.buildings_repaired) ||
            !r.read_u64(diag.buildings_demolished) || !r.read_u64(diag.revolts_triggered) ||
            !r.read_u64(diag.capitals_moved) || !r.read_u64(diag.battle_damages_applied) ||
            !r.read_u64(diag.next_morale_event_id) || !r.read_i64(diag.next_morale_time)) {
            return false;
        }

        std::uint32_t lh = 0, lc = 0;
        if (!r.read_u32(lh) || !r.read_u32(lc) ||
            lh >= kMoraleEventLogCapacity || lc > kMoraleEventLogCapacity) {
            return false;
        }
        std::array<ProvinceEventRecord, kMoraleEventLogCapacity> log_buf = {};
        for (std::size_t i = 0; i < kMoraleEventLogCapacity; ++i) {
            ProvinceEventRecord& rec = log_buf[i];
            if (!r.read_i64(rec.world_time) || !r.read_u16(rec.province_id) ||
                !r.read_u8(rec.nation_id) || !r.read_bool(rec.is_warning) ||
                !r.read_fixed_cstr(rec.text, sizeof(rec.text))) {
                return false;
            }
        }
        std::uint32_t ih = 0, ic = 0;
        std::array<BuildingIncidentRecord, kBuildingIncidentLogCapacity> inc_buf = {};
        if (schema >= 2U) {
            if (!r.read_u64(diag.buildings_disabled) || !r.read_u64(diag.buildings_suspended) ||
                !r.read_u64(diag.buildings_reactivated) || !r.read_u64(diag.buildings_destroyed) ||
                !r.read_u64(diag.buildings_sabotaged) ||
                !r.read_u32(ih) || !r.read_u32(ic) ||
                ih >= kBuildingIncidentLogCapacity || ic > kBuildingIncidentLogCapacity) {
                return false;
            }
            for (std::size_t i = 0; i < kBuildingIncidentLogCapacity; ++i) {
                BuildingIncidentRecord& ir = inc_buf[i];
                std::uint8_t bt_u8 = 0, kd_u8 = 0;
                if (!r.read_i64(ir.world_time) || !r.read_u16(ir.province_id) ||
                    !r.read_u8(ir.parcel_index) || !r.read_u8(bt_u8) || !r.read_u8(kd_u8) ||
                    !r.read_i32(ir.integrity_after_pct) ||
                    !r.read_fixed_cstr(ir.reason, sizeof(ir.reason))) {
                    return false;
                }
                ir.building_type = (bt_u8 < kBuildingTypeCount) ? static_cast<BuildingType>(bt_u8) : BuildingType::RecruitingOffice;
                ir.kind = (kd_u8 <= static_cast<std::uint8_t>(BuildingIncidentKind::Rebuilt))
                    ? static_cast<BuildingIncidentKind>(kd_u8) : BuildingIncidentKind::BattleDamage;
            }
        }
        char lmsg[128] = {};
        if (!r.read_fixed_cstr(lmsg, sizeof(lmsg))) return false;

        std::uint64_t nmhour = 1ULL;
        std::uint32_t mhticks = 0U;
        std::vector<std::int32_t> mhrem(provs.size(), 0);
        if (r.remaining() >= 16U) {
            std::uint32_t rem_count = 0U;
            if (!r.read_u64(nmhour) || !r.read_u32(mhticks) || !r.read_u32(rem_count) ||
                rem_count > 10000U || r.remaining() < static_cast<std::size_t>(rem_count) * 4U) {
                return false;
            }
            mhrem.assign(rem_count, 0);
            for (std::uint32_t i = 0; i < rem_count; ++i) {
                if (!r.read_i32(mhrem[i])) return false;
            }
        }

        nation_capitals_ = std::move(caps);
        base_geo_modifier_pct_ = std::move(geo_mods);
        provinces_ = std::move(provs);
        capital_distance_km_.assign(provinces_.size(), -1.0);
        if (world_ != nullptr) {
            recompute_capital_distances();
        }
        next_queue_id_ = nqid;
        next_event_token_ = netok;
        next_morale_cycle_ = nmcyc;
        next_morale_hour_ = nmhour;
        morale_hourly_ticks_in_cycle_ = mhticks;
        morale_hourly_rem_ = std::move(mhrem);
        if (morale_hourly_rem_.size() != provinces_.size()) {
            morale_hourly_rem_.resize(provinces_.size(), 0);
        }
        diagnostics_ = diag;
        log_ = log_buf;
        log_head_ = lh;
        log_count_ = lc;
        incidents_ = inc_buf;
        incident_head_ = ih;
        incident_count_ = ic;
        std::memcpy(last_message_, lmsg, sizeof(last_message_));
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace engine::province
