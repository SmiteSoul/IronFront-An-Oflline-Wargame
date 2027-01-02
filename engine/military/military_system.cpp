#include "engine/military/military_system.hpp"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <limits>
#include <queue>
#include <utility>

#include "engine/persistence/binary_codec.hpp"
#include "engine/time/clock.hpp"

namespace engine::military {

namespace {

inline std::uint64_t fnv1a_mix(std::uint64_t hash, std::uint64_t value) noexcept {
    constexpr std::uint64_t kPrime = 1099511628211ULL;
    for (int i = 0; i < 8; ++i) {
        const std::uint8_t byte = static_cast<std::uint8_t>((value >> (i * 8)) & 0xFFULL);
        hash ^= static_cast<std::uint64_t>(byte);
        hash *= kPrime;
    }
    return hash;
}

inline float province_dist_px(const world::WorldMap& world, std::uint16_t a, std::uint16_t b) noexcept {
    if (a >= world.provinces.size() || b >= world.provinces.size()) {
        return 0.0f;
    }
    const float dx = world.provinces[b].center_x - world.provinces[a].center_x;
    const float dy = world.provinces[b].center_y - world.provinces[a].center_y;
    return std::sqrt(dx * dx + dy * dy);
}

inline std::int32_t clamp_i32(std::int32_t v, std::int32_t lo, std::int32_t hi) noexcept {
    return std::max(lo, std::min(hi, v));
}

inline const char* default_army_prefix(UnitDomain domain) noexcept {
    switch (domain) {
        case UnitDomain::Land:  return "Ejército";
        case UnitDomain::Naval: return "Flota";
        case UnitDomain::Air:   return "Escuadra";
        default:                return "Fuerza";
    }
}

bool army_is_submarine_only(const Army& army) noexcept {
    bool found_any = false;
    for (const UnitGroup& g : army.units) {
        if (g.quantity > 0 && g.hp_total > 0) {
            found_any = true;
            if (g.type != UnitType::Submarine) {
                return false;
            }
        }
    }
    return found_any;
}

bool army_is_transport_only(const Army& army) noexcept {
    bool found_any = false;
    for (const UnitGroup& g : army.units) {
        if (g.quantity > 0 && g.hp_total > 0) {
            found_any = true;
            if (g.type != UnitType::Transport) {
                return false;
            }
        }
    }
    return found_any;
}

bool army_has_warship(const Army& army) noexcept {
    for (const UnitGroup& g : army.units) {
        if (g.quantity > 0 && g.hp_total > 0) {
            if (g.type == UnitType::Submarine ||
                g.type == UnitType::Cruiser ||
                g.type == UnitType::Battleship) {
                return true;
            }
        }
    }
    return false;
}

std::int32_t compute_stack_efficiency(const MilitaryConfig& cfg, std::int32_t qty) noexcept {
    if (qty <= 0 || qty <= cfg.stack_full_efficiency_units) {
        return 100;
    }
    const std::int32_t full_n = cfg.stack_full_efficiency_units;
    const std::int32_t zero_n = cfg.stack_zero_efficiency_units;
    if (zero_n <= full_n) {
        return 100;
    }
    // Regla canónica Supremacy 1914 (20/50):
    // - Unidades 1..20: 100 % de daño marginal.
    // - Unidades 21..50: la contribución marginal decae linealmente de 100 % a 0 %.
    // - Unidades 51+: 0 % de daño adicional (solo absorben HP como escudo humano).
    const std::int32_t span = zero_n - full_n;
    const std::int32_t over = std::min<std::int32_t>(qty - full_n, span);
    const double marginal_sum =
        static_cast<double>(over) -
        (static_cast<double>(over) * static_cast<double>(over + 1)) /
            (2.0 * static_cast<double>(span));
    const double effective_units = static_cast<double>(full_n) + marginal_sum;
    const double avg_pct = (effective_units * 100.0) / static_cast<double>(qty);
    return clamp_i32(static_cast<std::int32_t>(std::lround(avg_pct)), 1, 100);
}

float army_slowest_speed(const MilitaryConfig& cfg, const Army& army) noexcept {
    float slowest = std::numeric_limits<float>::max();
    for (const UnitGroup& g : army.units) {
        if (g.quantity <= 0 || g.hp_total <= 0) {
            continue;
        }
        const float spd = unit_def(cfg, g.type).speed_px_per_hour;
        if (spd > 0.0f && spd < slowest) {
            slowest = spd;
        }
    }
    return (slowest == std::numeric_limits<float>::max()) ? 0.0f : slowest;
}

float army_slowest_kmh(const geo::GeoScaleEngine& scale, const Army& army) noexcept {
    float slowest = std::numeric_limits<float>::max();
    for (const UnitGroup& g : army.units) {
        if (g.quantity <= 0 || g.hp_total <= 0) {
            continue;
        }
        const geo::UnitMetricSpec spec = scale.unit_metrics(g.type);
        const float spd = (army.domain == UnitDomain::Naval) ? spec.water_speed_kmh : spec.land_speed_kmh;
        if (spd > 0.0f && spd < slowest) {
            slowest = spd;
        }
    }
    return (slowest == std::numeric_limits<float>::max()) ? 0.0f : slowest;
}

std::int32_t army_max_range_hops(const MilitaryConfig& cfg, const Army& army) noexcept {
    std::int32_t best = 0;
    for (const UnitGroup& g : army.units) {
        if (g.quantity <= 0 || g.hp_total <= 0) {
            continue;
        }
        const std::int32_t r = static_cast<std::int32_t>(unit_def(cfg, g.type).range_hops);
        if (r > best) {
            best = r;
        }
    }
    return best;
}

std::uint16_t pick_coastal_province(
    const world::WorldMap& world,
    std::uint8_t nation_id,
    const NavalGraph* nav = nullptr) noexcept {
    if (nation_id >= world.nations.size()) {
        return world::kNoProvince;
    }
    for (std::uint16_t pid : world.nations[nation_id].provinces) {
        if (pid < world.provinces.size() && world.provinces[pid].is_coastal) {
            if (nav == nullptr || nav->primary_port_for_province(pid) != kInvalidNavalNode) {
                return pid;
            }
        }
    }
    return world::kNoProvince;
}

std::int64_t compute_naval_hop_seconds_impl(
    const MilitaryConfig& cfg,
    const Army& army,
    float dist_px,
    bool harbor_port_boost = false,
    const geo::GeoScaleEngine* scale = nullptr,
    double override_dist_km = -1.0) noexcept {
    if (scale != nullptr && scale->is_bound_to_projection()) {
        const double dist_km = (override_dist_km >= 0.0)
            ? override_dist_km
            : static_cast<double>(scale->map_px_to_km(std::max(1.0f, dist_px)));
        double speed_kmh = static_cast<double>(army_slowest_kmh(*scale, army));
        if (speed_kmh <= 0.0) {
            speed_kmh = 21.0;
        }
        if (army.state == OperationalState::LowSupply) {
            speed_kmh = std::max(8.0, speed_kmh * 0.75);
        }
        if (harbor_port_boost && cfg.harbor_naval_departure_bonus_pct > 0) {
            speed_kmh *= static_cast<double>(100 + cfg.harbor_naval_departure_bonus_pct) / 100.0;
        }
        const double hours = dist_km / speed_kmh;
        const std::int64_t secs = static_cast<std::int64_t>(
            std::ceil(hours * static_cast<double>(simulation::kSecondsPerHour)));
        return std::max<std::int64_t>(120, secs);
    }

    const float safe_dist = std::max(4.0f, dist_px);
    double speed = static_cast<double>(army_slowest_speed(cfg, army));
    if (speed <= 0.0) {
        speed = 3.5;
    }
    if (army.state == OperationalState::LowSupply) {
        speed = std::max(1.2, speed * 0.75);
    }
    if (harbor_port_boost && cfg.harbor_naval_departure_bonus_pct > 0) {
        speed *= static_cast<double>(100 + cfg.harbor_naval_departure_bonus_pct) / 100.0;
    }
    const double hours = static_cast<double>(safe_dist) / speed;
    const std::int64_t secs = static_cast<std::int64_t>(std::ceil(hours * static_cast<double>(simulation::kSecondsPerHour)));
    return std::max<std::int64_t>(120, secs);
}

bool naval_edge_has_port_boost(
    const NavalGraph& nav,
    const MilitarySystem& sys,
    const Army& army,
    std::uint32_t node_a,
    std::uint32_t node_b) noexcept {
    auto check_node = [&](std::uint32_t nid) noexcept -> bool {
        const NavalNode* n = nav.node(nid);
        return n != nullptr && n->kind == NavalNodeKind::Port &&
               sys.is_harbor_operational_for(n->province_id, army.owner_nation);
    };
    return check_node(node_a) || check_node(node_b);
}

std::uint32_t compute_naval_route_seconds_impl(
    const MilitaryConfig& cfg,
    const NavalGraph& nav,
    const MilitarySystem& sys,
    const Army& army,
    const std::vector<std::uint32_t>& path,
    const geo::GeoScaleEngine* scale = nullptr) noexcept {
    std::uint64_t total = 0;
    for (std::size_t i = 0; i + 1U < path.size(); ++i) {
        const NavalNode* a = nav.node(path[i]);
        const NavalNode* b = nav.node(path[i + 1U]);
        if (a == nullptr || b == nullptr) continue;
        const float dx = b->x - a->x;
        const float dy = b->y - a->y;
        const float dist_px = std::sqrt(dx * dx + dy * dy);
        const double dist_km = (scale != nullptr && scale->is_bound_to_projection())
            ? scale->distance_km_map(a->x, a->y, b->x, b->y)
            : -1.0;
        const bool port_boost = naval_edge_has_port_boost(nav, sys, army, path[i], path[i + 1U]);
        total += static_cast<std::uint64_t>(
            compute_naval_hop_seconds_impl(cfg, army, dist_px, port_boost, scale, dist_km));
    }
    return static_cast<std::uint32_t>(std::min<std::uint64_t>(total, 0xFFFFFFFFULL));
}

bool valid_docked_port(const NavalGraph& nav, const Army& fleet, std::uint16_t pid) noexcept {
    if (fleet.naval_node_id == kInvalidNavalNode) return false;
    const NavalNode* n = nav.node(fleet.naval_node_id);
    if (n == nullptr) return false;
    return n->kind == NavalNodeKind::Port && n->province_id == pid;
}

std::uint16_t pick_border_province(
    const world::WorldMap& world,
    std::uint8_t nation_id) noexcept {
    if (nation_id >= world.nations.size()) {
        return world::kNoProvince;
    }
    const auto& n = world.nations[nation_id];
    for (std::uint16_t pid : n.provinces) {
        if (pid >= world.provinces.size()) {
            continue;
        }
        for (const world::ProvinceNeighbor& nb : world.provinces[pid].neighbors) {
            if (nb.province_id < world.provinces.size() &&
                world.provinces[nb.province_id].nation_id != nation_id &&
                world.provinces[nb.province_id].nation_id != world::kNoNation) {
                return pid;
            }
        }
    }
    if (n.anchor_province_id < world.provinces.size()) {
        return n.anchor_province_id;
    }
    return n.provinces.empty() ? world::kNoProvince : n.provinces.front();
}

} // namespace

void MilitarySystem::set_status_message(const char* fmt, ...) noexcept {
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(last_message_, sizeof(last_message_), fmt, args);
    va_end(args);
}

void MilitarySystem::reset() noexcept {
    terrain_profile_.clear();
    infra_.clear();
    naval_graph_.clear();
    armies_.clear();
    production_orders_.clear();
    active_battles_.clear();
    amphibious_ops_.clear();
    battle_log_ = {};
    battle_log_head_ = 0;
    battle_log_count_ = 0;
    territory_log_ = {};
    territory_log_head_ = 0;
    territory_log_count_ = 0;
    next_army_id_ = 1U;
    next_unit_id_ = 1U;
    next_order_id_ = 1U;
    next_battle_id_ = 1U;
    next_change_id_ = 1U;
    next_amph_op_id_ = 1U;
    next_defeat_id_ = 1U;
    next_spoil_item_id_ = 1U;
    next_upkeep_cycle_ = 1ULL;
    last_upkeep_cycle_ = 0ULL;
    hourly_morale_rem_ = 0;
    hourly_org_rem_ = 0;
    hourly_morale_ticks_in_cycle_ = 0U;
    player_nation_id_ = world::kNoNation;
    conflict_defeats_.clear();
    generals_.clear();
    next_general_token_ = 1LL;
    map_dirty_ = false;
    last_message_[0] = '\0';
    diagnostics_ = {};
    avg_neighbor_dist_px_ = 52.0f;
    geo_scale_.bind_reference_scale(config_.map_km_per_px);
    world_ = nullptr;
    sim_ = nullptr;
    econ_ = nullptr;
}

void MilitarySystem::recompute_map_metrics() noexcept {
    if (world_ == nullptr || world_->provinces.empty()) {
        avg_neighbor_dist_px_ = 52.0f;
        return;
    }
    double sum_dist = 0.0;
    std::size_t edge_cnt = 0U;
    for (std::size_t i = 0; i < world_->provinces.size(); ++i) {
        const std::uint16_t from_id = static_cast<std::uint16_t>(i);
        for (const world::ProvinceNeighbor& nb : world_->provinces[i].neighbors) {
            if (nb.province_id < world_->provinces.size() && nb.province_id != from_id) {
                sum_dist += static_cast<double>(province_dist_px(*world_, from_id, nb.province_id));
                ++edge_cnt;
            }
        }
    }
    if (edge_cnt > 0U) {
        avg_neighbor_dist_px_ = std::max(12.0f, static_cast<float>(sum_dist / static_cast<double>(edge_cnt)));
    } else {
        avg_neighbor_dist_px_ = 52.0f;
    }
}

core::Error MilitarySystem::initialize(
    world::WorldMap& world,
    simulation::SimulationManager& sim,
    economy::EconomySystem& econ,
    const MilitaryConfig& config,
    const geo::RealScenarioPeriod* real_period,
    const geo::RealMapContext* real_ctx,
    bool spawn_initial_garrisons) noexcept {
    reset();

    if (world.provinces.empty() || world.nations.empty()) {
        return core::Error::make(core::ErrorCode::InvalidArgument,
                                 "El mundo no contiene provincias o naciones válidas");
    }

    config_ = config;
    world_ = &world;
    sim_ = &sim;
    econ_ = &econ;
    if (real_ctx != nullptr && real_ctx->projection.pixels_per_deg > 1e-4f) {
        geo_scale_.bind_projection(real_ctx->projection, geo::MapScaleProfile::Europe10P);
        config_.map_km_per_px = geo_scale_.mean_km_per_map_px();
    } else {
        geo_scale_.bind_reference_scale(config_.map_km_per_px);
    }
    recompute_map_metrics();

    build_province_terrain_profile(world, real_period, real_ctx, terrain_profile_);
    infra_.resize(world.provinces.size());
    for (std::size_t i = 0; i < world.provinces.size(); ++i) {
        infra_[i].province_id = static_cast<std::uint16_t>(i);
    }
    const std::vector<std::uint8_t>* extra_land =
        (real_ctx != nullptr && real_ctx->neighbor_land_mask.size() == world.land_mask.size())
            ? &real_ctx->neighbor_land_mask
            : nullptr;
    naval_graph_.build(world, extra_land, 16);

    sim_->scheduler().unregister_subsystem(kMilitarySubsystemId);
    if (!sim_->scheduler().register_subsystem(this)) {
        return core::Error::make(core::ErrorCode::PlatformFailure,
                                 "No se pudo registrar el subsistema militar en SimulationScheduler");
    }

    if (spawn_initial_garrisons) {
        const bool is_real = (real_period != nullptr && real_ctx != nullptr);
        const std::size_t ncount = world.nations.size();
        const std::size_t max_nations_to_seed = is_real ? std::min<std::size_t>(ncount, 8U) : ncount;

        for (std::size_t ni = 0; ni < max_nations_to_seed; ++ni) {
            const std::uint8_t nid = static_cast<std::uint8_t>(ni);
            const std::uint16_t front_pid = pick_border_province(world, nid);
            if (front_pid == world::kNoProvince) {
                continue;
            }

            std::uint32_t main_army = kInvalidMilitaryId;
            char name_buf[64];
            std::snprintf(name_buf, sizeof(name_buf), "Div. %u %s",
                          static_cast<unsigned>(ni + 1U),
                          world.nations[ni].name.substr(0, 12).c_str());

            const std::size_t prov_n = world.nations[ni].provinces.size();
            const std::int32_t init_inf = is_real
                ? ((prov_n <= 1U) ? 2 : (prov_n <= 2U) ? 3 : ((ni == 0U) ? 8 : 6))
                : ((ni == 0U) ? 8 : 6);
            spawn_units_direct(nid, front_pid, UnitType::Infantry, init_inf, &main_army, name_buf);
            if (main_army != kInvalidMilitaryId) {
                std::uint32_t tmp_id = kInvalidMilitaryId;
                if (ni == 0U) {
                    spawn_units_direct(nid, front_pid, UnitType::Artillery, 2, &tmp_id);
                    if (tmp_id != kInvalidMilitaryId) merge_armies(main_army, tmp_id);
                    tmp_id = kInvalidMilitaryId;
                    spawn_units_direct(nid, front_pid, UnitType::Tank, 1, &tmp_id);
                    if (tmp_id != kInvalidMilitaryId) merge_armies(main_army, tmp_id);
                } else if (!is_real || prov_n >= 4U) {
                    if ((ni % 2U) == 1U) {
                        spawn_units_direct(nid, front_pid, UnitType::Cavalry, 2, &tmp_id);
                        if (tmp_id != kInvalidMilitaryId) merge_armies(main_army, tmp_id);
                    } else {
                        spawn_units_direct(nid, front_pid, UnitType::ArmoredCar, 2, &tmp_id);
                        if (tmp_id != kInvalidMilitaryId) merge_armies(main_army, tmp_id);
                    }
                } else if (prov_n >= 2U) {
                    spawn_units_direct(nid, front_pid, UnitType::Cavalry, 1, &tmp_id);
                    if (tmp_id != kInvalidMilitaryId) merge_armies(main_army, tmp_id);
                }
            }

            const std::uint16_t coast_pid = pick_coastal_province(world, nid, &naval_graph_);
            if (coast_pid != world::kNoProvince && (ni < 4U || !is_real)) {
                std::uint32_t fleet_id = kInvalidMilitaryId;
                std::snprintf(name_buf, sizeof(name_buf), "Flota %u",
                              static_cast<unsigned>(ni + 1U));
                spawn_units_direct(nid, coast_pid, UnitType::Cruiser, 1, &fleet_id, name_buf);
                if (fleet_id != kInvalidMilitaryId) {
                    std::uint32_t trp_id = kInvalidMilitaryId;
                    spawn_units_direct(nid, coast_pid, (ni % 2U == 0U) ? UnitType::Transport : UnitType::Submarine, 1, &trp_id);
                    if (trp_id != kInvalidMilitaryId) merge_armies(fleet_id, trp_id);
                }
            }

            if (ni < 2U) {
                const std::uint16_t air_pid = (world.nations[ni].anchor_province_id < world.provinces.size())
                                                  ? world.nations[ni].anchor_province_id
                                                  : front_pid;
                std::uint32_t air_id = kInvalidMilitaryId;
                std::snprintf(name_buf, sizeof(name_buf), "Esc. Aérea %u",
                              static_cast<unsigned>(ni + 1U));
                spawn_units_direct(nid, air_pid, (ni == 0U) ? UnitType::Fighter : UnitType::Bomber, 2, &air_id, name_buf);
            }
        }
    }

    // Actualizar aislamiento inicial y sincronizar mantenimiento con EconomySystem.
    for (Army& a : armies_) {
        a.isolated = (a.domain == UnitDomain::Naval && a.location_province == world::kNoProvince)
                         ? false
                         : is_province_isolated(a.location_province, a.owner_nation);
    }
    sync_all_nation_upkeep();
    schedule_upkeep_cycle(sim_->current_time());
    schedule_air_ops_tick(sim_->current_time());
    update_supply_range_flags();
    init_nation_generals(sim_->current_time());
    diagnostics_.military_checksum = compute_checksum();
    set_status_message("Sistema militar listo (%zu ejércitos desplegados).", armies_.size());
    return core::Error::ok();
}

const ProvinceTerrainInfo* MilitarySystem::province_terrain(std::uint16_t province_id) const noexcept {
    if (province_id >= terrain_profile_.size()) {
        return nullptr;
    }
    return &terrain_profile_[province_id];
}

TerrainModifier MilitarySystem::terrain_modifier_for_province(std::uint16_t province_id) const noexcept {
    const ProvinceTerrainInfo* info = province_terrain(province_id);
    if (info == nullptr) {
        return terrain_mod(config_, TerrainType::Plains);
    }
    return compute_combined_terrain_modifier(config_, *info);
}

void MilitarySystem::on_simulation_event(
    const simulation::SimulationEvent& event,
    const simulation::SimulationTick& tick) {
    if (world_ == nullptr || sim_ == nullptr || econ_ == nullptr) {
        return;
    }
    time::Clock timer;
    const std::uint64_t t0 = timer.now_ns();

    if (event.type == kMilitaryProdCompleteEvent) {
        handle_production_complete(event, tick.world_time);
    } else if (event.type == kMilitaryMoveArriveEvent) {
        handle_move_arrive(event, tick.world_time);
    } else if (event.type == kMilitaryCombatTickEvent) {
        handle_combat_tick(event, tick.world_time);
    } else if (event.type == kMilitaryUpkeepCycleEvent) {
        handle_upkeep_cycle(event, tick.world_time);
    } else if (event.type == kMilitaryEmbarkCompleteEvent) {
        handle_embark_complete(event, tick.world_time);
    } else if (event.type == kMilitaryDisembarkCompleteEvent) {
        handle_disembark_complete(event, tick.world_time);
    } else if (event.type == kMilitaryForcedMarchTickEvent) {
        handle_forced_march_tick(event, tick.world_time);
    } else if (event.type == kMilitaryInfraCompleteEvent) {
        handle_infra_complete(event, tick.world_time);
    } else if (event.type == kMilitaryAirOpsTickEvent) {
        handle_air_ops_tick(event, tick.world_time);
    } else if (event.type == kMilitaryDelayStartEvent) {
        handle_delay_start(event, tick.world_time);
    } else if (event.type == kMilitaryBombardTickEvent) {
        handle_bombard_tick(event, tick.world_time);
    } else if (event.type == kMilitaryBorderCrossEvent) {
        handle_border_cross(event, tick.world_time);
    } else if (event.type == kMilitaryRoadContactEvent) {
        handle_road_contact(event, tick.world_time);
    } else if (event.type == kMilitaryGeneralReadyEvent) {
        handle_general_ready(event, tick.world_time);
    } else if (event.type == kMilitaryGeneralRecoverEvent) {
        handle_general_recover(event, tick.world_time);
    }

    diagnostics_.last_event_us = (timer.now_ns() - t0) / 1000ULL;
    if ((event.id & 63ULL) == 0ULL) {
        diagnostics_.military_checksum = compute_checksum();
    }

    // Compactar la basura de ejércitos destruidos: evitamos que armies_ crezca
    // sin limite con los dias (desborde de la simulacion dia a dia).
    compact_destroyed_armies();
}

// ============================================================================
// Economía y producción de unidades
// ============================================================================

std::array<std::int64_t, economy::kResourceCount> MilitarySystem::calculate_unit_cost(
    UnitType type,
    std::int32_t quantity) const noexcept {
    std::array<std::int64_t, economy::kResourceCount> out = {};
    if (quantity <= 0) {
        return out;
    }
    const UnitDefinition& def = unit_def(config_, type);
    for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
        out[r] = def.build_cost[r] * static_cast<std::int64_t>(quantity);
    }
    return out;
}

bool MilitarySystem::can_afford_units(
    std::uint8_t nation_id,
    UnitType type,
    std::int32_t quantity) const noexcept {
    if (econ_ == nullptr || quantity <= 0) {
        return false;
    }
    const auto cost = calculate_unit_cost(type, quantity);
    return econ_->can_afford(nation_id, cost);
}

core::Error MilitarySystem::order_unit_production(
    std::uint8_t nation_id,
    std::uint16_t province_id,
    UnitType type,
    std::int32_t quantity,
    std::uint32_t* out_order_id) noexcept {
    if (world_ == nullptr || sim_ == nullptr || econ_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    if (quantity <= 0 || nation_id >= world_->nations.size() || province_id >= world_->provinces.size()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Parámetros de producción inválidos");
    }
    const world::Province& prov = world_->provinces[province_id];
    if (prov.nation_id != nation_id) {
        return core::Error::make(core::ErrorCode::InvalidState, "La provincia no pertenece a la nación");
    }
    const UnitDefinition& def = unit_def(config_, type);
    if (def.requires_coast &&
        (!prov.is_coastal || naval_graph_.primary_port_for_province(province_id) == kInvalidNavalNode)) {
        return core::Error::make(core::ErrorCode::InvalidState,
                                 "Las unidades navales requieren un puerto marítimo navegable");
    }
    if (type == UnitType::RailroadGun) {
        const bool has_rail = (province_id < infra_.size() && infra_[province_id].has_railroad) &&
                              (rail_active_fn_ == nullptr || rail_active_fn_(rail_active_ctx_, province_id));
        if (!has_rail) {
            return core::Error::make(core::ErrorCode::InvalidState,
                                     "El cañón ferroviario requiere un ferrocarril operativo");
        }
    }

    std::int64_t delay = std::max<std::int64_t>(60, def.production_time_seconds);
    if (recruit_rule_fn_ != nullptr) {
        const char* deny_reason = nullptr;
        std::int64_t adj_delay = delay;
        if (!recruit_rule_fn_(recruit_rule_ctx_, nation_id, province_id, type, delay, adj_delay, &deny_reason)) {
            set_status_message("%s", (deny_reason != nullptr) ? deny_reason : "Requisito provincial no cumplido.");
            return core::Error::make(
                core::ErrorCode::InvalidState,
                (deny_reason != nullptr) ? deny_reason : "La provincia no cumple los requisitos para esta unidad");
        }
        delay = std::max<std::int64_t>(60, adj_delay);
    }

    const auto cost = calculate_unit_cost(type, quantity);
    if (!econ_->spend_resources(nation_id, cost, sim_->current_time(),
                                simulation::kInvalidEventId,
                                economy::TransactionKind::UnitProduction)) {
        ++diagnostics_.insufficient_funds_rejections;
        const economy::NationalEconomy* ne = econ_->nation_economy(nation_id);
        std::size_t miss_r = economy::kResourceCount;
        std::int64_t miss_have = 0;
        std::int64_t miss_need = 0;
        if (ne != nullptr) {
            for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
                if (cost[r] > 0 && ne->resources[r].stock < cost[r]) {
                    miss_r = r;
                    miss_have = ne->resources[r].stock;
                    miss_need = cost[r];
                    break;
                }
            }
        }
        if (miss_r < economy::kResourceCount) {
            set_status_message("Falta %s (%lld/%lld) para %s.",
                               economy::resource_name_es(static_cast<economy::ResourceId>(miss_r)),
                               static_cast<long long>(miss_have),
                               static_cast<long long>(miss_need),
                               def.name_es);
        } else {
            set_status_message("Fondos insuficientes para reclutar %d %s.", quantity, def.name_es);
        }
        return core::Error::make(core::ErrorCode::BudgetExceeded, "Recursos insuficientes para reclutar la unidad");
    }

    const std::uint32_t oid = next_order_id_++;
    const simulation::WorldTime now = sim_->current_time();
    const simulation::EventId ev_id = sim_->schedule_in(
        delay,
        kMilitaryProdCompleteEvent,
        kMilitarySubsystemId,
        10,
        static_cast<std::uint64_t>(oid),
        static_cast<std::int64_t>(type),
        "Producción militar");

    if (ev_id == simulation::kInvalidEventId) {
        return core::Error::make(core::ErrorCode::PlatformFailure, "Error al programar evento de producción");
    }

    ProductionOrder order = {};
    order.order_id = oid;
    order.nation_id = nation_id;
    order.province_id = province_id;
    order.unit_type = type;
    order.quantity = quantity;
    order.start_time = now;
    order.completion_time = now + delay;
    order.event_id = ev_id;
    order.paid_cost = cost;
    production_orders_.push_back(order);

    if (out_order_id != nullptr) {
        *out_order_id = oid;
    }
    set_status_message("Orden #%u: %d %s en %s.", oid, quantity, def.name_es, prov.name.c_str());
    return core::Error::ok();
}

core::Error MilitarySystem::cancel_production_order(
    std::uint32_t order_id,
    std::int32_t refund_pct) noexcept {
    if (sim_ == nullptr || econ_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    const std::int32_t clamped_pct = clamp_i32(refund_pct, 0, 100);
    for (std::size_t i = 0; i < production_orders_.size(); ++i) {
        if (production_orders_[i].order_id != order_id) {
            continue;
        }
        const ProductionOrder ord = production_orders_[i];
        if (ord.event_id != simulation::kInvalidEventId) {
            sim_->cancel_event(ord.event_id);
        }
        std::array<std::int64_t, economy::kResourceCount> refund = {};
        for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
            refund[r] = (ord.paid_cost[r] * static_cast<std::int64_t>(clamped_pct)) / 100LL;
        }
        econ_->refund_resources(
            ord.nation_id, refund, sim_->current_time(), economy::TransactionKind::UnitProduction);
        production_orders_.erase(production_orders_.begin() + static_cast<std::ptrdiff_t>(i));
        set_status_message("Orden de reclutamiento #%u cancelada (reembolso %d%%).", order_id, clamped_pct);
        return core::Error::ok();
    }
    return core::Error::make(core::ErrorCode::InvalidArgument, "Orden de producción militar no encontrada");
}

core::Error MilitarySystem::spawn_units_direct(
    std::uint8_t nation_id,
    std::uint16_t province_id,
    UnitType type,
    std::int32_t quantity,
    std::uint32_t* out_army_id,
    const char* custom_name) noexcept {
    if (world_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    if (quantity <= 0 || nation_id >= world_->nations.size() || province_id >= world_->provinces.size()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Datos inválidos al desplegar unidades");
    }
    const UnitDefinition& def = unit_def(config_, type);
    if (def.requires_coast &&
        (!world_->provinces[province_id].is_coastal ||
         naval_graph_.primary_port_for_province(province_id) == kInvalidNavalNode)) {
        return core::Error::make(core::ErrorCode::InvalidState,
                                 "Unidad naval requiere provincia costera con puerto navegable");
    }

    std::uint32_t army_id = kInvalidMilitaryId;
    const core::Error err = create_empty_army(nation_id, province_id, def.domain, custom_name, army_id);
    if (!err.is_ok()) {
        return err;
    }

    Army* army = find_army_mut(army_id);
    if (army == nullptr) {
        return core::Error::make(core::ErrorCode::UnknownError, "No se pudo localizar el ejército creado");
    }

    UnitGroup g = {};
    g.unit_id = next_unit_id_++;
    g.owner_nation = nation_id;
    g.type = type;
    g.quantity = quantity;
    g.hp_total = quantity * def.max_hp;
    g.state = OperationalState::Active;
    army->units.push_back(g);
    army->isolated = is_province_isolated(province_id, nation_id);

    diagnostics_.total_units_created += static_cast<std::uint64_t>(quantity);
    sync_all_nation_upkeep();

    if (out_army_id != nullptr) {
        *out_army_id = army_id;
    }
    return core::Error::ok();
}

// ============================================================================
// Gestión de ejércitos
// ============================================================================

core::Error MilitarySystem::create_empty_army(
    std::uint8_t nation_id,
    std::uint16_t province_id,
    UnitDomain domain,
    const char* name,
    std::uint32_t& out_army_id) noexcept {
    if (world_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    if (nation_id >= world_->nations.size() || province_id >= world_->provinces.size()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Nación o provincia inválida");
    }
    std::uint32_t port_node_id = kInvalidNavalNode;
    float init_x = world_->provinces[province_id].center_x;
    float init_y = world_->provinces[province_id].center_y;
    if (domain == UnitDomain::Naval) {
        if (!world_->provinces[province_id].is_coastal) {
            return core::Error::make(core::ErrorCode::InvalidState, "Una flota solo puede situarse en costa");
        }
        port_node_id = naval_graph_.primary_port_for_province(province_id);
        const NavalNode* pn = naval_graph_.node(port_node_id);
        if (pn == nullptr) {
            return core::Error::make(core::ErrorCode::InvalidState,
                                     "La provincia no dispone de puerto marítimo navegable");
        }
        init_x = pn->x;
        init_y = pn->y;
    }

    Army a = {};
    a.id = next_army_id_++;
    if (name != nullptr && name[0] != '\0') {
        a.name = name;
    } else {
        char buf[48];
        std::snprintf(buf, sizeof(buf), "%s #%u", default_army_prefix(domain), a.id);
        a.name = buf;
    }
    a.owner_nation = nation_id;
    a.domain = domain;
    a.location_province = province_id;
    a.origin_province = province_id;
    a.destination_province = world::kNoProvince;
    a.naval_node_id = port_node_id;
    a.nav_x = init_x;
    a.nav_y = init_y;
    a.hop_start_x = init_x;
    a.hop_start_y = init_y;
    a.hop_end_x = init_x;
    a.hop_end_y = init_y;
    a.morale = config_.initial_morale;
    a.organization = config_.initial_organization;
    a.supply_pct = 100;
    a.isolated = is_province_isolated(province_id, nation_id);
    a.in_supply_range = !a.isolated;
    a.home_airbase_province = (domain == UnitDomain::Air) ? province_id : world::kNoProvince;
    a.air_autonomy_pct = 100;
    a.state = OperationalState::Active;
    armies_.push_back(std::move(a));

    ++diagnostics_.armies_created;
    out_army_id = armies_.back().id;
    return core::Error::ok();
}

core::Error MilitarySystem::split_army(
    std::uint32_t source_army_id,
    UnitType type_to_split,
    std::int32_t quantity_to_split,
    std::uint32_t& out_new_army_id) noexcept {
    if (quantity_to_split <= 0) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Cantidad a dividir inválida");
    }
    Army* src = find_army_mut(source_army_id);
    if (src == nullptr || !src->is_alive()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Ejército origen no válido");
    }
    if (src->state == OperationalState::InCombat || src->active_battle_id != kInvalidMilitaryId) {
        return core::Error::make(core::ErrorCode::InvalidState, "No se puede dividir un ejército en combate");
    }
    if (src->amphibious_state == AmphibiousState::PreparingEmbark ||
        src->amphibious_state == AmphibiousState::Landing ||
        src->amphibious_state == AmphibiousState::PreparingLanding) {
        return core::Error::make(core::ErrorCode::InvalidState, "Cancele la operación anfibia antes de dividir");
    }

    std::size_t g_idx = src->units.size();
    for (std::size_t i = 0; i < src->units.size(); ++i) {
        if (src->units[i].type == type_to_split && src->units[i].quantity > 0) {
            g_idx = i;
            break;
        }
    }
    if (g_idx >= src->units.size()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Tipo de unidad no presente en el ejército");
    }
    if (quantity_to_split > src->units[g_idx].quantity) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Cantidad superior a la disponible");
    }
    if (src->total_quantity() <= quantity_to_split) {
        return core::Error::make(core::ErrorCode::InvalidState, "El ejército origen debe conservar al menos una unidad");
    }
    if (src->domain == UnitDomain::Naval && src->is_carrying_troops()) {
        const std::int32_t lost_cap = quantity_to_split * unit_def(config_, type_to_split).transport_capacity;
        const std::int32_t remaining_cap = src->transport_capacity_total(config_) - lost_cap;
        if (remaining_cap < src->cargo_used(config_)) {
            return core::Error::make(core::ErrorCode::InvalidState,
                                     "No se puede reducir la flota por debajo de la carga embarcada");
        }
    }

    const std::uint8_t owner = src->owner_nation;
    const std::uint16_t loc = src->location_province;
    const UnitDomain dom = src->domain;
    const std::uint32_t src_naval_node = src->naval_node_id;
    const float src_nav_x = src->nav_x;
    const float src_nav_y = src->nav_y;
    const std::int32_t src_morale = src->morale;
    const std::int32_t src_org = src->organization;
    const std::int32_t src_exp = src->experience;
    const std::int32_t src_supply = src->supply_pct;
    const std::int32_t group_exp = src->units[g_idx].experience;
    const bool src_hold = src->has_road_hold_pos;
    const float src_hold_x = src->road_hold_x;
    const float src_hold_y = src->road_hold_y;

    const std::int32_t orig_qty = src->units[g_idx].quantity;
    const std::int32_t orig_hp = src->units[g_idx].hp_total;
    const std::int32_t moved_hp = (quantity_to_split == orig_qty)
                                      ? orig_hp
                                      : std::max<std::int32_t>(1, (orig_hp * quantity_to_split) / orig_qty);
    const std::int32_t remaining_hp = std::max<std::int32_t>(0, orig_hp - moved_hp);

    src->units[g_idx].quantity -= quantity_to_split;
    src->units[g_idx].hp_total = remaining_hp;
    cleanup_destroyed_units(*src);

    std::uint32_t new_id = kInvalidMilitaryId;
    if (dom == UnitDomain::Naval && loc == world::kNoProvince) {
        // División en alta mar conservando nodo marítimo exacto sobre el agua.
        Army a = {};
        a.id = next_army_id_++;
        char buf[48];
        std::snprintf(buf, sizeof(buf), "%s #%u", default_army_prefix(dom), a.id);
        a.name = buf;
        a.owner_nation = owner;
        a.domain = dom;
        a.location_province = world::kNoProvince;
        a.origin_province = world::kNoProvince;
        a.destination_province = world::kNoProvince;
        a.naval_node_id = src_naval_node;
        a.nav_x = src_nav_x;
        a.nav_y = src_nav_y;
        a.hop_start_x = src_nav_x;
        a.hop_start_y = src_nav_y;
        a.hop_end_x = src_nav_x;
        a.hop_end_y = src_nav_y;
        a.state = OperationalState::Active;
        armies_.push_back(std::move(a));
        ++diagnostics_.armies_created;
        new_id = armies_.back().id;
    } else {
        const core::Error err = create_empty_army(owner, loc, dom, nullptr, new_id);
        if (!err.is_ok()) {
            return err;
        }
    }

    Army* dst = find_army_mut(new_id);
    if (dst == nullptr) {
        return core::Error::make(core::ErrorCode::UnknownError, "Error interno creando ejército dividido");
    }
    if (dom == UnitDomain::Naval) {
        dst->naval_node_id = src_naval_node;
        dst->nav_x = src_nav_x;
        dst->nav_y = src_nav_y;
        dst->hop_start_x = src_nav_x;
        dst->hop_start_y = src_nav_y;
        dst->hop_end_x = src_nav_x;
        dst->hop_end_y = src_nav_y;
    } else if (dom == UnitDomain::Land && src_hold) {
        dst->has_road_hold_pos = true;
        dst->road_hold_x = src_hold_x;
        dst->road_hold_y = src_hold_y;
        infer_road_edge_for_point(*dst, src_hold_x, src_hold_y, dst->road_edge_u, dst->road_edge_v);
    }
    dst->morale = src_morale;
    dst->organization = src_org;
    dst->experience = src_exp;
    dst->supply_pct = src_supply;
    UnitGroup g = {};
    g.unit_id = next_unit_id_++;
    g.owner_nation = owner;
    g.type = type_to_split;
    g.quantity = quantity_to_split;
    g.hp_total = moved_hp;
    g.experience = group_exp;
    g.state = OperationalState::Active;
    dst->units.push_back(g);

    Army* src_after = find_army_mut(source_army_id);
    if (src_after != nullptr && sim_ != nullptr) {
        rescale_active_hop(*src_after, sim_->current_time());
    }

    ++diagnostics_.armies_split;
    out_new_army_id = new_id;
    set_status_message("Ejército #%u dividido en #%u (%d %s).",
                       source_army_id, new_id, quantity_to_split, unit_def(config_, type_to_split).name_es);
    return core::Error::ok();
}

core::Error MilitarySystem::split_army_batch(
    std::uint32_t source_army_id,
    const std::vector<std::pair<UnitType, std::int32_t>>& items,
    const char* new_name,
    std::uint32_t& out_new_army_id) noexcept {
    out_new_army_id = kInvalidMilitaryId;
    if (world_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    if (items.empty()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "No se seleccionaron unidades para dividir");
    }
    Army* src = find_army_mut(source_army_id);
    if (src == nullptr || !src->is_alive()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Ejército origen no válido");
    }
    if (src->state == OperationalState::InCombat || src->active_battle_id != kInvalidMilitaryId) {
        return core::Error::make(core::ErrorCode::InvalidState, "No se puede dividir un ejército en combate");
    }
    if (src->amphibious_state == AmphibiousState::PreparingEmbark ||
        src->amphibious_state == AmphibiousState::Landing ||
        src->amphibious_state == AmphibiousState::PreparingLanding) {
        return core::Error::make(core::ErrorCode::InvalidState, "Cancele la operación anfibia antes de dividir");
    }

    std::array<std::int32_t, kUnitTypeCount> req_by_type{};
    std::int64_t total_split = 0;
    for (const auto& item : items) {
        const std::size_t ti = static_cast<std::size_t>(item.first);
        if (ti >= kUnitTypeCount || item.second < 0) {
            return core::Error::make(core::ErrorCode::InvalidArgument, "Tipo o cantidad a dividir inválida");
        }
        if (item.second == 0) continue;
        req_by_type[ti] += item.second;
        total_split += item.second;
    }
    if (total_split <= 0) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Elige al menos 1 unidad para separar");
    }
    if (total_split >= static_cast<std::int64_t>(src->total_quantity())) {
        return core::Error::make(core::ErrorCode::InvalidState, "El ejército origen debe conservar al menos una unidad");
    }

    std::int64_t lost_cap = 0;
    for (std::size_t ti = 0U; ti < kUnitTypeCount; ++ti) {
        const std::int32_t req = req_by_type[ti];
        if (req <= 0) continue;
        const UnitType ut = static_cast<UnitType>(ti);
        std::int32_t avail = 0;
        for (const auto& g : src->units) {
            if (g.type == ut && g.quantity > 0) {
                avail += g.quantity;
            }
        }
        if (avail < req) {
            return core::Error::make(core::ErrorCode::InvalidArgument, "Unidades insuficientes para dividir");
        }
        lost_cap += static_cast<std::int64_t>(req) * unit_def(config_, ut).transport_capacity;
    }
    if (src->domain == UnitDomain::Naval && src->is_carrying_troops()) {
        const std::int64_t remaining_cap =
            static_cast<std::int64_t>(src->transport_capacity_total(config_)) - lost_cap;
        if (remaining_cap < static_cast<std::int64_t>(src->cargo_used(config_))) {
            return core::Error::make(core::ErrorCode::InvalidState,
                                     "No se puede reducir la flota por debajo de la carga embarcada");
        }
    }

    const std::uint8_t owner = src->owner_nation;
    const std::uint16_t loc = src->location_province;
    const UnitDomain dom = src->domain;
    if (owner >= world_->nations.size()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Nación del regimiento no válida");
    }
    if (!(dom == UnitDomain::Naval && loc == world::kNoProvince)) {
        if (loc >= world_->provinces.size()) {
            return core::Error::make(core::ErrorCode::InvalidArgument, "Provincia del regimiento no válida");
        }
        if (dom == UnitDomain::Naval) {
            if (!world_->provinces[loc].is_coastal) {
                return core::Error::make(core::ErrorCode::InvalidState, "Una flota solo puede dividirse en costa o alta mar");
            }
            const std::uint32_t port_id = naval_graph_.primary_port_for_province(loc);
            if (naval_graph_.node(port_id) == nullptr) {
                return core::Error::make(core::ErrorCode::InvalidState, "La provincia no dispone de puerto marítimo navegable");
            }
        }
    }

    // Guardar atributos antes de modificar ni realocar `armies_`.
    const std::uint32_t src_naval_node = src->naval_node_id;
    const float src_nav_x = src->nav_x;
    const float src_nav_y = src->nav_y;
    const std::int32_t src_morale = src->morale;
    const std::int32_t src_org = src->organization;
    const std::int32_t src_exp = src->experience;
    const std::int32_t src_supply = src->supply_pct;
    const bool src_isolated = src->isolated;
    const bool src_in_supply = src->in_supply_range;
    const std::uint16_t src_airbase = src->home_airbase_province;
    const std::int32_t src_air_auto = src->air_autonomy_pct;
    const CombatPosture src_posture = src->posture;
    const bool src_hold = src->has_road_hold_pos;
    const float src_hold_x = src->road_hold_x;
    const float src_hold_y = src->road_hold_y;

    std::vector<UnitGroup> moved_groups;
    moved_groups.reserve(items.size());
    for (std::size_t ti = 0U; ti < kUnitTypeCount; ++ti) {
        std::int32_t rem = req_by_type[ti];
        if (rem <= 0) continue;
        const UnitType ut = static_cast<UnitType>(ti);
        for (auto& g : src->units) {
            if (g.type != ut || g.quantity <= 0 || rem <= 0) continue;
            const std::int32_t take = std::min(rem, g.quantity);
            const std::int32_t orig_qty = g.quantity;
            const std::int32_t orig_hp = g.hp_total;
            const std::int32_t moved_hp = (take == orig_qty)
                                              ? orig_hp
                                              : std::max<std::int32_t>(1, (orig_hp * take) / orig_qty);
            g.quantity -= take;
            g.hp_total = std::max<std::int32_t>(0, orig_hp - moved_hp);
            rem -= take;

            UnitGroup ng = {};
            ng.unit_id = next_unit_id_++;
            ng.owner_nation = owner;
            ng.type = ut;
            ng.quantity = take;
            ng.hp_total = moved_hp;
            ng.experience = g.experience;
            ng.state = OperationalState::Active;
            moved_groups.push_back(ng);
        }
    }
    cleanup_destroyed_units(*src);
    src = nullptr;

    std::uint32_t new_id = kInvalidMilitaryId;
    if (dom == UnitDomain::Naval && loc == world::kNoProvince) {
        Army a = {};
        a.id = next_army_id_++;
        if (new_name != nullptr && new_name[0] != '\0') {
            a.name = new_name;
        } else {
            char buf[48];
            std::snprintf(buf, sizeof(buf), "%s #%u", default_army_prefix(dom), a.id);
            a.name = buf;
        }
        a.owner_nation = owner;
        a.domain = dom;
        a.location_province = world::kNoProvince;
        a.origin_province = world::kNoProvince;
        a.destination_province = world::kNoProvince;
        a.naval_node_id = src_naval_node;
        a.nav_x = src_nav_x;
        a.nav_y = src_nav_y;
        a.hop_start_x = src_nav_x;
        a.hop_start_y = src_nav_y;
        a.hop_end_x = src_nav_x;
        a.hop_end_y = src_nav_y;
        a.state = OperationalState::Active;
        armies_.push_back(std::move(a));
        ++diagnostics_.armies_created;
        new_id = armies_.back().id;
    } else {
        const core::Error err = create_empty_army(owner, loc, dom, new_name, new_id);
        if (!err.is_ok()) {
            return err;
        }
    }

    Army* dst = find_army_mut(new_id);
    if (dst == nullptr) {
        return core::Error::make(core::ErrorCode::UnknownError, "Error interno creando ejército dividido");
    }
    if (dom == UnitDomain::Naval) {
        dst->naval_node_id = src_naval_node;
        dst->nav_x = src_nav_x;
        dst->nav_y = src_nav_y;
        dst->hop_start_x = src_nav_x;
        dst->hop_start_y = src_nav_y;
        dst->hop_end_x = src_nav_x;
        dst->hop_end_y = src_nav_y;
    } else if (dom == UnitDomain::Land && src_hold) {
        dst->has_road_hold_pos = true;
        dst->road_hold_x = src_hold_x;
        dst->road_hold_y = src_hold_y;
        infer_road_edge_for_point(*dst, src_hold_x, src_hold_y, dst->road_edge_u, dst->road_edge_v);
    }
    dst->morale = src_morale;
    dst->organization = src_org;
    dst->experience = src_exp;
    dst->supply_pct = src_supply;
    dst->isolated = src_isolated;
    dst->in_supply_range = src_in_supply;
    dst->home_airbase_province = src_airbase;
    dst->air_autonomy_pct = src_air_auto;
    dst->posture = src_posture;
    dst->units = std::move(moved_groups);

    Army* src_after = find_army_mut(source_army_id);
    if (src_after != nullptr && sim_ != nullptr) {
        rescale_active_hop(*src_after, sim_->current_time());
    }

    ++diagnostics_.armies_split;
    out_new_army_id = new_id;
    set_status_message("Regimiento #%u dividido en #%u (%lld unidades).",
                       source_army_id, new_id, static_cast<long long>(total_split));
    return core::Error::ok();
}

core::Error MilitarySystem::merge_armies(
    std::uint32_t target_army_id,
    std::uint32_t source_army_id) noexcept {
    if (target_army_id == source_army_id) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "No se puede fusionar un ejército consigo mismo");
    }
    Army* dst = find_army_mut(target_army_id);
    Army* src = find_army_mut(source_army_id);
    if (dst == nullptr || src == nullptr || !dst->is_alive() || !src->is_alive()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Ejército no válido para fusión");
    }
    if (dst->owner_nation != src->owner_nation) {
        return core::Error::make(core::ErrorCode::InvalidState, "Solo se pueden fusionar ejércitos aliados");
    }
    if (dst->domain != src->domain) {
        return core::Error::make(core::ErrorCode::InvalidState, "Solo se pueden fusionar ejércitos del mismo dominio");
    }
    if (dst->domain == UnitDomain::Naval) {
        if (dst->naval_node_id != src->naval_node_id || dst->naval_node_id == kInvalidNavalNode) {
            return core::Error::make(core::ErrorCode::InvalidState, "Las flotas deben estar en el mismo punto marítimo");
        }
    } else if (dst->location_province != src->location_province) {
        return core::Error::make(core::ErrorCode::InvalidState, "Los ejércitos deben estar en la misma provincia");
    }
    if (dst->active_battle_id != kInvalidMilitaryId || src->active_battle_id != kInvalidMilitaryId) {
        return core::Error::make(core::ErrorCode::InvalidState, "No se pueden fusionar ejércitos en combate");
    }
    if (dst->amphibious_state == AmphibiousState::PreparingEmbark ||
        src->amphibious_state == AmphibiousState::PreparingEmbark ||
        dst->amphibious_state == AmphibiousState::Landing ||
        src->amphibious_state == AmphibiousState::Landing ||
        dst->amphibious_state == AmphibiousState::PreparingLanding ||
        src->amphibious_state == AmphibiousState::PreparingLanding) {
        return core::Error::make(core::ErrorCode::InvalidState,
                                 "No se pueden fusionar ejércitos con operación anfibia en curso");
    }

    const auto is_mid_transit = [](const Army& a) noexcept -> bool {
        return a.state == OperationalState::InTransit ||
               a.state == OperationalState::Retreating ||
               a.move_event_id != simulation::kInvalidEventId ||
               !a.sub_nodes.empty();
    };
    const bool dst_moving = is_mid_transit(*dst);
    const bool src_moving = is_mid_transit(*src);
    if (dst_moving != src_moving) {
        return core::Error::make(core::ErrorCode::InvalidState,
                                 "No se puede fusionar una unidad estacionada con otra en marcha");
    }
    if (sim_ != nullptr) {
        float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
        army_world_position(*dst, sim_->current_time(), x0, y0);
        army_world_position(*src, sim_->current_time(), x1, y1);
        const float max_d = std::max(2.0f, config_.merge_max_distance_px);
        const float d2 = (x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0);
        if (d2 > max_d * max_d) {
            return core::Error::make(
                core::ErrorCode::InvalidState,
                dst_moving
                    ? "Las columnas en marcha están demasiado separadas para fusionarse"
                    : "Las unidades están demasiado separadas en la región (acérquelas para fusionar)");
        }
    }

    if (dst->domain == UnitDomain::Naval) {
        const std::int32_t combined_cap =
            dst->transport_capacity_total(config_) + src->transport_capacity_total(config_);
        const std::int32_t combined_cargo =
            dst->cargo_used(config_) + src->cargo_used(config_);
        if (combined_cargo > combined_cap) {
            return core::Error::make(core::ErrorCode::InvalidState,
                                     "La capacidad combinada de la flota no cubre la carga");
        }
    }
    if (dst->general_id != kInvalidGeneralId && src->general_id != kInvalidGeneralId) {
        return core::Error::make(core::ErrorCode::InvalidState,
                                 "Ambos regimientos ya tienen general asignado (máx. 1 por ejército)");
    }

    cancel_pending_delay(*src);
    stop_bombardment(source_army_id);
    cancel_move_order(source_army_id);

    const std::int32_t dst_qty = dst->total_quantity();
    const std::int32_t src_qty = src->total_quantity();
    const std::int32_t total_qty = std::max<std::int32_t>(1, dst_qty + src_qty);
    dst->morale = (dst->morale * dst_qty + src->morale * src_qty) / total_qty;
    dst->organization = (dst->organization * dst_qty + src->organization * src_qty) / total_qty;
    dst->experience = (dst->experience * dst_qty + src->experience * src_qty) / total_qty;
    dst->supply_pct = (dst->supply_pct * dst_qty + src->supply_pct * src_qty) / total_qty;
    dst->total_losses += src->total_losses;

    for (const UnitGroup& sg : src->units) {
        if (sg.quantity <= 0 || sg.hp_total <= 0) {
            continue;
        }
        bool merged = false;
        for (UnitGroup& dg : dst->units) {
            if (dg.type == sg.type) {
                const std::int32_t qsum = std::max<std::int32_t>(1, dg.quantity + sg.quantity);
                dg.experience = (dg.experience * dg.quantity + sg.experience * sg.quantity) / qsum;
                dg.quantity += sg.quantity;
                dg.hp_total += sg.hp_total;
                merged = true;
                break;
            }
        }
        if (!merged) {
            dst->units.push_back(sg);
        }
    }

    // Transferir tropas embarcadas sin pérdida ni duplicación al fusionar flotas.
    if (dst->domain == UnitDomain::Naval && !src->embarked_forces.empty()) {
        for (EmbarkedForce& sef : src->embarked_forces) {
            if (sef.total_quantity() <= 0) continue;
            bool found_ef = false;
            for (EmbarkedForce& def : dst->embarked_forces) {
                if (def.army_id == sef.army_id) {
                    const std::int32_t dq = def.total_quantity();
                    const std::int32_t sq = sef.total_quantity();
                    const std::int32_t tq = std::max<std::int32_t>(1, dq + sq);
                    def.morale = (def.morale * dq + sef.morale * sq) / tq;
                    def.organization = (def.organization * dq + sef.organization * sq) / tq;
                    def.experience = (def.experience * dq + sef.experience * sq) / tq;
                    def.supply_pct = (def.supply_pct * dq + sef.supply_pct * sq) / tq;
                    for (const UnitGroup& sg : sef.units) {
                        bool mg = false;
                        for (UnitGroup& dg : def.units) {
                            if (dg.type == sg.type) {
                                const std::int32_t gsum = std::max<std::int32_t>(1, dg.quantity + sg.quantity);
                                dg.experience = (dg.experience * dg.quantity + sg.experience * sg.quantity) / gsum;
                                dg.quantity += sg.quantity;
                                dg.hp_total += sg.hp_total;
                                mg = true;
                                break;
                            }
                        }
                        if (!mg) def.units.push_back(sg);
                    }
                    found_ef = true;
                    break;
                }
            }
            if (!found_ef) {
                dst->embarked_forces.push_back(std::move(sef));
            }
        }
        src->embarked_forces.clear();
    }

    src->units.clear();
    if (dst->general_id == kInvalidGeneralId && src->general_id != kInvalidGeneralId) {
        dst->general_id = src->general_id;
        src->general_id = kInvalidGeneralId;
        if (GeneralState* gs = find_general_state_mut(dst->owner_nation, dst->general_id)) {
            gs->attached_army_id = dst->id;
        }
    }
    src->state = OperationalState::Destroyed;
    if (sim_ != nullptr) {
        rescale_active_hop(*dst, sim_->current_time());
    }
    ++diagnostics_.armies_merged;
    sync_all_nation_upkeep();
    set_status_message("Ejército #%u fusionado en #%u.", source_army_id, target_army_id);
    return core::Error::ok();
}

void MilitarySystem::merge_units_into_army(Army& dst, Army& src) noexcept {
    if (!dst.is_alive() || !src.is_alive() || dst.id == src.id) return;
    const std::int32_t dst_qty = dst.total_quantity();
    const std::int32_t src_qty = src.total_quantity();
    const std::int32_t total_qty = std::max<std::int32_t>(1, dst_qty + src_qty);
    dst.morale = (dst.morale * dst_qty + src.morale * src_qty) / total_qty;
    dst.organization = (dst.organization * dst_qty + src.organization * src_qty) / total_qty;
    dst.experience = (dst.experience * dst_qty + src.experience * src_qty) / total_qty;
    dst.supply_pct = (dst.supply_pct * dst_qty + src.supply_pct * src_qty) / total_qty;
    dst.total_losses += src.total_losses;

    for (const UnitGroup& sg : src.units) {
        if (sg.quantity <= 0 || sg.hp_total <= 0) continue;
        bool merged = false;
        for (UnitGroup& dg : dst.units) {
            if (dg.type == sg.type) {
                const std::int32_t qsum = std::max<std::int32_t>(1, dg.quantity + sg.quantity);
                dg.experience = (dg.experience * dg.quantity + sg.experience * sg.quantity) / qsum;
                dg.quantity += sg.quantity;
                dg.hp_total += sg.hp_total;
                merged = true;
                break;
            }
        }
        if (!merged) {
            dst.units.push_back(sg);
        }
    }
    cancel_pending_delay(src);
    stop_bombardment(src.id);
    cancel_move_order(src.id);
    src.units.clear();
    src.embarked_forces.clear();
    src.state = OperationalState::Destroyed;
    src.active_battle_id = kInvalidMilitaryId;
}

bool MilitarySystem::join_active_battle_or_engage(Army& army, std::uint16_t final_pid, simulation::WorldTime now) noexcept {
    if (world_ == nullptr || final_pid >= world_->provinces.size()) return false;
    float ax = 0.0f, ay = 0.0f;
    army_world_position(army, now, ax, ay);
    const float join_r = config_.road_contact_radius_px;
    const float join_r2 = join_r * join_r;

    ActiveBattle* active_b = nullptr;
    float best_d2 = join_r2 + 1.0f;
    for (ActiveBattle& b : active_battles_) {
        if (b.province_id != final_pid || b.domain != army.domain) continue;
        // Verificar distancia física REAL: una escaramuza en carretera cerca de otra frontera
        // jamás debe absorber ni teletransportar una unidad que llega al centro de la ciudad.
        float bx = b.battle_x;
        float by = b.battle_y;
        if (!b.is_road_skirmish && b.domain == UnitDomain::Land && b.province_id < world_->provinces.size()) {
            bx = world_->provinces[b.province_id].center_x;
            by = world_->provinces[b.province_id].center_y;
        }
        const float dx = ax - bx;
        const float dy = ay - by;
        const float d2 = dx * dx + dy * dy;
        if (d2 <= join_r2 && d2 < best_d2) {
            best_d2 = d2;
            active_b = &b;
        }
    }
    if (active_b != nullptr) {
        const bool friendly_to_def = !are_nations_hostile(army.owner_nation, active_b->defender_nation);
        const bool friendly_to_atk = !are_nations_hostile(army.owner_nation, active_b->attacker_nation);

        if (friendly_to_def) {
            if (Army* def = find_army_mut(active_b->defender_army_id)) {
                if (def->is_alive() && def->id != army.id) {
                    merge_units_into_army(*def, army);
                    army.active_battle_id = active_b->battle_id;
                    army.state = OperationalState::InCombat;
                    cancel_move_order(army.id);
                    return true;
                }
            }
        } else if (friendly_to_atk) {
            if (Army* atk = find_army_mut(active_b->attacker_army_id)) {
                if (atk->is_alive() && atk->id != army.id) {
                    merge_units_into_army(*atk, army);
                    army.active_battle_id = active_b->battle_id;
                    army.state = OperationalState::InCombat;
                    cancel_move_order(army.id);
                    return true;
                }
            }
        } else {
            if (Army* def = find_army_mut(active_b->defender_army_id)) {
                if (def->is_alive() && are_nations_hostile(army.owner_nation, def->owner_nation)) {
                    // Exigir proximidad física REAL con el defensor: estar cerca del punto de
                    // la batalla no basta si el defensor está mucho más lejos (escaramuza en carretera).
                    float def_x = 0.0f, def_y = 0.0f;
                    army_world_position(*def, now, def_x, def_y);
                    const float ddx = ax - def_x;
                    const float ddy = ay - def_y;
                    if ((ddx * ddx + ddy * ddy) <= join_r2) {
                        start_battle(army.id, def->id, final_pid, now, false,
                                     active_b->is_road_skirmish, active_b->battle_x, active_b->battle_y);
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

bool MilitarySystem::destroy_army(std::uint32_t army_id) noexcept {
    Army* a = find_army_mut(army_id);
    if (a == nullptr || a->state == OperationalState::Destroyed) {
        return false;
    }
    if (a->move_event_id != simulation::kInvalidEventId && sim_ != nullptr) {
        sim_->cancel_event(a->move_event_id);
        a->move_event_id = simulation::kInvalidEventId;
    }
    cancel_border_and_contact_events(*a);
    cancel_pending_delay(*a);
    stop_bombardment(army_id);
    a->sub_nodes.clear();
    a->sub_node_index = 0;
    a->has_border_cross = false;
    a->has_road_hold_pos = false;
    stop_forced_march_internal(*a);
    cancel_ops_for_fleet(army_id);
    cancel_amphibious_operation(army_id);
    if (a->domain == UnitDomain::Naval && a->is_carrying_troops()) {
        apply_sinking_casualties(*a, config_.sinking_cargo_loss_pct, a->location_province);
    }
    handle_general_on_army_lost(*a, (sim_ != nullptr) ? sim_->current_time() : 0);
    const std::int32_t remaining = a->total_quantity();
    diagnostics_.total_units_destroyed += static_cast<std::uint64_t>(std::max<std::int32_t>(0, remaining));
    a->total_losses += remaining;
    a->units.clear();
    a->embarked_forces.clear();
    a->state = OperationalState::Destroyed;
    a->amphibious_state = AmphibiousState::None;
    a->active_battle_id = kInvalidMilitaryId;
    sync_all_nation_upkeep();
    return true;
}

void MilitarySystem::compact_destroyed_armies() noexcept {
    if (armies_.empty()) return;
    armies_.erase(
        std::remove_if(armies_.begin(), armies_.end(),
                       [](const Army& a) { return a.state == OperationalState::Destroyed; }),
        armies_.end());
}

ArmyStrengthBreakdown MilitarySystem::evaluate_army_strength(
    std::uint32_t army_id,
    bool is_attacking,
    std::uint16_t battle_province) const noexcept {
    ArmyStrengthBreakdown out = {};
    const Army* army = find_army(army_id);
    if (army == nullptr || !army->is_alive()) {
        return out;
    }

    const std::uint16_t pid = (battle_province != world::kNoProvince) ? battle_province : army->location_province;
    const TerrainModifier tm = terrain_modifier_for_province(pid);

    std::int32_t raw_atk = 0;
    std::int32_t raw_def = 0;
    std::int32_t hp_sum = 0;
    std::int32_t max_hp_sum = 0;
    bool has_inf_or_screen = false;
    bool has_armor_or_art = false;
    bool has_artillery = false;

    for (const UnitGroup& g : army->units) {
        if (g.quantity <= 0 || g.hp_total <= 0) {
            continue;
        }
        const UnitDefinition& def = unit_def(config_, g.type);
        const std::int32_t group_max = std::max<std::int32_t>(1, g.quantity * def.max_hp);
        raw_atk += def.attack * g.quantity;
        raw_def += def.defense * g.quantity;
        hp_sum += g.hp_total;
        max_hp_sum += group_max;

        if (g.type == UnitType::Infantry || g.type == UnitType::Tank || g.type == UnitType::ArmoredCar) {
            has_inf_or_screen = true;
        }
        if (g.type == UnitType::Tank || g.type == UnitType::ArmoredCar || g.type == UnitType::Artillery) {
            has_armor_or_art = true;
        }
        if (g.type == UnitType::Artillery) {
            has_artillery = true;
        }
    }

    const std::int32_t hp_pct = (max_hp_sum > 0) ? clamp_i32((hp_sum * 100) / max_hp_sum, 20, 100) : 0;
    const std::int32_t stack_pct = compute_stack_efficiency(config_, army->total_quantity());
    const std::int32_t morale_pct = clamp_i32(45 + (army->morale * 35 + army->organization * 25) / 100, 40, 110);
    const std::int32_t supply_factor = clamp_i32(55 + (army->supply_pct * 45) / 100, 50, 100);

    std::int32_t combined_pct = 0;
    if (army->domain == UnitDomain::Land) {
        if (has_inf_or_screen && has_armor_or_art) {
            combined_pct = config_.combined_arms_bonus_pct;
        } else if (has_artillery && !has_inf_or_screen) {
            combined_pct = -config_.unscreened_artillery_penalty_pct;
        }
    }

    std::int32_t terrain_atk_pct = 100;
    std::int32_t terrain_def_pct = 100;
    if (army->domain == UnitDomain::Land) {
        terrain_atk_pct = tm.attacker_power_pct;
        terrain_def_pct = tm.defender_power_pct;
    }

    const auto apply_chain = [&](std::int32_t base_val, std::int32_t terrain_pct, bool atk_side) -> std::int32_t {
        std::int64_t v = base_val;
        v = (v * hp_pct) / 100;
        v = (v * stack_pct) / 100;
        v = (v * morale_pct) / 100;
        v = (v * supply_factor) / 100;
        v = (v * (100 + combined_pct)) / 100;
        v = (v * terrain_pct) / 100;
        if (army->isolated) {
            v = (v * config_.isolated_combat_power_pct) / 100;
        }
        // Modificadores por postura de combate (Ofensiva / Defensiva / Pasiva).
        if (army->posture == CombatPosture::Offensive) {
            const std::int32_t mod = atk_side ? config_.posture_offensive_atk_pct
                                              : config_.posture_offensive_def_pct;
            v = (v * (100 + mod)) / 100;
        } else if (army->posture == CombatPosture::Defensive && !atk_side) {
            v = (v * (100 + config_.posture_defensive_def_pct)) / 100;
        }
        // Bonificación de atrincheramiento para guarniciones estacionarias.
        if (!atk_side && army->garrison_mode && army->garrison_entrench_hours > 0 &&
            army->location_province == army->garrison_province) {
            const std::int32_t gbonus = std::min<std::int32_t>(
                config_.garrison_max_def_bonus_pct,
                (army->garrison_entrench_hours * config_.garrison_max_def_bonus_pct) / 12);
            v = (v * (100 + gbonus)) / 100;
        }
        // Bonificación de combate del General al mando.
        const std::int32_t gen_mod = atk_side
            ? army_general_skill_pct(*army, GeneralSkillType::AttackPct)
            : army_general_skill_pct(*army, GeneralSkillType::DefensePct);
        if (gen_mod > 0) {
            v = (v * (100 + gen_mod)) / 100;
        }
        return static_cast<std::int32_t>(std::max<std::int64_t>(base_val > 0 ? 1 : 0, v));
    };

    out.raw_attack = raw_atk;
    out.raw_defense = raw_def;
    out.effective_attack = apply_chain(raw_atk, terrain_atk_pct, true);
    out.effective_defense = apply_chain(raw_def, terrain_def_pct, false);
    out.stack_efficiency_pct = stack_pct;
    out.morale_factor_pct = morale_pct;
    out.combined_arms_pct = combined_pct;
    out.terrain_attack_pct = is_attacking ? terrain_atk_pct : 100;
    out.terrain_defense_pct = is_attacking ? 100 : terrain_def_pct;
    out.general_attack_pct = army_general_skill_pct(*army, GeneralSkillType::AttackPct);
    out.general_defense_pct = army_general_skill_pct(*army, GeneralSkillType::DefensePct);
    out.general_speed_pct = army_general_skill_pct(*army, GeneralSkillType::SpeedPct);
    out.max_range_hops = army_max_range_hops(config_, *army);
    out.slowest_speed_px_h = army_slowest_speed(config_, *army);
    return out;
}

void MilitarySystem::set_geo_scale(const geo::GeoScaleEngine& scale) noexcept {
    geo_scale_ = scale;
    config_.map_km_per_px = geo_scale_.mean_km_per_map_px();
}

double MilitarySystem::province_dist_km(std::uint16_t a, std::uint16_t b) const noexcept {
    if (world_ == nullptr || a >= world_->provinces.size() || b >= world_->provinces.size()) {
        return 0.0;
    }
    const auto& pa = world_->provinces[a];
    const auto& pb = world_->provinces[b];
    return geo_scale_.distance_km_map(pa.center_x, pa.center_y, pb.center_x, pb.center_y);
}

float MilitarySystem::unit_bombard_range_km(UnitType type) const noexcept {
    // NOTA DE REFERENCIA: La distancia mínima y efectiva de referencia para el alcance de fuego
    // y bombardeo en el juego es el alcance base de la artillería (Artillery).
    // Se triplica el alcance para proporcionar utilidad táctica real.
    return geo_scale_.unit_metrics(type).attack_range_km * 3.0f;
}

float MilitarySystem::army_bombard_range_km(std::uint32_t army_id) const noexcept {
    const Army* army = find_army(army_id);
    if (army == nullptr || !army->is_alive()) {
        return 0.0f;
    }
    float best = 0.0f;
    for (const UnitGroup& g : army->units) {
        if (g.quantity <= 0 || g.hp_total <= 0) {
            continue;
        }
        best = std::max(best, unit_bombard_range_km(g.type));
    }
    const std::int32_t gen_rng = army_general_skill_pct(*army, GeneralSkillType::ArtilleryRangePct);
    if (best > 0.0f && gen_rng > 0) {
        best *= (100.0f + static_cast<float>(gen_rng)) / 100.0f;
    }
    return best;
}

float MilitarySystem::unit_view_range_km(UnitType type) const noexcept {
    return geo_scale_.unit_metrics(type).view_range_km;
}

float MilitarySystem::army_view_range_km(std::uint32_t army_id) const noexcept {
    const Army* army = find_army(army_id);
    if (army == nullptr || !army->is_alive()) {
        return 0.0f;
    }
    float best = 0.0f;
    for (const UnitGroup& g : army->units) {
        if (g.quantity <= 0 || g.hp_total <= 0) {
            continue;
        }
        best = std::max(best, unit_view_range_km(g.type));
    }
    const std::int32_t gen_vis = army_general_skill_pct(*army, GeneralSkillType::ReconVisionPct);
    if (best > 0.0f && gen_vis > 0) {
        best *= (100.0f + static_cast<float>(gen_vis)) / 100.0f;
    }
    return best;
}

float MilitarySystem::army_identify_range_km(std::uint32_t army_id) const noexcept {
    const Army* army = find_army(army_id);
    if (army == nullptr || !army->is_alive()) {
        return 0.0f;
    }
    float best = 0.0f;
    for (const UnitGroup& g : army->units) {
        if (g.quantity <= 0 || g.hp_total <= 0) {
            continue;
        }
        best = std::max(best, geo_scale_.unit_metrics(g.type).identify_range_km);
    }
    const std::int32_t gen_vis = army_general_skill_pct(*army, GeneralSkillType::ReconVisionPct);
    if (best > 0.0f && gen_vis > 0) {
        best *= (100.0f + static_cast<float>(gen_vis)) / 100.0f;
    }
    return best;
}

float MilitarySystem::air_operational_range_km(UnitType type) const noexcept {
    return geo_scale_.unit_metrics(type).air_operational_range_km;
}

bool MilitarySystem::is_army_detected_by_nation(
    std::uint32_t target_army_id,
    std::uint8_t observer_nation,
    bool* out_identified) const noexcept {
    if (out_identified != nullptr) {
        *out_identified = false;
    }
    const Army* target = find_army(target_army_id);
    if (target == nullptr || !target->is_alive()) {
        return false;
    }
    if (target->owner_nation == observer_nation) {
        if (out_identified != nullptr) *out_identified = true;
        return true;
    }

    const simulation::WorldTime now = (sim_ != nullptr) ? sim_->current_time() : 0;
    float tx = 0.0f, ty = 0.0f;
    army_world_position(*target, now, tx, ty);

    const bool target_is_sub = army_is_submarine_only(*target);
    const bool sub_in_combat = (target->active_battle_id != kInvalidMilitaryId);
    bool detected = false;
    bool identified = false;

    for (const Army& obs : armies_) {
        if (!obs.is_alive() || obs.owner_nation != observer_nation) {
            continue;
        }
        float ox = 0.0f, oy = 0.0f;
        army_world_position(obs, now, ox, oy);
        const double dist_km = geo_scale_.distance_km_map(ox, oy, tx, ty);

        const float obs_view_km = army_view_range_km(obs.id);
        const float obs_ident_km = army_identify_range_km(obs.id);

        if (target_is_sub && !sub_in_combat) {
            // En Supremacy 1914 los submarinos permanecen invisibles ante tropas ordinarias
            // salvo combate activo o patrulla aérea/navíos escolta dentro del anillo cercano.
            bool has_asw_or_patrol = (obs.domain == UnitDomain::Naval) ||
                (obs.domain == UnitDomain::Air &&
                 (obs.air_mission == AirMission::Patrol || obs.air_mission == AirMission::Intercept));
            if (has_asw_or_patrol && dist_km <= static_cast<double>(obs_ident_km)) {
                detected = true;
                identified = true;
            }
            continue;
        }

        if (dist_km <= static_cast<double>(obs_view_km)) {
            detected = true;
        }
        if (dist_km <= static_cast<double>(obs_ident_km)) {
            identified = true;
        }
    }

    if (out_identified != nullptr) {
        *out_identified = identified;
    }
    return detected;
}

float MilitarySystem::unit_bombard_range_px(UnitType type) const noexcept {
    // NOTA DE REFERENCIA: La distancia mínima y efectiva de referencia para el alcance de fuego
    // y bombardeo en el juego es el alcance de la artillería (artillery_range_px).
    // Se triplica el alcance para proporcionar utilidad táctica real.
    const UnitDefinition& def = unit_def(config_, type);
    if (def.range_hops == 0U || def.attack <= 0) {
        return 0.0f;
    }
    if (geo_scale_.is_bound_to_projection()) {
        if (type == UnitType::Artillery && config_.artillery_range_px > 0.0f) return config_.artillery_range_px * 3.0f;
        if (type == UnitType::RailroadGun && config_.railroad_gun_range_px > 0.0f) return config_.railroad_gun_range_px * 3.0f;
        if ((type == UnitType::Cruiser || type == UnitType::Battleship) && config_.naval_bombard_range_px > 0.0f) {
            return std::max(config_.naval_bombard_range_px * 3.0f, 18.0f);
        }
        const float km = unit_bombard_range_km(type);
        if (km > 0.0f) {
            const float px = geo_scale_.km_to_map_px(km);
            if (type == UnitType::Cruiser || type == UnitType::Battleship) {
                return std::max(px, 18.0f);
            }
            if ((type == UnitType::Fighter || type == UnitType::Bomber) &&
                world_ != nullptr && world_->provinces.size() > 40U) {
                const float factor = (type == UnitType::Bomber) ? 1.5f : 1.4f;
                return geo_scale_.km_to_map_px(km * factor);
            }
            return px;
        }
    }
    const float art_r = (config_.artillery_range_px > 0.0f)
                            ? config_.artillery_range_px * 3.0f
                            : std::clamp(avg_neighbor_dist_px_ * 1.65f * 3.0f, 120.0f, 900.0f);
    switch (type) {
        case UnitType::Artillery:
            return art_r;
        case UnitType::RailroadGun:
            return (config_.railroad_gun_range_px > 0.0f)
                       ? config_.railroad_gun_range_px * 3.0f
                       : art_r * 2.1f;
        case UnitType::Cruiser:
        case UnitType::Battleship:
            return (config_.naval_bombard_range_px > 0.0f)
                       ? config_.naval_bombard_range_px * 3.0f
                       : std::max(art_r * 1.35f, static_cast<float>(config_.max_naval_hop_distance_px) * 0.65f);
        case UnitType::Fighter:
        case UnitType::Bomber:
            return static_cast<float>(config_.max_air_hop_distance_px);
        default:
            return art_r * static_cast<float>(def.range_hops);
    }
}

float MilitarySystem::army_bombard_range_px(std::uint32_t army_id) const noexcept {
    const Army* army = find_army(army_id);
    if (army == nullptr || !army->is_alive()) {
        return 0.0f;
    }
    float best = 0.0f;
    for (const UnitGroup& g : army->units) {
        if (g.quantity <= 0 || g.hp_total <= 0) {
            continue;
        }
        best = std::max(best, unit_bombard_range_px(g.type));
    }
    const std::int32_t gen_rng = army_general_skill_pct(*army, GeneralSkillType::ArtilleryRangePct);
    if (best > 0.0f && gen_rng > 0) {
        best *= (100.0f + static_cast<float>(gen_rng)) / 100.0f;
    }
    return best;
}

ArmyStrengthBreakdown MilitarySystem::evaluate_ranged_bombard_strength(
    std::uint32_t army_id,
    float target_dist_px,
    std::uint16_t target_province) const noexcept {
    ArmyStrengthBreakdown out = {};
    const Army* army = find_army(army_id);
    if (army == nullptr || !army->is_alive()) {
        return out;
    }
    const std::uint16_t pid = (target_province != world::kNoProvince) ? target_province : army->location_province;
    const TerrainModifier tm = terrain_modifier_for_province(pid);
    const std::int32_t gen_rng = army_general_skill_pct(*army, GeneralSkillType::ArtilleryRangePct);
    const std::int32_t gen_atk = army_general_skill_pct(*army, GeneralSkillType::AttackPct);
    const float rng_scale = 1.0f + static_cast<float>(std::max<std::int32_t>(0, gen_rng)) / 100.0f;

    std::int32_t raw_atk = 0;
    std::int32_t hp_sum = 0;
    std::int32_t max_hp_sum = 0;
    std::int32_t ranged_qty = 0;

    for (const UnitGroup& g : army->units) {
        if (g.quantity <= 0 || g.hp_total <= 0) {
            continue;
        }
        const UnitDefinition& def = unit_def(config_, g.type);
        const std::int32_t group_max = std::max<std::int32_t>(1, g.quantity * def.max_hp);
        hp_sum += g.hp_total;
        max_hp_sum += group_max;

        const float urange = unit_bombard_range_px(g.type) * rng_scale;
        if (urange > 0.0f && def.attack > 0 &&
            (target_dist_px < 0.0f || (urange + 1.0f) >= target_dist_px)) {
            raw_atk += def.attack * g.quantity;
            ranged_qty += g.quantity;
        }
    }

    const std::int32_t hp_pct = (max_hp_sum > 0) ? clamp_i32((hp_sum * 100) / max_hp_sum, 20, 100) : 0;
    const std::int32_t stack_pct = compute_stack_efficiency(config_, army->total_quantity());
    const std::int32_t morale_pct = clamp_i32(45 + (army->morale * 35 + army->organization * 25) / 100, 40, 110);
    const std::int32_t supply_factor = clamp_i32(55 + (army->supply_pct * 45) / 100, 50, 100);

    std::int32_t eff_atk = 0;
    if (raw_atk > 0) {
        std::int64_t v = raw_atk;
        v = (v * hp_pct) / 100;
        v = (v * stack_pct) / 100;
        v = (v * morale_pct) / 100;
        v = (v * supply_factor) / 100;
        if (army->isolated) {
            v = (v * config_.isolated_combat_power_pct) / 100;
        }
        if (army->posture == CombatPosture::Offensive) {
            v = (v * (100 + config_.posture_offensive_atk_pct)) / 100;
        }
        if (gen_atk > 0) {
            v = (v * (100 + gen_atk)) / 100;
        }
        eff_atk = static_cast<std::int32_t>(std::max<std::int64_t>(1, v));
    }

    out.raw_attack = raw_atk;
    out.raw_defense = ranged_qty;
    out.effective_attack = eff_atk;
    out.effective_defense = 0;
    out.stack_efficiency_pct = stack_pct;
    out.morale_factor_pct = morale_pct;
    out.combined_arms_pct = 0;
    out.terrain_attack_pct = 100;
    out.terrain_defense_pct = tm.ranged_defense_pct;
    out.general_attack_pct = gen_atk;
    out.general_defense_pct = army_general_skill_pct(*army, GeneralSkillType::DefensePct);
    out.general_speed_pct = army_general_skill_pct(*army, GeneralSkillType::SpeedPct);
    out.max_range_hops = army_max_range_hops(config_, *army);
    out.slowest_speed_px_h = army_slowest_speed(config_, *army);
    return out;
}

std::array<std::int64_t, economy::kResourceCount> MilitarySystem::nation_upkeep(
    std::uint8_t nation_id) const noexcept {
    std::array<std::int64_t, economy::kResourceCount> total = {};
    for (const Army& a : armies_) {
        if (!a.is_alive()) {
            continue;
        }
        if (a.owner_nation == nation_id && !a.is_auto_transport) {
            for (const UnitGroup& g : a.units) {
                if (g.quantity <= 0) {
                    continue;
                }
                const UnitDefinition& def = unit_def(config_, g.type);
                for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
                    total[r] += def.upkeep_per_cycle[r] * static_cast<std::int64_t>(g.quantity);
                }
            }
        }
        // Mantener el coste económico de las tropas embarcadas en flotas.
        for (const EmbarkedForce& ef : a.embarked_forces) {
            if (ef.owner_nation != nation_id) {
                continue;
            }
            for (const UnitGroup& g : ef.units) {
                if (g.quantity <= 0) {
                    continue;
                }
                const UnitDefinition& def = unit_def(config_, g.type);
                for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
                    total[r] += def.upkeep_per_cycle[r] * static_cast<std::int64_t>(g.quantity);
                }
            }
        }
    }
    if (world_ != nullptr) {
        for (const ProvinceInfrastructure& pi : infra_) {
            if (!pi.has_railroad || pi.province_id >= world_->provinces.size()) {
                continue;
            }
            if (rail_active_fn_ != nullptr && !rail_active_fn_(rail_active_ctx_, pi.province_id)) {
                continue; // Ferrocarril apagado, suspendido o destruido => 0 mantenimiento
            }
            if (world_->provinces[pi.province_id].nation_id == nation_id) {
                for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
                    total[r] += config_.railroad_upkeep_per_day[r];
                }
            }
        }
    }
    return total;
}

void MilitarySystem::sync_all_nation_upkeep() noexcept {
    if (world_ == nullptr || econ_ == nullptr) {
        return;
    }
    const std::size_t ncount = world_->nations.size();
    std::vector<std::int32_t> unit_orders(ncount, 0);
    std::vector<std::int32_t> damaged_hp(ncount, 0);
    std::vector<std::int32_t> upgrade_backlog(ncount, 0);

    for (const ProductionOrder& po : production_orders_) {
        if (po.nation_id < ncount) {
            ++unit_orders[po.nation_id];
        }
    }
    for (const Army& a : armies_) {
        if (!a.is_alive() || a.owner_nation >= ncount) continue;
        const std::int32_t max_h = a.max_hp_total(config_);
        const std::int32_t cur_h = a.total_hp();
        if (max_h > cur_h) {
            damaged_hp[a.owner_nation] += (max_h - cur_h);
        }
        if (a.morale < 65 || a.organization < 65) {
            ++upgrade_backlog[a.owner_nation];
        }
    }

    for (std::size_t ni = 0; ni < ncount; ++ni) {
        const std::uint8_t nid = static_cast<std::uint8_t>(ni);
        const bool keep_at_war = (econ_->nation_economy(nid) != nullptr)
            ? econ_->nation_economy(nid)->ic.at_war
            : false;
        econ_->set_military_upkeep(nid, nation_upkeep(nid));
        econ_->set_nation_military_load(nid, unit_orders[ni], damaged_hp[ni], upgrade_backlog[ni], keep_at_war);
    }
}

// ============================================================================
// Movimiento y rutas por grafo
// ============================================================================

bool MilitarySystem::can_step_between(
    UnitDomain domain,
    std::uint16_t from_pid,
    std::uint16_t to_pid,
    float& out_dist_px) const noexcept {
    if (world_ == nullptr || from_pid >= world_->provinces.size() || to_pid >= world_->provinces.size() ||
        from_pid == to_pid) {
        return false;
    }
    // Separación estricta: las unidades navales nunca usan el grafo terrestre ni saltan por provincia.
    if (domain == UnitDomain::Naval) {
        out_dist_px = 0.0f;
        return false;
    }

    const world::Province& a = world_->provinces[from_pid];
    const float dist = province_dist_px(*world_, from_pid, to_pid);
    out_dist_px = std::max(8.0f, dist);

    if (domain == UnitDomain::Air) {
        if (geo_scale_.is_bound_to_projection()) {
            const double d_km = province_dist_km(from_pid, to_pid);
            const double max_hop_km = (world_->provinces.size() > 40U) ? 525.0 : 350.0;
            return d_km <= max_hop_km;
        }
        return dist <= static_cast<float>(config_.max_air_hop_distance_px);
    }

    // Dominio terrestre: únicamente entre provincias vecinas en el grafo.
    for (const world::ProvinceNeighbor& nb : a.neighbors) {
        if (nb.province_id == to_pid) {
            return true;
        }
    }
    return false;
}

bool MilitarySystem::is_railroad_gun_army(const Army& army) const noexcept {
    for (const UnitGroup& g : army.units) {
        if (g.quantity > 0 && g.type == UnitType::RailroadGun) {
            return true;
        }
    }
    return false;
}

bool MilitarySystem::is_observation_balloon_only(const Army& army) const noexcept {
    bool has_balloon = false;
    for (const UnitGroup& g : army.units) {
        if (g.quantity <= 0) continue;
        if (g.type == UnitType::ObservationBalloon) {
            has_balloon = true;
        } else {
            return false;
        }
    }
    return has_balloon;
}

bool MilitarySystem::can_step_between_for_army(
    const Army& army,
    std::uint16_t from_pid,
    std::uint16_t to_pid,
    float& out_dist_px) const noexcept {
    if (!can_step_between(army.domain, from_pid, to_pid, out_dist_px)) {
        return false;
    }
    if (army.domain == UnitDomain::Land && is_railroad_gun_army(army)) {
        if (from_pid >= infra_.size() || to_pid >= infra_.size()) {
            return false;
        }
        const bool from_ok = infra_[from_pid].has_railroad &&
                             (rail_active_fn_ == nullptr || rail_active_fn_(rail_active_ctx_, from_pid));
        const bool to_ok = infra_[to_pid].has_railroad &&
                           (rail_active_fn_ == nullptr || rail_active_fn_(rail_active_ctx_, to_pid));
        if (!from_ok || !to_ok) {
            return false;
        }
    }
    if (army.domain == UnitDomain::Air && is_observation_balloon_only(army)) {
        // Los globos de observación acompañan al ejército por tierra entre provincias adyacentes,
        // sin quedar bloqueados en provincias grandes (ej. Marruecos) por el tope de salto corto.
        return can_step_between(UnitDomain::Land, from_pid, to_pid, out_dist_px);
    }
    return true;
}

const ProvinceInfrastructure* MilitarySystem::province_infrastructure(
    std::uint16_t province_id) const noexcept {
    if (province_id >= infra_.size()) {
        return nullptr;
    }
    return &infra_[province_id];
}

bool MilitarySystem::nation_has_coal_for_rail(std::uint8_t nation_id) const noexcept {
    if (econ_ == nullptr) {
        return false;
    }
    const economy::NationalEconomy* ne = econ_->nation_economy(nation_id);
    if (ne == nullptr) {
        return false;
    }
    return ne->resources[static_cast<std::size_t>(economy::ResourceId::Coal)].stock > 0;
}

bool MilitarySystem::is_railroad_operational_for(
    std::uint16_t province_id,
    std::uint8_t army_nation) const noexcept {
    if (world_ == nullptr || province_id >= infra_.size() || province_id >= world_->provinces.size()) {
        return false;
    }
    if (!infra_[province_id].has_railroad) {
        return false;
    }
    if (rail_active_fn_ != nullptr && !rail_active_fn_(rail_active_ctx_, province_id)) {
        return false;
    }
    const std::uint8_t owner = world_->provinces[province_id].nation_id;
    if (!can_nation_transit(army_nation, owner) || are_nations_hostile(army_nation, owner)) {
        return false;
    }
    return nation_has_coal_for_rail(owner);
}

bool MilitarySystem::is_harbor_operational_for(
    std::uint16_t province_id,
    std::uint8_t army_nation) const noexcept {
    if (world_ == nullptr || province_id >= infra_.size() || province_id >= world_->provinces.size()) {
        return false;
    }
    if (!infra_[province_id].has_harbor) {
        return false;
    }
    if (harbor_active_fn_ != nullptr && !harbor_active_fn_(harbor_active_ctx_, province_id)) {
        return false;
    }
    const std::uint8_t owner = world_->provinces[province_id].nation_id;
    return can_nation_transit(army_nation, owner) && !are_nations_hostile(army_nation, owner);
}

std::int32_t MilitarySystem::territory_speed_modifier_pct(
    std::uint8_t army_nation,
    std::uint16_t province_id) const noexcept {
    if (world_ == nullptr || province_id >= world_->provinces.size()) {
        return 100;
    }
    const std::uint8_t owner = world_->provinces[province_id].nation_id;
    if (owner == army_nation) {
        return config_.own_territory_speed_pct;
    }
    if (owner < world_->nations.size() &&
        can_nation_transit(army_nation, owner) &&
        !are_nations_hostile(army_nation, owner)) {
        return config_.allied_territory_speed_pct;
    }
    return config_.enemy_territory_speed_pct;
}

std::int32_t MilitarySystem::army_hp_speed_modifier_pct(const Army& army) const noexcept {
    const std::int32_t max_hp = army.max_hp_total(config_);
    if (max_hp <= 0) {
        return 100;
    }
    const std::int32_t hp_pct = clamp_i32((army.total_hp() * 100) / max_hp, 0, 100);
    const std::int32_t thr = std::max<std::int32_t>(1, config_.low_hp_slowdown_threshold_pct);
    if (hp_pct >= thr) {
        return 100;
    }
    const std::int32_t min_pct = clamp_i32(config_.low_hp_min_speed_pct, 10, 100);
    const std::int32_t scaled = min_pct + ((100 - min_pct) * hp_pct) / thr;
    return clamp_i32(scaled, min_pct, 100);
}

bool MilitarySystem::land_hop_crossing_point(
    std::uint16_t from_pid,
    std::uint16_t to_pid,
    float& out_bx,
    float& out_by) const noexcept {
    out_bx = 0.0f;
    out_by = 0.0f;
    if (world_ == nullptr || from_pid >= world_->provinces.size() || to_pid >= world_->provinces.size()) {
        return false;
    }
    for (const world::ProvinceNeighbor& nb : world_->provinces[from_pid].neighbors) {
        if (nb.province_id == to_pid && nb.has_border_point) {
            out_bx = nb.border_x;
            out_by = nb.border_y;
            return true;
        }
    }
    return false;
}

float MilitarySystem::land_hop_distance_px(
    std::uint16_t from_pid,
    std::uint16_t to_pid) const noexcept {
    if (world_ == nullptr || from_pid >= world_->provinces.size() || to_pid >= world_->provinces.size()) {
        return 0.0f;
    }
    float bx = 0.0f, by = 0.0f;
    if (land_hop_crossing_point(from_pid, to_pid, bx, by)) {
        const auto& a = world_->provinces[from_pid];
        const auto& b = world_->provinces[to_pid];
        const float d1 = std::sqrt((bx - a.center_x) * (bx - a.center_x) + (by - a.center_y) * (by - a.center_y));
        const float d2 = std::sqrt((b.center_x - bx) * (b.center_x - bx) + (b.center_y - by) * (b.center_y - by));
        return std::max(8.0f, d1 + d2);
    }
    return std::max(8.0f, province_dist_px(*world_, from_pid, to_pid));
}

std::int64_t MilitarySystem::compute_land_subnode_seconds(
    const Army& army,
    std::uint16_t province_id,
    std::uint16_t other_province_id,
    float dist_px,
    double override_dist_km) const noexcept {
    const bool use_metric = geo_scale_.is_bound_to_projection();
    const float safe_dist = std::max(1.0f, dist_px);
    double base = use_metric
        ? static_cast<double>(army_slowest_kmh(geo_scale_, army))
        : static_cast<double>(army_slowest_speed(config_, army));
    if (base <= 0.0) {
        base = use_metric ? 36.0 : 3.0;
    }
    const std::int32_t hp_pct = army_hp_speed_modifier_pct(army);
    const std::int32_t supply_pct = (army.state == OperationalState::LowSupply) ? 75 : 100;
    const std::int32_t fm_pct =
        (army.forced_march && army.state != OperationalState::LowSupply &&
         army.state != OperationalState::Retreating)
            ? (100 + config_.forced_march_speed_bonus_pct)
            : 100;

    const bool rail_on = is_railroad_operational_for(province_id, army.owner_nation);
    const bool rail_other = (other_province_id != world::kNoProvince) &&
                            is_railroad_operational_for(other_province_id, army.owner_nation);
    const bool connected_rail = rail_on && rail_other;

    const TerrainModifier tm = terrain_modifier_for_province(province_id);
    std::int32_t terrain_pct = tm.land_speed_pct;
    if (rail_on && terrain_pct < 100 && config_.railroad_terrain_mitigation_pct > 0) {
        terrain_pct += ((100 - terrain_pct) * config_.railroad_terrain_mitigation_pct) / 100;
        terrain_pct = std::min<std::int32_t>(100, terrain_pct);
    }
    const std::int32_t terr_pct = territory_speed_modifier_pct(army.owner_nation, province_id);
    const bool railgun_army = is_railroad_gun_army(army);
    double spd = base;
    if (rail_on && !railgun_army) {
        const std::int32_t r_pct = connected_rail ? config_.connected_railroad_speed_pct
                                                  : config_.railroad_speed_pct;
        spd *= static_cast<double>(r_pct) / 100.0;
        if (config_.railroad_max_base_speed_px_h > 0.0f) {
            const double cap = use_metric
                ? (static_cast<double>(config_.railroad_max_base_speed_px_h) * static_cast<double>(geo::GeoScaleEngine::kDefaultReferenceKmPerPx))
                : static_cast<double>(config_.railroad_max_base_speed_px_h);
            spd = std::min(spd, cap);
        }
    } else if (!rail_on && !railgun_army) {
        // La marcha forzada acelera marchas a pie/carretera, no la velocidad de locomotoras ni cañones ferroviarios.
        spd *= static_cast<double>(fm_pct) / 100.0;
    }
    spd *= static_cast<double>(terrain_pct) / 100.0;
    spd *= static_cast<double>(terr_pct) / 100.0;
    spd *= static_cast<double>(hp_pct) / 100.0;
    spd *= static_cast<double>(supply_pct) / 100.0;
    spd = std::max(use_metric ? 5.0 : 0.45, spd);

    const double span = use_metric
        ? ((override_dist_km >= 0.0) ? override_dist_km : static_cast<double>(geo_scale_.map_px_to_km(safe_dist)))
        : static_cast<double>(safe_dist);
    const double h = span / spd;
    return std::max<std::int64_t>(
        90, static_cast<std::int64_t>(std::ceil(h * static_cast<double>(simulation::kSecondsPerHour))));
}

void MilitarySystem::compute_land_hop_segments(
    const Army& army,
    std::uint16_t from_pid,
    std::uint16_t to_pid,
    float& out_d1,
    float& out_d2,
    std::int64_t& out_sec1,
    std::int64_t& out_sec2) const noexcept {
    out_d1 = 4.0f;
    out_d2 = 4.0f;
    out_sec1 = 300;
    out_sec2 = 300;
    if (world_ == nullptr || from_pid >= world_->provinces.size() || to_pid >= world_->provinces.size()) {
        return;
    }
    float bx = 0.0f, by = 0.0f;
    double d1_km = -1.0, d2_km = -1.0;
    if (land_hop_crossing_point(from_pid, to_pid, bx, by)) {
        const auto& a = world_->provinces[from_pid];
        const auto& b = world_->provinces[to_pid];
        out_d1 = std::max(2.0f, std::sqrt((bx - a.center_x) * (bx - a.center_x) + (by - a.center_y) * (by - a.center_y)));
        out_d2 = std::max(2.0f, std::sqrt((b.center_x - bx) * (b.center_x - bx) + (b.center_y - by) * (b.center_y - by)));
        if (geo_scale_.is_bound_to_projection()) {
            d1_km = geo_scale_.distance_km_map(a.center_x, a.center_y, bx, by);
            d2_km = geo_scale_.distance_km_map(bx, by, b.center_x, b.center_y);
        }
    } else {
        const float total_d = std::max(8.0f, province_dist_px(*world_, from_pid, to_pid));
        out_d1 = total_d * 0.5f;
        out_d2 = total_d * 0.5f;
        if (geo_scale_.is_bound_to_projection()) {
            const double total_km = province_dist_km(from_pid, to_pid);
            d1_km = total_km * 0.5;
            d2_km = total_km * 0.5;
        }
    }

    // Cada salto terrestre completo se divide en 2 tramos discretos continuos (A -> frontera y frontera -> B).
    out_sec1 = std::max<std::int64_t>(180, compute_land_subnode_seconds(army, from_pid, to_pid, out_d1, d1_km));
    out_sec2 = std::max<std::int64_t>(180, compute_land_subnode_seconds(army, to_pid, from_pid, out_d2, d2_km));
}

float MilitarySystem::effective_army_speed_px_h(
    std::uint32_t army_id,
    std::uint16_t in_province) const noexcept {
    const Army* army = find_army(army_id);
    if (army == nullptr || !army->is_alive()) {
        return 0.0f;
    }
    const bool use_metric = geo_scale_.is_bound_to_projection();
    const float base = use_metric
        ? army_slowest_kmh(geo_scale_, *army)
        : army_slowest_speed(config_, *army);
    if (base <= 0.0f) {
        return 0.0f;
    }
    double spd = static_cast<double>(base);
    if (army->domain == UnitDomain::Land) {
        const std::uint16_t pid = (in_province != world::kNoProvince) ? in_province : army->location_province;
        const bool rail_on = (world_ != nullptr && pid < world_->provinces.size()) &&
                             is_railroad_operational_for(pid, army->owner_nation);
        bool connected_rail = false;
        if (rail_on && !army->route.empty() && army->route_index < army->route.size()) {
            const std::uint16_t nxt = army->route[army->route_index];
            connected_rail = is_railroad_operational_for(nxt, army->owner_nation);
        }
        const bool railgun_army = is_railroad_gun_army(*army);
        if (rail_on && !railgun_army) {
            const std::int32_t r_pct = connected_rail ? config_.connected_railroad_speed_pct
                                                      : config_.railroad_speed_pct;
            spd *= static_cast<double>(r_pct) / 100.0;
            if (config_.railroad_max_base_speed_px_h > 0.0f) {
                const double cap = use_metric
                    ? (static_cast<double>(config_.railroad_max_base_speed_px_h) * static_cast<double>(geo::GeoScaleEngine::kDefaultReferenceKmPerPx))
                    : static_cast<double>(config_.railroad_max_base_speed_px_h);
                spd = std::min(spd, cap);
            }
        } else if (!rail_on && !railgun_army && army->forced_march && army->state != OperationalState::LowSupply) {
            spd *= static_cast<double>(100 + config_.forced_march_speed_bonus_pct) / 100.0;
        }
        if (world_ != nullptr && pid < world_->provinces.size()) {
            const TerrainModifier tm = terrain_modifier_for_province(pid);
            std::int32_t terrain_pct = tm.land_speed_pct;
            if (rail_on && terrain_pct < 100 && config_.railroad_terrain_mitigation_pct > 0) {
                terrain_pct += ((100 - terrain_pct) * config_.railroad_terrain_mitigation_pct) / 100;
                terrain_pct = std::min<std::int32_t>(100, terrain_pct);
            }
            spd *= static_cast<double>(terrain_pct) / 100.0;
            spd *= static_cast<double>(territory_speed_modifier_pct(army->owner_nation, pid)) / 100.0;
        }
    }
    spd *= static_cast<double>(army_hp_speed_modifier_pct(*army)) / 100.0;
    const std::int32_t gen_spd = army_general_skill_pct(*army, GeneralSkillType::SpeedPct);
    if (gen_spd > 0) {
        spd *= static_cast<double>(100 + gen_spd) / 100.0;
    }
    if (army->state == OperationalState::LowSupply) {
        spd *= 0.75;
    }
    if (use_metric) {
        const double kmh = std::max(5.0, spd);
        return std::max(0.45f, geo_scale_.km_to_map_px(static_cast<float>(kmh)));
    }
    return static_cast<float>(std::max(0.45, spd));
}

std::int32_t MilitarySystem::effective_army_speed_kmh(
    std::uint32_t army_id,
    std::uint16_t in_province) const noexcept {
    const float px_h = effective_army_speed_px_h(army_id, in_province);
    if (px_h <= 0.0f) {
        return 0;
    }
    const double kmh = static_cast<double>(px_h) * static_cast<double>(std::max(0.01f, geo_scale_.mean_km_per_map_px()));
    return std::max<std::int32_t>(1, static_cast<std::int32_t>(std::lround(kmh)));
}

std::int64_t MilitarySystem::remaining_route_seconds(
    std::uint32_t army_id,
    simulation::WorldTime now) const noexcept {
    const Army* army = find_army(army_id);
    if (army == nullptr || !army->is_alive()) {
        return 0;
    }
    if (const auto* op = find_amphibious_op_for_army(army->id)) {
        return std::max<std::int64_t>(0, op->eta_time - now);
    }
    std::int64_t rem = 0;
    if (army->delay_event_id != simulation::kInvalidEventId && army->delay_until_time > now) {
        rem += (army->delay_until_time - now);
        if (army->delayed_destination_province != world::kNoProvince) {
            std::vector<std::uint16_t> tmp_route;
            float tmp_dist = 0.0f;
            std::int64_t tmp_sec = 0;
            if (find_route(army_id, army->delayed_destination_province, tmp_route, tmp_dist, tmp_sec).is_ok()) {
                rem += tmp_sec;
            }
        }
        return rem;
    }
    if (army->move_event_id != simulation::kInvalidEventId && army->move_eta_time > now) {
        rem += (army->move_eta_time - now);
    }
    if (army->domain == UnitDomain::Naval) {
        for (std::size_t i = army->naval_route_index + 1U; i + 1U < army->naval_route.size(); ++i) {
            const NavalNode* a = naval_graph_.node(army->naval_route[i]);
            const NavalNode* b = naval_graph_.node(army->naval_route[i + 1U]);
            if (a == nullptr || b == nullptr) continue;
            const bool is_final = (i + 2U == army->naval_route.size()) && army->has_naval_goal_pos;
            const float ex = is_final ? army->naval_goal_x : b->x;
            const float ey = is_final ? army->naval_goal_y : b->y;
            const float dx = ex - a->x;
            const float dy = ey - a->y;
            const double dist_km = geo_scale_.is_bound_to_projection()
                ? geo_scale_.distance_km_map(a->x, a->y, ex, ey)
                : -1.0;
            const bool pb = naval_edge_has_port_boost(naval_graph_, *this, *army, army->naval_route[i], army->naval_route[i + 1U]);
            rem += compute_naval_hop_seconds_impl(config_, *army, std::sqrt(dx * dx + dy * dy), pb, &geo_scale_, dist_km);
        }
        return rem;
    }
    const std::size_t next_hop_idx =
        (army->move_event_id != simulation::kInvalidEventId && army->move_eta_time > now)
            ? (army->route_index + 1U)
            : army->route_index;
    for (std::size_t i = next_hop_idx; i + 1U < army->route.size(); ++i) {
        float d = 0.0f;
        rem += compute_hop_seconds(*army, army->route[i], army->route[i + 1U], d);
    }
    return rem;
}

std::int64_t MilitarySystem::compute_hop_seconds(
    const Army& army,
    std::uint16_t from_pid,
    std::uint16_t to_pid,
    float& out_dist_px) const noexcept {
    if (army.domain == UnitDomain::Land) {
        float d1 = 0.0f, d2 = 0.0f;
        std::int64_t sec1 = 0, sec2 = 0;
        compute_land_hop_segments(army, from_pid, to_pid, d1, d2, sec1, sec2);
        out_dist_px = std::max(8.0f, d1 + d2);
        return std::max<std::int64_t>(480, sec1 + sec2);
    }
    out_dist_px = std::max(8.0f, province_dist_px(*world_, from_pid, to_pid));
    if (geo_scale_.is_bound_to_projection()) {
        const double dist_km = province_dist_km(from_pid, to_pid);
        double eff_kmh = static_cast<double>(army_slowest_kmh(geo_scale_, army));
        if (eff_kmh <= 0.0) {
            eff_kmh = 144.0;
        }
        eff_kmh *= static_cast<double>(army_hp_speed_modifier_pct(army)) / 100.0;
        if (army.state == OperationalState::LowSupply) {
            eff_kmh *= 0.75;
        }
        eff_kmh = std::max(10.0, eff_kmh);
        const double hours = dist_km / eff_kmh;
        const std::int64_t secs = static_cast<std::int64_t>(
            std::ceil(hours * static_cast<double>(simulation::kSecondsPerHour)));
        return std::max<std::int64_t>(300, secs);
    }
    double eff = static_cast<double>(army_slowest_speed(config_, army));
    if (eff <= 0.0) {
        eff = 3.5;
    }
    eff *= static_cast<double>(army_hp_speed_modifier_pct(army)) / 100.0;
    if (army.state == OperationalState::LowSupply) {
        eff *= 0.75;
    }
    eff = std::max(1.2, eff);
    const double hours = static_cast<double>(out_dist_px) / eff;
    const std::int64_t secs = static_cast<std::int64_t>(std::ceil(hours * static_cast<double>(simulation::kSecondsPerHour)));
    return std::max<std::int64_t>(300, secs);
}

void MilitarySystem::army_world_position(
    const Army& army,
    simulation::WorldTime now,
    float& out_x,
    float& out_y) const noexcept {
    if (army.domain == UnitDomain::Naval) {
        if (!army.naval_route.empty() && army.move_event_id != simulation::kInvalidEventId &&
            army.move_eta_time > army.move_start_time) {
            const double span = static_cast<double>(army.move_eta_time - army.move_start_time);
            const double elapsed = static_cast<double>(now - army.move_start_time);
            const float t = static_cast<float>(std::max(0.0, std::min(1.0, elapsed / span)));
            out_x = army.hop_start_x + (army.hop_end_x - army.hop_start_x) * t;
            out_y = army.hop_start_y + (army.hop_end_y - army.hop_start_y) * t;
            return;
        }
        if (army.naval_node_id != kInvalidNavalNode) {
            out_x = army.nav_x;
            out_y = army.nav_y;
            return;
        }
    }
    if (army.domain == UnitDomain::Land &&
        army.move_event_id != simulation::kInvalidEventId &&
        army.move_eta_time > army.move_start_time) {
        if (army.has_border_cross &&
            army.hop_border_time > army.move_start_time &&
            army.hop_border_time < army.move_eta_time) {
            if (now <= army.hop_border_time) {
                const double span = static_cast<double>(army.hop_border_time - army.move_start_time);
                const double elapsed = static_cast<double>(now - army.move_start_time);
                const float t = static_cast<float>(std::max(0.0, std::min(1.0, elapsed / span)));
                out_x = army.hop_start_x + (army.border_cross_x - army.hop_start_x) * t;
                out_y = army.hop_start_y + (army.border_cross_y - army.hop_start_y) * t;
            } else {
                const double span = static_cast<double>(army.move_eta_time - army.hop_border_time);
                const double elapsed = static_cast<double>(now - army.hop_border_time);
                const float t = static_cast<float>(std::max(0.0, std::min(1.0, elapsed / span)));
                out_x = army.border_cross_x + (army.hop_end_x - army.border_cross_x) * t;
                out_y = army.border_cross_y + (army.hop_end_y - army.border_cross_y) * t;
            }
            return;
        }
        const double span = static_cast<double>(army.move_eta_time - army.move_start_time);
        const double elapsed = static_cast<double>(now - army.move_start_time);
        const float t = static_cast<float>(std::max(0.0, std::min(1.0, elapsed / span)));
        out_x = army.hop_start_x + (army.hop_end_x - army.hop_start_x) * t;
        out_y = army.hop_start_y + (army.hop_end_y - army.hop_start_y) * t;
        return;
    }
    if (army.domain == UnitDomain::Land && army.has_road_hold_pos) {
        out_x = army.road_hold_x;
        out_y = army.road_hold_y;
        return;
    }
    if (world_ != nullptr && army.location_province < world_->provinces.size()) {
        const auto& p = world_->provinces[army.location_province];
        if (!army.route.empty() && army.route_index < army.route.size() &&
            army.move_event_id != simulation::kInvalidEventId &&
            army.move_eta_time > army.move_start_time &&
            army.route[army.route_index] < world_->provinces.size()) {
            const std::uint16_t next_pid = army.route[army.route_index];
            const auto& np = world_->provinces[next_pid];
            const double span = static_cast<double>(army.move_eta_time - army.move_start_time);
            const double elapsed = static_cast<double>(now - army.move_start_time);
            const float t = static_cast<float>(std::max(0.0, std::min(1.0, elapsed / span)));
            out_x = p.center_x + (np.center_x - p.center_x) * t;
            out_y = p.center_y + (np.center_y - p.center_y) * t;
            return;
        }
        out_x = p.center_x;
        out_y = p.center_y;
        return;
    }
    out_x = army.nav_x;
    out_y = army.nav_y;
}

void MilitarySystem::army_route_polyline(
    std::uint32_t army_id,
    simulation::WorldTime now,
    std::vector<std::pair<float, float>>& out_pts) const {
    out_pts.clear();
    const Army* army = find_army(army_id);
    if (army == nullptr || !army->is_alive() || world_ == nullptr) {
        return;
    }
    float sx = 0.0f, sy = 0.0f;
    army_world_position(*army, now, sx, sy);

    if (army->domain == UnitDomain::Naval) {
        if (army->naval_route.empty()) return;
        out_pts.push_back({sx, sy});
        for (std::size_t i = army->naval_route_index + 1U; i < army->naval_route.size(); ++i) {
            const bool is_last = (i + 1U == army->naval_route.size());
            if (is_last && army->has_naval_goal_pos) {
                out_pts.push_back({army->naval_goal_x, army->naval_goal_y});
            } else {
                const NavalNode* nn = naval_graph_.node(army->naval_route[i]);
                if (nn != nullptr) {
                    out_pts.push_back({nn->x, nn->y});
                }
            }
        }
        return;
    }

    if (army->delay_event_id != simulation::kInvalidEventId &&
        army->delayed_destination_province < world_->provinces.size()) {
        std::vector<std::uint16_t> preview_route;
        float tmp_d = 0.0f;
        std::int64_t tmp_s = 0;
        if (find_route(army_id, army->delayed_destination_province, preview_route, tmp_d, tmp_s).is_ok()) {
            out_pts.push_back({sx, sy});
            std::uint16_t prev_pid = army->location_province;
            for (const std::uint16_t npid : preview_route) {
                if (prev_pid < world_->provinces.size() && npid < world_->provinces.size()) {
                    float bx = 0.0f, by = 0.0f;
                    const auto& bp = world_->provinces[npid];
                    if (army->domain == UnitDomain::Land && land_hop_crossing_point(prev_pid, npid, bx, by)) {
                        out_pts.push_back({bx, by});
                    }
                    out_pts.push_back({bp.center_x, bp.center_y});
                    prev_pid = npid;
                }
            }
        }
        return;
    }

    if (army->route.empty() || army->route_index >= army->route.size()) {
        return;
    }
    out_pts.push_back({sx, sy});
    const bool is_cur_last = (army->route_index + 1U == army->route.size());
    if (army->route[army->route_index] < world_->provinces.size()) {
        if (army->domain == UnitDomain::Land && army->has_border_cross &&
            (army->move_event_id == simulation::kInvalidEventId || now < army->hop_border_time)) {
            out_pts.push_back({army->border_cross_x, army->border_cross_y});
        }
        if (is_cur_last && army->domain == UnitDomain::Land && army->has_road_goal_pos) {
            out_pts.push_back({army->road_goal_x, army->road_goal_y});
        } else {
            const auto& np = world_->provinces[army->route[army->route_index]];
            out_pts.push_back({np.center_x, np.center_y});
        }
    }
    for (std::size_t i = army->route_index + 1U; i < army->route.size(); ++i) {
        const std::uint16_t from_pid = army->route[i - 1U];
        const std::uint16_t to_pid = army->route[i];
        if (from_pid >= world_->provinces.size() || to_pid >= world_->provinces.size()) continue;
        const bool is_last = (i + 1U == army->route.size());
        if (is_last && army->domain == UnitDomain::Land && army->has_road_goal_pos) {
            if (from_pid != to_pid && army->road_goal_province == to_pid) {
                float bx = 0.0f, by = 0.0f;
                if (land_hop_crossing_point(from_pid, to_pid, bx, by)) {
                    out_pts.push_back({bx, by});
                }
            }
            out_pts.push_back({army->road_goal_x, army->road_goal_y});
        } else {
            const auto& bp = world_->provinces[to_pid];
            float bx = 0.0f, by = 0.0f;
            if (army->domain == UnitDomain::Land && from_pid != to_pid &&
                land_hop_crossing_point(from_pid, to_pid, bx, by)) {
                out_pts.push_back({bx, by});
            }
            out_pts.push_back({bp.center_x, bp.center_y});
        }
    }
}

core::Error MilitarySystem::find_naval_route_to_province(
    std::uint32_t army_id,
    std::uint16_t destination_province,
    std::vector<std::uint32_t>& out_nodes,
    float& out_distance_px,
    std::int64_t& out_travel_seconds) const noexcept {
    out_nodes.clear();
    out_distance_px = 0.0f;
    out_travel_seconds = 0;

    if (world_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    const Army* army = find_army(army_id);
    if (army == nullptr || !army->is_alive() || army->domain != UnitDomain::Naval) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Flota naval no válida");
    }
    if (destination_province >= world_->provinces.size()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Provincia destino inexistente");
    }
    if (!world_->provinces[destination_province].is_coastal) {
        return core::Error::make(core::ErrorCode::InvalidState,
                                 "Destino interior: use agua o puerto");
    }
    if (army->naval_node_id == kInvalidNavalNode) {
        return core::Error::make(core::ErrorCode::InvalidState, "La flota no está vinculada a un nodo marítimo");
    }
    if (!army->has_naval_hold_pos && destination_province == army->location_province &&
        valid_docked_port(naval_graph_, *army, destination_province)) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "La flota ya está atracada en ese puerto");
    }
    if (army->has_naval_hold_pos && army->naval_edge_u != kInvalidNavalNode &&
        army->naval_edge_v != kInvalidNavalNode) {
        const auto& goals = naval_graph_.ports_for_province(destination_province);
        if (goals.empty()) {
            return core::Error::make(core::ErrorCode::InvalidState, "Sin ruta marítima (cuenca aislada)");
        }
        float best_tot = std::numeric_limits<float>::infinity();
        std::int64_t best_sec = 0;
        std::vector<std::uint32_t> best_nodes;
        float sx = army->nav_x;
        float sy = army->nav_y;
        army_world_position(*army, (sim_ != nullptr) ? sim_->current_time() : 0, sx, sy);
        for (std::uint32_t g : goals) {
            NavalEdgePointPick gp = {};
            const NavalNode* gn = naval_graph_.node(g);
            if (gn == nullptr) continue;
            gp.valid = true;
            gp.on_edge = false;
            gp.world_x = gn->x;
            gp.world_y = gn->y;
            gp.nearest_node = g;
            std::vector<std::uint32_t> cand_nodes;
            float cand_d = 0.0f;
            std::int64_t cand_s = 0;
            bool dummy_sh = false, dummy_se = false;
            std::uint32_t dsu = kInvalidNavalNode, dsv = kInvalidNavalNode;
            float dsx = sx, dsy = sy;
            if (plan_naval_point_route(*army, gp, cand_nodes, cand_d, cand_s,
                                       dummy_sh, dsu, dsv, dsx, dsy, dummy_se).is_ok() &&
                cand_d < best_tot) {
                best_tot = cand_d;
                best_sec = cand_s;
                best_nodes = std::move(cand_nodes);
            }
        }
        if (best_nodes.empty()) {
            return core::Error::make(core::ErrorCode::InvalidState, "Sin ruta marítima (cuenca aislada)");
        }
        out_nodes = std::move(best_nodes);
        out_distance_px = best_tot;
        out_travel_seconds = best_sec;
        return core::Error::ok();
    }
    if (!naval_graph_.find_path_to_province(army->naval_node_id, destination_province, out_nodes, out_distance_px)) {
        return core::Error::make(core::ErrorCode::InvalidState,
                                 "Sin ruta marítima (cuenca aislada)");
    }
    if (!naval_graph_.validate_path(out_nodes)) {
        out_nodes.clear();
        return core::Error::make(core::ErrorCode::InvalidState, "Ruta marítima rechazada por colisión con tierra");
    }
    out_travel_seconds = static_cast<std::int64_t>(
        compute_naval_route_seconds_impl(config_, naval_graph_, *this, *army, out_nodes, &geo_scale_));
    return core::Error::ok();
}

core::Error MilitarySystem::plan_naval_point_route(
    const Army& army,
    const NavalEdgePointPick& pick,
    std::vector<std::uint32_t>& out_nodes,
    float& out_distance_px,
    std::int64_t& out_travel_seconds,
    bool& out_has_start_hold,
    std::uint32_t& out_start_edge_u,
    std::uint32_t& out_start_edge_v,
    float& out_start_x,
    float& out_start_y,
    bool& out_same_edge) const noexcept {
    out_nodes.clear();
    out_distance_px = 0.0f;
    out_travel_seconds = 0;
    out_has_start_hold = false;
    out_start_edge_u = kInvalidNavalNode;
    out_start_edge_v = kInvalidNavalNode;
    out_start_x = army.nav_x;
    out_start_y = army.nav_y;
    out_same_edge = false;

    if (!pick.valid) {
        return core::Error::make(core::ErrorCode::InvalidState, "No hay tramo o nodo marítimo navegable cercano");
    }
    const simulation::WorldTime now = (sim_ != nullptr) ? sim_->current_time() : 0;
    float cur_x = army.nav_x;
    float cur_y = army.nav_y;
    army_world_position(army, now, cur_x, cur_y);
    out_start_x = cur_x;
    out_start_y = cur_y;

    const float goal_x = pick.world_x;
    const float goal_y = pick.world_y;
    if (std::hypot(goal_x - cur_x, goal_y - cur_y) <= 1.25f) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "La flota ya está en esa posición marítima");
    }

    // Determinar si la flota parte de un punto intermedio sobre una arista naval o de un nodo exacto.
    std::uint32_t s_u = kInvalidNavalNode;
    std::uint32_t s_v = kInvalidNavalNode;
    std::uint32_t s_anchor = army.naval_node_id;
    bool start_on_edge = false;

    if (!army.naval_route.empty() && army.move_event_id != simulation::kInvalidEventId &&
        army.naval_route_index + 1U < army.naval_route.size()) {
        const std::uint32_t eu = army.naval_route[army.naval_route_index];
        const std::uint32_t ev = army.naval_route[army.naval_route_index + 1U];
        const NavalNode* nu = naval_graph_.node(eu);
        const NavalNode* nv = naval_graph_.node(ev);
        if (nu != nullptr && nv != nullptr) {
            if (std::hypot(cur_x - nu->x, cur_y - nu->y) <= 0.05f) {
                s_anchor = eu;
            } else if (std::hypot(cur_x - nv->x, cur_y - nv->y) <= 0.05f) {
                s_anchor = ev;
            } else {
                start_on_edge = true;
                s_u = eu;
                s_v = ev;
            }
        }
    } else if (army.has_naval_hold_pos) {
        const NavalNode* nu = naval_graph_.node(army.naval_edge_u);
        const NavalNode* nv = naval_graph_.node(army.naval_edge_v);
        if (nu != nullptr && std::hypot(cur_x - nu->x, cur_y - nu->y) <= 0.05f) {
            s_anchor = army.naval_edge_u;
        } else if (nv != nullptr && std::hypot(cur_x - nv->x, cur_y - nv->y) <= 0.05f) {
            s_anchor = army.naval_edge_v;
        } else {
            start_on_edge = true;
            s_u = (nu != nullptr) ? army.naval_edge_u : army.naval_node_id;
            s_v = (nv != nullptr) ? army.naval_edge_v : s_u;
        }
    }

    const int start_ix = static_cast<int>(std::lround(cur_x));
    const int start_iy = static_cast<int>(std::lround(cur_y));
    const int goal_ix = static_cast<int>(std::lround(goal_x));
    const int goal_iy = static_cast<int>(std::lround(goal_y));
    const std::uint32_t start_comp = naval_graph_.water_component_at(start_ix, start_iy);
    const std::uint32_t goal_comp = naval_graph_.water_component_at(goal_ix, goal_iy);
    const bool direct_water_los =
        (start_comp != 0U && start_comp == goal_comp &&
         naval_graph_.segment_is_pure_water(start_ix, start_iy, goal_ix, goal_iy));

    const bool pick_has_edge =
        (pick.on_edge && pick.edge_u != kInvalidNavalNode && pick.edge_v != kInvalidNavalNode &&
         naval_graph_.node(pick.edge_u) != nullptr && naval_graph_.node(pick.edge_v) != nullptr);

    // 1. Caso ideal (Supremacy 1914): línea recta libre por agua pura sin obstáculos costeros.
    if (direct_water_los) {
        std::uint32_t ref_u = kInvalidNavalNode;
        std::uint32_t ref_v = kInvalidNavalNode;
        if (!pick.on_edge && pick.nearest_node != kInvalidNavalNode &&
            naval_graph_.node(pick.nearest_node) != nullptr) {
            // Destino explícito en un nodo (ej. puerto de desembarco): out_nodes.back() DEBE ser ese nodo.
            ref_v = pick.nearest_node;
            const NavalNode* gn = naval_graph_.node(ref_v);
            const NavalNode* sn = (s_anchor != kInvalidNavalNode) ? naval_graph_.node(s_anchor) : nullptr;
            if (sn != nullptr &&
                naval_graph_.segment_is_pure_water(
                    static_cast<int>(std::lround(sn->x)),
                    static_cast<int>(std::lround(sn->y)),
                    static_cast<int>(std::lround(gn->x)),
                    static_cast<int>(std::lround(gn->y)))) {
                ref_u = s_anchor;
            } else {
                ref_u = ref_v;
            }
        } else if (pick_has_edge) {
            ref_u = pick.edge_u;
            ref_v = pick.edge_v;
            if (start_on_edge &&
                ((s_u == pick.edge_u && s_v == pick.edge_v) || (s_u == pick.edge_v && s_v == pick.edge_u))) {
                out_same_edge = true;
            }
        } else if (start_on_edge && s_u != kInvalidNavalNode && s_v != kInvalidNavalNode &&
                   naval_graph_.node(s_u) != nullptr && naval_graph_.node(s_v) != nullptr &&
                   naval_graph_.segment_is_pure_water(
                       static_cast<int>(std::lround(naval_graph_.node(s_u)->x)),
                       static_cast<int>(std::lround(naval_graph_.node(s_u)->y)),
                       static_cast<int>(std::lround(naval_graph_.node(s_v)->x)),
                       static_cast<int>(std::lround(naval_graph_.node(s_v)->y)))) {
            ref_u = s_u;
            ref_v = s_v;
        } else {
            std::uint32_t fallback = (s_anchor != kInvalidNavalNode) ? s_anchor : pick.nearest_node;
            if (fallback == kInvalidNavalNode || naval_graph_.node(fallback) == nullptr) {
                fallback = naval_graph_.nearest_node_to_water(
                    cur_x, cur_y, static_cast<float>(naval_graph_.width() + naval_graph_.height()));
            }
            if (fallback == kInvalidNavalNode || naval_graph_.node(fallback) == nullptr) {
                return core::Error::make(core::ErrorCode::InvalidState,
                                         "Sin nodo marítimo de referencia en esta cuenca");
            }
            ref_u = fallback;
            ref_v = fallback;
        }
        out_has_start_hold = true;
        out_start_edge_u = ref_u;
        out_start_edge_v = ref_v;
        out_nodes.push_back(ref_u);
        out_nodes.push_back(ref_v);
        out_distance_px = std::hypot(goal_x - cur_x, goal_y - cur_y);
        const double dist_km = geo_scale_.is_bound_to_projection()
            ? geo_scale_.distance_km_map(cur_x, cur_y, goal_x, goal_y)
            : -1.0;
        const bool port_boost = naval_edge_has_port_boost(naval_graph_, *this, army, ref_u, ref_v);
        out_travel_seconds = compute_naval_hop_seconds_impl(
            config_, army, out_distance_px, port_boost, &geo_scale_, dist_km);
        return core::Error::ok();
    }

    // 2. Rodeo automático de costas/islas: A* sobre grafo naval + string-pulling por agua pura.
    std::vector<std::uint32_t> s_cands;
    if (start_on_edge) {
        if (const NavalNode* nu = naval_graph_.node(s_u)) {
            if (naval_graph_.segment_is_pure_water(start_ix, start_iy,
                                                   static_cast<int>(std::lround(nu->x)),
                                                   static_cast<int>(std::lround(nu->y)))) {
                s_cands.push_back(s_u);
            }
        }
        if (s_v != s_u) {
            if (const NavalNode* nv = naval_graph_.node(s_v)) {
                if (naval_graph_.segment_is_pure_water(start_ix, start_iy,
                                                       static_cast<int>(std::lround(nv->x)),
                                                       static_cast<int>(std::lround(nv->y)))) {
                    s_cands.push_back(s_v);
                }
            }
        }
        if (s_cands.empty()) {
            const std::uint32_t near_s = naval_graph_.nearest_node_to_water(
                cur_x, cur_y, static_cast<float>(naval_graph_.width() + naval_graph_.height()));
            if (near_s != kInvalidNavalNode) {
                s_cands.push_back(near_s);
            }
        }
    } else if (s_anchor != kInvalidNavalNode) {
        s_cands.push_back(s_anchor);
    }

    std::vector<std::uint32_t> g_cands;
    if (pick_has_edge) {
        if (const NavalNode* gu = naval_graph_.node(pick.edge_u)) {
            if (naval_graph_.segment_is_pure_water(goal_ix, goal_iy,
                                                   static_cast<int>(std::lround(gu->x)),
                                                   static_cast<int>(std::lround(gu->y)))) {
                g_cands.push_back(pick.edge_u);
            }
        }
        if (pick.edge_v != pick.edge_u) {
            if (const NavalNode* gv = naval_graph_.node(pick.edge_v)) {
                if (naval_graph_.segment_is_pure_water(goal_ix, goal_iy,
                                                       static_cast<int>(std::lround(gv->x)),
                                                       static_cast<int>(std::lround(gv->y)))) {
                    g_cands.push_back(pick.edge_v);
                }
            }
        }
    }
    if (g_cands.empty() && pick.nearest_node != kInvalidNavalNode) {
        g_cands.push_back(pick.nearest_node);
    }

    float best_total = std::numeric_limits<float>::infinity();
    std::uint32_t best_s = kInvalidNavalNode;
    std::vector<std::uint32_t> best_core;

    for (std::uint32_t sc : s_cands) {
        const NavalNode* sn = naval_graph_.node(sc);
        if (sn == nullptr) continue;
        const float ds = std::hypot(sn->x - cur_x, sn->y - cur_y);
        for (std::uint32_t gc : g_cands) {
            const NavalNode* gn = naval_graph_.node(gc);
            if (gn == nullptr) continue;
            std::vector<std::uint32_t> cand_path;
            float core_d = 0.0f;
            if (!naval_graph_.find_path_nodes(sc, gc, cand_path, core_d)) {
                continue;
            }
            const float dg = std::hypot(goal_x - gn->x, goal_y - gn->y);
            const float tot = ds + core_d + dg;
            if (tot < best_total) {
                best_total = tot;
                best_s = sc;
                best_core = std::move(cand_path);
            }
        }
    }

    if (best_core.empty()) {
        return core::Error::make(core::ErrorCode::InvalidState,
                                 "Sin ruta marítima entre la flota y esa cuenca");
    }

    // Suavizado (string-pulling) sobre agua pura para rodear costas con la trayectoria más corta.
    std::vector<std::uint32_t> smooth_core;
    smooth_core.reserve(best_core.size());
    std::size_t idx = 0U;
    bool cur_is_start = start_on_edge;
    if (!start_on_edge) {
        smooth_core.push_back(best_core.front());
        idx = 1U;
        cur_is_start = false;
    }
    while (idx < best_core.size()) {
        const NavalNode* anchor_n = cur_is_start ? nullptr : naval_graph_.node(smooth_core.back());
        const int ax = cur_is_start ? start_ix : static_cast<int>(std::lround(anchor_n->x));
        const int ay = cur_is_start ? start_iy : static_cast<int>(std::lround(anchor_n->y));
        std::size_t best_j = idx;
        for (std::size_t j = best_core.size(); j > idx; --j) {
            const NavalNode* cand_n = naval_graph_.node(best_core[j - 1U]);
            if (cand_n == nullptr) continue;
            if (naval_graph_.segment_is_pure_water(ax, ay,
                                                   static_cast<int>(std::lround(cand_n->x)),
                                                   static_cast<int>(std::lround(cand_n->y)))) {
                best_j = j - 1U;
                break;
            }
        }
        // Si desde este vértice ya se ve el destino final por agua pura, cortar la cola restante.
        smooth_core.push_back(best_core[best_j]);
        const NavalNode* pushed_n = naval_graph_.node(best_core[best_j]);
        if (pick.on_edge && pushed_n != nullptr &&
            naval_graph_.segment_is_pure_water(static_cast<int>(std::lround(pushed_n->x)),
                                               static_cast<int>(std::lround(pushed_n->y)),
                                               goal_ix, goal_iy)) {
            break;
        }
        idx = best_j + 1U;
        cur_is_start = false;
    }

    // Construir out_nodes compatible con schedule_next_move_hop / handle_move_arrive / MIL1:
    // - Si arranca en medio del agua, out_nodes[0] es un nodo ancla válido (se sustituye por cur_x, cur_y).
    // - Si termina en punto libre sobre agua, out_nodes.back() es un nodo ancla válido (se sustituye por goal_x, goal_y).
    if (start_on_edge) {
        const std::uint32_t s_dummy = (best_s != kInvalidNavalNode && naval_graph_.node(best_s) != nullptr)
                                          ? best_s
                                          : smooth_core.front();
        const std::uint32_t first_mid = smooth_core.front();
        const NavalNode* dn = naval_graph_.node(s_dummy);
        const NavalNode* fn = naval_graph_.node(first_mid);
        if (dn != nullptr && fn != nullptr &&
            naval_graph_.segment_is_pure_water(static_cast<int>(std::lround(dn->x)),
                                               static_cast<int>(std::lround(dn->y)),
                                               static_cast<int>(std::lround(fn->x)),
                                               static_cast<int>(std::lround(fn->y)))) {
            out_nodes.push_back(s_dummy);
        } else {
            out_nodes.push_back(first_mid);
        }
        out_has_start_hold = true;
        out_start_edge_u = out_nodes.front();
        out_start_edge_v = first_mid;
    }
    for (std::uint32_t nid : smooth_core) {
        out_nodes.push_back(nid);
    }
    if (pick.on_edge) {
        out_nodes.push_back(smooth_core.back());
    }

    // Validar que los nodos y aristas sean estrictamente agua pura.
    if (out_nodes.size() < 2U || !naval_graph_.validate_path(out_nodes)) {
        out_nodes.clear();
        return core::Error::make(core::ErrorCode::InvalidState,
                                 "Ruta marítima rechazada por colisión con tierra");
    }

    // Calcular distancia real y ETA exactos respetando inicio/fin sobre aristas.
    float total_d = 0.0f;
    std::int64_t total_s = 0;
    for (std::size_t i = 0; i + 1U < out_nodes.size(); ++i) {
        const NavalNode* a = naval_graph_.node(out_nodes[i]);
        const NavalNode* b = naval_graph_.node(out_nodes[i + 1U]);
        if (a == nullptr || b == nullptr) continue;
        const bool is_first = (i == 0U && start_on_edge);
        const bool is_last = (i + 2U == out_nodes.size() && pick.on_edge);
        const float px0 = is_first ? cur_x : a->x;
        const float py0 = is_first ? cur_y : a->y;
        const float px1 = is_last ? goal_x : b->x;
        const float py1 = is_last ? goal_y : b->y;
        const float d = std::hypot(px1 - px0, py1 - py0);
        total_d += d;
        const double d_km = geo_scale_.is_bound_to_projection()
            ? geo_scale_.distance_km_map(px0, py0, px1, py1)
            : -1.0;
        const bool pb = naval_edge_has_port_boost(naval_graph_, *this, army, out_nodes[i], out_nodes[i + 1U]);
        total_s += compute_naval_hop_seconds_impl(config_, army, d, pb, &geo_scale_, d_km);
    }
    out_distance_px = total_d;
    out_travel_seconds = total_s;
    return core::Error::ok();
}

core::Error MilitarySystem::find_naval_route_to_point(
    std::uint32_t army_id,
    float world_x,
    float world_y,
    std::vector<std::uint32_t>& out_nodes,
    float& out_distance_px,
    std::int64_t& out_travel_seconds) const noexcept {
    out_nodes.clear();
    out_distance_px = 0.0f;
    out_travel_seconds = 0;

    if (world_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    const Army* army = find_army(army_id);
    if (army == nullptr || !army->is_alive() || army->domain != UnitDomain::Naval) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Flota naval no válida");
    }
    if (army->naval_node_id == kInvalidNavalNode) {
        return core::Error::make(core::ErrorCode::InvalidState, "La flota no está vinculada a un nodo marítimo");
    }
    const int ix = static_cast<int>(std::floor(world_x));
    const int iy = static_cast<int>(std::floor(world_y));
    if (!naval_graph_.is_water(ix, iy)) {
        return core::Error::make(core::ErrorCode::InvalidState,
                                 "Destino en tierra: elija agua o puerto");
    }
    const NavalEdgePointPick pick = naval_graph_.pick_water_point(world_x, world_y, 40.0f, 2.5f);
    bool dsh = false, dse = false;
    std::uint32_t dsu = kInvalidNavalNode, dsv = kInvalidNavalNode;
    float dsx = 0.0f, dsy = 0.0f;
    return plan_naval_point_route(
        *army, pick, out_nodes, out_distance_px, out_travel_seconds,
        dsh, dsu, dsv, dsx, dsy, dse);
}

core::Error MilitarySystem::preview_naval_move_to_point(
    std::uint32_t army_id,
    float world_x,
    float world_y,
    float max_edge_snap_px,
    NavalEdgePointPick& out_pick,
    std::vector<std::pair<float, float>>& out_polyline,
    std::int64_t& out_travel_seconds,
    float& out_distance_px) const {
    out_pick = {};
    out_polyline.clear();
    out_travel_seconds = 0;
    out_distance_px = 0.0f;
    if (world_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    const Army* army = find_army(army_id);
    if (army == nullptr || !army->is_alive() || army->domain != UnitDomain::Naval) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Flota naval no válida");
    }
    const int ix = static_cast<int>(std::floor(world_x));
    const int iy = static_cast<int>(std::floor(world_y));
    if (!naval_graph_.is_water(ix, iy)) {
        return core::Error::make(core::ErrorCode::InvalidState, "Destino en tierra: elija agua o puerto");
    }
    out_pick = naval_graph_.pick_water_point(world_x, world_y, max_edge_snap_px, 2.5f);
    std::vector<std::uint32_t> nodes;
    bool start_hold = false, same_edge = false;
    std::uint32_t su = kInvalidNavalNode, sv = kInvalidNavalNode;
    float sx = 0.0f, sy = 0.0f;
    const core::Error err = plan_naval_point_route(
        *army, out_pick, nodes, out_distance_px, out_travel_seconds,
        start_hold, su, sv, sx, sy, same_edge);
    if (!err.is_ok()) {
        return err;
    }
    out_polyline.push_back({sx, sy});
    if (!same_edge) {
        for (std::size_t i = 1U; i < nodes.size(); ++i) {
            const bool is_last = (i + 1U == nodes.size());
            if (is_last && out_pick.on_edge) {
                out_polyline.push_back({out_pick.world_x, out_pick.world_y});
            } else if (const NavalNode* nn = naval_graph_.node(nodes[i])) {
                out_polyline.push_back({nn->x, nn->y});
            }
        }
    } else {
        out_polyline.push_back({out_pick.world_x, out_pick.world_y});
    }
    return core::Error::ok();
}

core::Error MilitarySystem::find_route(
    std::uint32_t army_id,
    std::uint16_t destination_province,
    std::vector<std::uint16_t>& out_route,
    float& out_distance_px,
    std::int64_t& out_travel_seconds) const noexcept {
    out_route.clear();
    out_distance_px = 0.0f;
    out_travel_seconds = 0;

    if (world_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    const Army* army = find_army(army_id);
    if (army == nullptr || !army->is_alive()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Ejército no válido");
    }
    if (destination_province >= world_->provinces.size()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Provincia destino inexistente");
    }
    // Las flotas consultan exclusivamente el grafo marítimo (nunca devuelven provincias terrestres intermedias).
    if (army->domain == UnitDomain::Naval) {
        std::vector<std::uint32_t> nodes;
        const core::Error err = find_naval_route_to_province(
            army_id, destination_province, nodes, out_distance_px, out_travel_seconds);
        if (!err.is_ok()) {
            return err;
        }
        out_route.push_back(destination_province);
        return core::Error::ok();
    }
    if (destination_province == army->location_province) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "El ejército ya está en esa provincia");
    }

    const std::size_t n = world_->provinces.size();
    const std::uint16_t start = army->location_province;
    if (start >= n) {
        return core::Error::make(core::ErrorCode::InvalidState, "Provincia origen inválida");
    }
    std::vector<std::int64_t> best_sec(n, std::numeric_limits<std::int64_t>::max());
    std::vector<float> best_dist(n, 0.0f);
    std::vector<std::uint16_t> parent(n, world::kNoProvince);

    using QNode = std::pair<std::int64_t, std::uint16_t>;
    std::priority_queue<QNode, std::vector<QNode>, std::greater<QNode>> pq;
    best_sec[start] = 0;
    pq.push({0, start});

    while (!pq.empty()) {
        const auto [cur_sec, u] = pq.top();
        pq.pop();
        if (cur_sec != best_sec[u]) {
            continue;
        }
        if (u == destination_province) {
            break;
        }

        if (army->domain == UnitDomain::Land || is_observation_balloon_only(*army)) {
            for (const world::ProvinceNeighbor& nb : world_->provinces[u].neighbors) {
                const std::uint16_t v = nb.province_id;
                float d = 0.0f;
                if (!can_step_between_for_army(*army, u, v, d)) {
                    continue;
                }
                // No atravesar provincias neutrales intermedias sin derecho de paso o alianza.
                if (v != destination_province &&
                    !can_nation_transit(army->owner_nation, world_->provinces[v].nation_id)) {
                    continue;
                }
                const std::int64_t hop = compute_hop_seconds(*army, u, v, d);
                if (cur_sec + hop < best_sec[v]) {
                    best_sec[v] = cur_sec + hop;
                    best_dist[v] = best_dist[u] + d;
                    parent[v] = u;
                    pq.push({best_sec[v], v});
                }
            }
        } else {
            // Dominio aéreo: evalúa saltos dentro del alcance configurado.
            for (std::size_t vi = 0; vi < n; ++vi) {
                const std::uint16_t v = static_cast<std::uint16_t>(vi);
                if (v == u) continue;
                float d = 0.0f;
                if (!can_step_between_for_army(*army, u, v, d)) {
                    continue;
                }
                const std::int64_t hop = compute_hop_seconds(*army, u, v, d);
                if (cur_sec + hop < best_sec[v]) {
                    best_sec[v] = cur_sec + hop;
                    best_dist[v] = best_dist[u] + d;
                    parent[v] = u;
                    pq.push({best_sec[v], v});
                }
            }
        }
    }

    if (best_sec[destination_province] == std::numeric_limits<std::int64_t>::max()) {
        return core::Error::make(core::ErrorCode::InvalidState, "No existe ruta válida para este dominio");
    }

    std::uint16_t cur = destination_province;
    while (cur != start && cur != world::kNoProvince) {
        out_route.push_back(cur);
        cur = parent[cur];
    }
    std::reverse(out_route.begin(), out_route.end());
    out_distance_px = best_dist[destination_province];
    out_travel_seconds = best_sec[destination_province];
    return core::Error::ok();
}

namespace {

inline float point_segment_dist_sq_local(float px, float py, float ax, float ay, float bx, float by) noexcept {
    const float abx = bx - ax;
    const float aby = by - ay;
    const float denom = abx * abx + aby * aby;
    if (denom <= 1e-6f) {
        return (px - ax) * (px - ax) + (py - ay) * (py - ay);
    }
    const float t = std::max(0.0f, std::min(1.0f, ((px - ax) * abx + (py - ay) * aby) / denom));
    const float qx = ax + abx * t;
    const float qy = ay + aby * t;
    return (px - qx) * (px - qx) + (py - qy) * (py - qy);
}

inline bool active_land_motion_segment(
    const Army& a,
    simulation::WorldTime now,
    float& out_px,
    float& out_py,
    float& out_vx,
    float& out_vy,
    simulation::WorldTime& out_seg_end) noexcept {
    if (a.domain != UnitDomain::Land || !a.is_alive()) {
        return false;
    }
    if (a.move_event_id != simulation::kInvalidEventId && a.move_eta_time > a.move_start_time) {
        float s0x = a.hop_start_x;
        float s0y = a.hop_start_y;
        float s1x = a.hop_end_x;
        float s1y = a.hop_end_y;
        simulation::WorldTime t0 = a.move_start_time;
        simulation::WorldTime t1 = a.move_eta_time;
        if (a.has_border_cross && a.hop_border_time > a.move_start_time && a.hop_border_time < a.move_eta_time) {
            if (now < a.hop_border_time) {
                s1x = a.border_cross_x;
                s1y = a.border_cross_y;
                t1 = a.hop_border_time;
            } else {
                s0x = a.border_cross_x;
                s0y = a.border_cross_y;
                t0 = a.hop_border_time;
            }
        }
        const double span = static_cast<double>(std::max<simulation::WorldTime>(1, t1 - t0));
        const double elapsed = static_cast<double>(std::max<simulation::WorldTime>(0, now - t0));
        const double frac = std::max(0.0, std::min(1.0, elapsed / span));
        out_px = static_cast<float>(static_cast<double>(s0x) + (static_cast<double>(s1x) - static_cast<double>(s0x)) * frac);
        out_py = static_cast<float>(static_cast<double>(s0y) + (static_cast<double>(s1y) - static_cast<double>(s0y)) * frac);
        out_vx = static_cast<float>((static_cast<double>(s1x) - static_cast<double>(s0x)) / span);
        out_vy = static_cast<float>((static_cast<double>(s1y) - static_cast<double>(s0y)) / span);
        out_seg_end = t1;
        return true;
    }
    if (a.has_road_hold_pos) {
        out_px = a.road_hold_x;
        out_py = a.road_hold_y;
        out_vx = 0.0f;
        out_vy = 0.0f;
        out_seg_end = now + 86400LL * 365LL;
        return true;
    }
    return false;
}

bool active_naval_motion_segment(
    const Army& a,
    simulation::WorldTime now,
    float& out_px,
    float& out_py,
    float& out_vx,
    float& out_vy,
    simulation::WorldTime& out_seg_end) noexcept {
    if (a.domain != UnitDomain::Naval || !a.is_alive()) {
        return false;
    }
    if (!a.naval_route.empty() && a.move_event_id != simulation::kInvalidEventId &&
        a.move_eta_time > a.move_start_time) {
        const double span = static_cast<double>(std::max<simulation::WorldTime>(1, a.move_eta_time - a.move_start_time));
        const double elapsed = static_cast<double>(std::max<simulation::WorldTime>(0, now - a.move_start_time));
        const double frac = std::max(0.0, std::min(1.0, elapsed / span));
        out_px = static_cast<float>(static_cast<double>(a.hop_start_x) + (static_cast<double>(a.hop_end_x) - static_cast<double>(a.hop_start_x)) * frac);
        out_py = static_cast<float>(static_cast<double>(a.hop_start_y) + (static_cast<double>(a.hop_end_y) - static_cast<double>(a.hop_start_y)) * frac);
        out_vx = static_cast<float>((static_cast<double>(a.hop_end_x) - static_cast<double>(a.hop_start_x)) / span);
        out_vy = static_cast<float>((static_cast<double>(a.hop_end_y) - static_cast<double>(a.hop_start_y)) / span);
        out_seg_end = a.move_eta_time;
        return true;
    }
    if (a.naval_node_id != kInvalidNavalNode) {
        out_px = a.nav_x;
        out_py = a.nav_y;
        out_vx = 0.0f;
        out_vy = 0.0f;
        out_seg_end = now + 86400LL * 365LL;
        return true;
    }
    return false;
}

} // namespace

void MilitarySystem::cancel_border_and_contact_events(Army& army) noexcept {
    if (army.border_event_id != simulation::kInvalidEventId) {
        if (sim_ != nullptr) {
            sim_->cancel_event(army.border_event_id);
        }
        army.border_event_id = simulation::kInvalidEventId;
    }
    ++army.border_token;
    if (army.contact_event_id != simulation::kInvalidEventId) {
        if (sim_ != nullptr) {
            sim_->cancel_event(army.contact_event_id);
        }
        army.contact_event_id = simulation::kInvalidEventId;
    }
    army.contact_target_army_id = kInvalidMilitaryId;
    ++army.contact_token;
}

void MilitarySystem::schedule_road_contact_checks(Army& army, simulation::WorldTime now) {
    if (sim_ == nullptr || world_ == nullptr || army.domain != UnitDomain::Land ||
        !army.is_alive() || army.active_battle_id != kInvalidMilitaryId ||
        army.state == OperationalState::Retreating) {
        return;
    }
    if (army.contact_event_id != simulation::kInvalidEventId) {
        sim_->cancel_event(army.contact_event_id);
        army.contact_event_id = simulation::kInvalidEventId;
    }
    army.contact_target_army_id = kInvalidMilitaryId;
    ++army.contact_token;

    float pax = 0.0f, pay = 0.0f, vax = 0.0f, vay = 0.0f;
    simulation::WorldTime t_a_end = now;
    if (!active_land_motion_segment(army, now, pax, pay, vax, vay, t_a_end)) {
        return;
    }
    const bool a_moving = (army.move_event_id != simulation::kInvalidEventId);
    const bool a_avoid = (army.posture == CombatPosture::Passive && !army.attack_move);
    const float R = std::max(4.0f, config_.road_contact_radius_px);
    const double R2 = static_cast<double>(R) * static_cast<double>(R);

    std::int64_t best_dt = -1;
    std::uint32_t best_other_id = kInvalidMilitaryId;

    for (const Army& cand : armies_) {
        if (!cand.is_alive() || cand.id == army.id || cand.domain != UnitDomain::Land) {
            continue;
        }
        if (cand.state == OperationalState::Retreating) {
            continue;
        }
        if (!are_nations_hostile(army.owner_nation, cand.owner_nation)) {
            continue;
        }
        const bool cand_avoid = (cand.posture == CombatPosture::Passive && !cand.attack_move);
        if (a_avoid && cand_avoid) {
            continue;
        }
        const bool cand_moving = (cand.move_event_id != simulation::kInvalidEventId);
        if (!a_moving && !cand_moving) {
            // Dos fuerzas estacionadas en road_hold_pos sin orden de marcha no re-disparan contacto pasivamente aquí
            // a menos que al menos una tenga movimiento o se encuentren ya dentro del radio.
            continue;
        }

        float pbx = 0.0f, pby = 0.0f, vbx = 0.0f, vby = 0.0f;
        simulation::WorldTime t_b_end = now;
        if (!active_land_motion_segment(cand, now, pbx, pby, vbx, vby, t_b_end)) {
            continue;
        }

        const std::int64_t overlap_sec = std::min(t_a_end, t_b_end) - now;
        if (overlap_sec < 0) {
            continue;
        }

        const double dx = static_cast<double>(pax) - static_cast<double>(pbx);
        const double dy = static_cast<double>(pay) - static_cast<double>(pby);
        const double dvx = static_cast<double>(vax) - static_cast<double>(vbx);
        const double dvy = static_cast<double>(vay) - static_cast<double>(vby);
        const double c = dx * dx + dy * dy - R2;

        std::int64_t hit_dt = -1;
        if (c <= 0.0) {
            const double b_coef_now = 2.0 * (dx * dvx + dy * dvy);
            // Si ya están dentro del radio pero se están alejando activamente (ej. retirada/evasión), NO re-enganchar.
            if (b_coef_now <= 0.0 && army.state != OperationalState::OutOfCombat &&
                cand.state != OperationalState::OutOfCombat) {
                hit_dt = 1;
            }
        } else if (overlap_sec > 0) {
            const double a_coef = dvx * dvx + dvy * dvy;
            const double b_coef = 2.0 * (dx * dvx + dy * dvy);
            if (a_coef > 1e-12) {
                const double disc = b_coef * b_coef - 4.0 * a_coef * c;
                if (disc >= 0.0) {
                    const double sqrt_d = std::sqrt(disc);
                    const double u0 = (-b_coef - sqrt_d) / (2.0 * a_coef);
                    const double u1 = (-b_coef + sqrt_d) / (2.0 * a_coef);
                    double u_hit = -1.0;
                    if (u0 >= 0.0 && u0 <= static_cast<double>(overlap_sec)) {
                        u_hit = u0;
                    } else if (u0 < 0.0 && u1 >= 0.0 && b_coef < 0.0) {
                        u_hit = 0.0;
                    }
                    if (u_hit >= 0.0 && u_hit <= static_cast<double>(overlap_sec)) {
                        hit_dt = std::max<std::int64_t>(1, static_cast<std::int64_t>(std::ceil(u_hit)));
                    }
                }
            }
        }

        if (hit_dt >= 0 && (best_dt < 0 || hit_dt < best_dt)) {
            best_dt = hit_dt;
            best_other_id = cand.id;
        }
    }

    if (best_other_id != kInvalidMilitaryId && best_dt >= 0) {
        army.contact_target_army_id = best_other_id;
        army.contact_event_id = sim_->schedule_in(
            best_dt,
            kMilitaryRoadContactEvent,
            kMilitarySubsystemId,
            22,
            static_cast<std::uint64_t>(army.id),
            army.contact_token,
            "Contacto enemigo en carretera");
    }
}

void MilitarySystem::schedule_naval_contact_checks(Army& army, simulation::WorldTime now) {
    if (sim_ == nullptr || world_ == nullptr || army.domain != UnitDomain::Naval ||
        !army.is_alive() || army.active_battle_id != kInvalidMilitaryId ||
        army.state == OperationalState::Retreating) {
        return;
    }
    if (army.contact_event_id != simulation::kInvalidEventId) {
        sim_->cancel_event(army.contact_event_id);
        army.contact_event_id = simulation::kInvalidEventId;
    }
    army.contact_target_army_id = kInvalidMilitaryId;
    ++army.contact_token;

    float pax = 0.0f, pay = 0.0f, vax = 0.0f, vay = 0.0f;
    simulation::WorldTime t_a_end = now;
    if (!active_naval_motion_segment(army, now, pax, pay, vax, vay, t_a_end)) {
        return;
    }
    const bool a_moving = (army.move_event_id != simulation::kInvalidEventId);
    const float R = std::max(4.0f, config_.road_contact_radius_px);
    const double R2 = static_cast<double>(R) * static_cast<double>(R);

    std::int64_t best_dt = -1;
    std::uint32_t best_other_id = kInvalidMilitaryId;

    for (const Army& cand : armies_) {
        if (!cand.is_alive() || cand.id == army.id || cand.domain != UnitDomain::Naval) {
            continue;
        }
        if (cand.state == OperationalState::Retreating) {
            continue;
        }
        if (!are_nations_hostile(army.owner_nation, cand.owner_nation)) {
            continue;
        }
        const bool cand_moving = (cand.move_event_id != simulation::kInvalidEventId);
        if (!a_moving && !cand_moving) {
            continue;
        }
        float pbx = 0.0f, pby = 0.0f, vbx = 0.0f, vby = 0.0f;
        simulation::WorldTime t_b_end = now;
        if (!active_naval_motion_segment(cand, now, pbx, pby, vbx, vby, t_b_end)) {
            continue;
        }
        const std::int64_t overlap_sec = std::min(t_a_end, t_b_end) - now;
        if (overlap_sec < 0) continue;

        const double dx = static_cast<double>(pax) - static_cast<double>(pbx);
        const double dy = static_cast<double>(pay) - static_cast<double>(pby);
        const double dvx = static_cast<double>(vax) - static_cast<double>(vbx);
        const double dvy = static_cast<double>(vay) - static_cast<double>(vby);
        const double c = dx * dx + dy * dy - R2;

        std::int64_t hit_dt = -1;
        if (c <= 0.0) {
            const double b_coef_now = 2.0 * (dx * dvx + dy * dvy);
            // Evitar bucle infinito en alta mar: no re-enganchar flotas que se están separando o recién agotadas.
            if (b_coef_now <= 0.0 && army.state != OperationalState::OutOfCombat &&
                cand.state != OperationalState::OutOfCombat) {
                hit_dt = 1;
            }
        } else if (overlap_sec > 0) {
            const double a_coef = dvx * dvx + dvy * dvy;
            const double b_coef = 2.0 * (dx * dvx + dy * dvy);
            if (a_coef > 1e-12) {
                const double disc = b_coef * b_coef - 4.0 * a_coef * c;
                if (disc >= 0.0) {
                    const double sqrt_d = std::sqrt(disc);
                    const double u0 = (-b_coef - sqrt_d) / (2.0 * a_coef);
                    const double u1 = (-b_coef + sqrt_d) / (2.0 * a_coef);
                    double u_hit = -1.0;
                    if (u0 >= 0.0 && u0 <= static_cast<double>(overlap_sec)) {
                        u_hit = u0;
                    } else if (u0 < 0.0 && u1 >= 0.0 && b_coef < 0.0) {
                        u_hit = 0.0;
                    }
                    if (u_hit >= 0.0 && u_hit <= static_cast<double>(overlap_sec)) {
                        hit_dt = std::max<std::int64_t>(1, static_cast<std::int64_t>(std::ceil(u_hit)));
                    }
                }
            }
        }
        if (hit_dt >= 0 && (best_dt < 0 || hit_dt < best_dt)) {
            best_dt = hit_dt;
            best_other_id = cand.id;
        }
    }

    if (best_other_id != kInvalidMilitaryId && best_dt >= 0) {
        army.contact_target_army_id = best_other_id;
        army.contact_event_id = sim_->schedule_in(
            best_dt,
            kMilitaryRoadContactEvent,
            kMilitarySubsystemId,
            22,
            static_cast<std::uint64_t>(army.id),
            army.contact_token,
            "Contacto enemigo en ruta marítima");
    }
}

void MilitarySystem::schedule_current_subnode(Army& army, simulation::WorldTime now) {
    // Mantiene compatibilidad de firma; delega al cálculo de contacto continuo actual.
    if (army.domain == UnitDomain::Naval) {
        schedule_naval_contact_checks(army, now);
    } else {
        schedule_road_contact_checks(army, now);
    }
}

void MilitarySystem::handle_border_cross(
    const simulation::SimulationEvent& ev,
    simulation::WorldTime now) {
    const std::uint32_t army_id = static_cast<std::uint32_t>(ev.payload_a);
    const std::int64_t tok = ev.payload_b;
    Army* army = find_army_mut(army_id);
    if (army == nullptr || !army->is_alive() || army->border_token != tok) {
        return;
    }
    army->border_event_id = simulation::kInvalidEventId;
    if (world_ == nullptr || army->domain != UnitDomain::Land ||
        army->active_battle_id != kInvalidMilitaryId ||
        army->route_index >= army->route.size()) {
        return;
    }
    const std::uint16_t entered_pid = army->route[army->route_index];
    if (army->state != OperationalState::Retreating) {
        // Dispara guerra sorpresa al cruzar la frontera física, SIN alterar todavía location_province ni capturar la ciudad.
        trigger_neutral_trespass_if_needed(army->owner_nation, entered_pid);
    }
    // Evalúa contactos analíticos sobre la segunda mitad del tramo (frontera -> centro destino).
    schedule_road_contact_checks(*army, now);
}

void MilitarySystem::handle_road_contact(
    const simulation::SimulationEvent& ev,
    simulation::WorldTime now) {
    const std::uint32_t army_id = static_cast<std::uint32_t>(ev.payload_a);
    const std::int64_t tok = ev.payload_b;
    Army* army = find_army_mut(army_id);
    if (army == nullptr || !army->is_alive() || army->contact_token != tok) {
        return;
    }
    army->contact_event_id = simulation::kInvalidEventId;
    const std::uint32_t other_id = army->contact_target_army_id;
    army->contact_target_army_id = kInvalidMilitaryId;

    if (army->active_battle_id != kInvalidMilitaryId || army->state == OperationalState::Retreating) {
        return;
    }
    Army* other = find_army_mut(other_id);
    if (other == nullptr || !other->is_alive() || other->domain != army->domain ||
        other->active_battle_id != kInvalidMilitaryId || other->state == OperationalState::Retreating ||
        !are_nations_hostile(army->owner_nation, other->owner_nation)) {
        // El objetivo previo cambió de curso o desapareció: recalcular posibles contactos restantes.
        if (army->domain == UnitDomain::Naval) {
            schedule_naval_contact_checks(*army, now);
        } else {
            schedule_road_contact_checks(*army, now);
        }
        return;
    }

    float ax = 0.0f, ay = 0.0f, bx = 0.0f, by = 0.0f;
    army_world_position(*army, now, ax, ay);
    army_world_position(*other, now, bx, by);
    const float dist = std::hypot(bx - ax, by - ay);
    if (dist > config_.road_contact_radius_px + 1.0f) {
        if (army->domain == UnitDomain::Naval) {
            schedule_naval_contact_checks(*army, now);
        } else {
            schedule_road_contact_checks(*army, now);
        }
        return;
    }

    const float cx = (ax + bx) * 0.5f;
    const float cy = (ay + by) * 0.5f;
    if (army->domain == UnitDomain::Naval) {
        // Mantener cada flota en SU coordenada real (sin salto al punto medio).
        army->nav_x = ax;
        army->nav_y = ay;
        army->has_naval_hold_pos = true;
        if (army->naval_route_index + 1U < army->naval_route.size()) {
            army->naval_edge_u = army->naval_route[army->naval_route_index];
            army->naval_edge_v = army->naval_route[army->naval_route_index + 1U];
        }
        other->nav_x = bx;
        other->nav_y = by;
        other->has_naval_hold_pos = true;
        if (other->naval_route_index + 1U < other->naval_route.size()) {
            other->naval_edge_u = other->naval_route[other->naval_route_index];
            other->naval_edge_v = other->naval_route[other->naval_route_index + 1U];
        }
        start_battle(army->id, other->id, world::kNoProvince, now, false, true, cx, cy);
        return;
    }

    std::uint16_t skirmish_pid = army->location_province;
    if (world_ != nullptr &&
        other->location_province < world_->provinces.size() &&
        army->location_province < world_->provinces.size()) {
        const auto& pa = world_->provinces[army->location_province];
        const auto& pb = world_->provinces[other->location_province];
        const float dpa = (cx - pa.center_x) * (cx - pa.center_x) + (cy - pa.center_y) * (cy - pa.center_y);
        const float dpb = (cx - pb.center_x) * (cx - pb.center_x) + (cy - pb.center_y) * (cy - pb.center_y);
        if (dpb < dpa) {
            skirmish_pid = other->location_province;
        }
    }

    // Mantener cada ejército en SU coordenada exacta (sin teletransportarlo al punto medio).
    army->has_road_hold_pos = true;
    army->road_hold_x = ax;
    army->road_hold_y = ay;
    other->has_road_hold_pos = true;
    other->road_hold_x = bx;
    other->road_hold_y = by;

    if (army->attack_move) {
        ++diagnostics_.attack_moves_engaged;
    }
    if (other->attack_move) {
        ++diagnostics_.attack_moves_engaged;
    }
    start_battle(army->id, other->id, skirmish_pid, now, false, true, cx, cy);
}

void MilitarySystem::schedule_next_move_hop(Army& army, simulation::WorldTime now) {
    if (sim_ == nullptr) {
        return;
    }
    if (army.domain == UnitDomain::Naval) {
        if (army.naval_route_index + 1U >= army.naval_route.size()) {
            return;
        }
        const NavalNode* cur_n = naval_graph_.node(army.naval_route[army.naval_route_index]);
        const NavalNode* next_n = naval_graph_.node(army.naval_route[army.naval_route_index + 1U]);
        if (cur_n == nullptr || next_n == nullptr) {
            return;
        }
        cancel_border_and_contact_events(army);
        bool had_live_nav_move = false;
        float live_nx = army.nav_x;
        float live_ny = army.nav_y;
        if (army.move_event_id != simulation::kInvalidEventId) {
            army_world_position(army, now, live_nx, live_ny);
            sim_->cancel_event(army.move_event_id);
            army.move_event_id = simulation::kInvalidEventId;
            had_live_nav_move = true;
        }
        const bool is_first_hop_from_hold = army.has_naval_hold_pos || had_live_nav_move;
        const bool is_final_hop_to_goal = (army.naval_route_index + 2U == army.naval_route.size()) && army.has_naval_goal_pos;
        const float sx = had_live_nav_move ? live_nx : (army.has_naval_hold_pos ? army.nav_x : cur_n->x);
        const float sy = had_live_nav_move ? live_ny : (army.has_naval_hold_pos ? army.nav_y : cur_n->y);
        (void)is_first_hop_from_hold;
        const float ex = is_final_hop_to_goal ? army.naval_goal_x : next_n->x;
        const float ey = is_final_hop_to_goal ? army.naval_goal_y : next_n->y;
        const float dx = ex - sx;
        const float dy = ey - sy;
        const float dist = std::sqrt(dx * dx + dy * dy);
        const double dist_km = geo_scale_.is_bound_to_projection()
            ? geo_scale_.distance_km_map(sx, sy, ex, ey)
            : -1.0;
        const bool port_boost = naval_edge_has_port_boost(
            naval_graph_, *this, army, army.naval_route[army.naval_route_index], army.naval_route[army.naval_route_index + 1U]);
        const std::int64_t hop_sec = compute_naval_hop_seconds_impl(
            config_, army, dist, port_boost, &geo_scale_, dist_km);
        ++army.move_token;
        army.hop_start_x = sx;
        army.hop_start_y = sy;
        army.hop_end_x = ex;
        army.hop_end_y = ey;
        army.nav_x = sx;
        army.nav_y = sy;
        army.has_naval_hold_pos = false;
        army.naval_edge_u = army.naval_route[army.naval_route_index];
        army.naval_edge_v = army.naval_route[army.naval_route_index + 1U];
        army.move_start_time = now;
        army.move_eta_time = now + hop_sec;
        army.state = (army.state == OperationalState::Retreating)
                         ? OperationalState::Retreating
                         : OperationalState::InTransit;
        army.move_event_id = sim_->schedule_in(
            hop_sec,
            kMilitaryMoveArriveEvent,
            kMilitarySubsystemId,
            20,
            static_cast<std::uint64_t>(army.id),
            army.move_token,
            is_final_hop_to_goal ? "Llegada a posición en ruta marítima" : "Tramo naval completado");
        schedule_naval_contact_checks(army, now);
        return;
    }

    if (army.route_index >= army.route.size()) {
        return;
    }
    const std::uint16_t next_pid = army.route[army.route_index];
    if (army.domain == UnitDomain::Land && world_ != nullptr &&
        army.location_province < world_->provinces.size() &&
        next_pid < world_->provinces.size()) {
        cancel_border_and_contact_events(army);
        army.sub_nodes.clear();
        army.sub_node_index = 0;

        const bool is_final_road_goal =
            (army.route_index + 1U == army.route.size()) && army.has_road_goal_pos;
        const auto& ap = world_->provinces[army.location_province];
        const auto& bp = world_->provinces[next_pid];
        float start_x = ap.center_x;
        float start_y = ap.center_y;
        if (army.move_event_id != simulation::kInvalidEventId) {
            army_world_position(army, now, start_x, start_y);
            sim_->cancel_event(army.move_event_id);
            army.move_event_id = simulation::kInvalidEventId;
            if (std::hypot(start_x - ap.center_x, start_y - ap.center_y) > 0.05f) {
                army.has_road_hold_pos = true;
                army.road_hold_x = start_x;
                army.road_hold_y = start_y;
            }
        } else if (army.has_road_hold_pos) {
            start_x = army.road_hold_x;
            start_y = army.road_hold_y;
        }
        const float end_x = is_final_road_goal ? army.road_goal_x : bp.center_x;
        const float end_y = is_final_road_goal ? army.road_goal_y : bp.center_y;

        float bx = (ap.center_x + bp.center_x) * 0.5f;
        float by = (ap.center_y + bp.center_y) * 0.5f;
        const bool same_prov_hop = (army.location_province == next_pid);
        bool has_bp = !same_prov_hop && land_hop_crossing_point(army.location_province, next_pid, bx, by);

        bool cross_border = has_bp;
        if (army.has_road_hold_pos && has_bp) {
            const float ds1 = point_segment_dist_sq_local(start_x, start_y, ap.center_x, ap.center_y, bx, by);
            const float ds2 = point_segment_dist_sq_local(start_x, start_y, bx, by, bp.center_x, bp.center_y);
            if (ds2 + 1.0f < ds1) {
                cross_border = false;
            }
        }
        if (is_final_road_goal && army.road_goal_province == army.location_province) {
            cross_border = false;
        }
        if (is_final_road_goal && has_bp && cross_border) {
            const float de1 = point_segment_dist_sq_local(end_x, end_y, ap.center_x, ap.center_y, bx, by);
            const float de2 = point_segment_dist_sq_local(end_x, end_y, bx, by, bp.center_x, bp.center_y);
            if (de1 + 1.0f < de2 && army.road_goal_province != next_pid) {
                cross_border = false;
            }
        }
        // Si ya habíamos cruzado la frontera en el mismo tramo y retrocedemos hacia la mitad de origen,
        // pasamos explícitamente por el punto fronterizo (bx, by) de esa carretera.
        if (same_prov_hop && army.has_road_hold_pos &&
            army.road_edge_u < world_->provinces.size() && army.road_edge_v < world_->provinces.size() &&
            army.road_edge_u != army.road_edge_v) {
            const std::uint16_t edge_other = (army.road_edge_u == army.location_province)
                                                 ? army.road_edge_v
                                                 : army.road_edge_u;
            float ebx = 0.0f, eby = 0.0f;
            if (edge_other < world_->provinces.size() &&
                land_hop_crossing_point(army.location_province, edge_other, ebx, eby)) {
                const auto& ep = world_->provinces[edge_other];
                const float ds_orig = point_segment_dist_sq_local(start_x, start_y, ap.center_x, ap.center_y, ebx, eby);
                const float ds_other = point_segment_dist_sq_local(start_x, start_y, ebx, eby, ep.center_x, ep.center_y);
                const float de_orig = point_segment_dist_sq_local(end_x, end_y, ap.center_x, ap.center_y, ebx, eby);
                const float de_other = point_segment_dist_sq_local(end_x, end_y, ebx, eby, ep.center_x, ep.center_y);
                if ((ds_other + 1.0f < ds_orig && de_orig + 1.0f < de_other) ||
                    (ds_orig + 1.0f < ds_other && de_other + 1.0f < de_orig)) {
                    bx = ebx;
                    by = eby;
                    has_bp = true;
                    cross_border = true;
                }
            }
        }

        std::int64_t hop_sec = 480;
        std::int64_t sec1 = 0;
        if (cross_border) {
            if (!army.has_road_hold_pos && !is_final_road_goal) {
                float d1 = 0.0f, d2 = 0.0f;
                std::int64_t raw_sec1 = 0, raw_sec2 = 0;
                compute_land_hop_segments(army, army.location_province, next_pid, d1, d2, raw_sec1, raw_sec2);
                const std::int64_t raw_sum = std::max<std::int64_t>(1, raw_sec1 + raw_sec2);
                hop_sec = std::max<std::int64_t>(480, raw_sum);
                sec1 = std::max<std::int64_t>(
                    60, static_cast<std::int64_t>(std::llround(
                            static_cast<double>(hop_sec) * static_cast<double>(raw_sec1) / static_cast<double>(raw_sum))));
                sec1 = std::min(sec1, std::max<std::int64_t>(60, hop_sec - 60));
            } else {
                const float d1 = std::max(1.0f, std::hypot(bx - start_x, by - start_y));
                const float d2 = std::max(1.0f, std::hypot(end_x - bx, end_y - by));
                sec1 = std::max<std::int64_t>(90, compute_land_subnode_seconds(army, army.location_province, next_pid, d1));
                const std::int64_t sec2 = std::max<std::int64_t>(90, compute_land_subnode_seconds(army, next_pid, army.location_province, d2));
                hop_sec = std::max<std::int64_t>(180, sec1 + sec2);
            }
            army.has_border_cross = true;
            army.border_cross_x = bx;
            army.border_cross_y = by;
            army.hop_border_time = now + sec1;
            ++army.border_token;
            army.border_event_id = sim_->schedule_in(
                sec1,
                kMilitaryBorderCrossEvent,
                kMilitarySubsystemId,
                21,
                static_cast<std::uint64_t>(army.id),
                army.border_token,
                "Cruce de frontera");
        } else {
            const float d_rem = std::max(1.0f, std::hypot(end_x - start_x, end_y - start_y));
            if (!army.has_road_hold_pos && !is_final_road_goal && !same_prov_hop) {
                float d_unused = 0.0f;
                hop_sec = compute_hop_seconds(army, army.location_province, next_pid, d_unused);
            } else {
                const std::uint16_t other_p = same_prov_hop ? world::kNoProvince : next_pid;
                hop_sec = std::max<std::int64_t>(90, compute_land_subnode_seconds(army, army.location_province, other_p, d_rem));
            }
            army.has_border_cross = false;
            army.border_cross_x = start_x;
            army.border_cross_y = start_y;
            army.hop_border_time = now;
        }

        ++army.move_token;
        army.hop_start_x = start_x;
        army.hop_start_y = start_y;
        army.has_road_hold_pos = false;
        army.road_edge_u = world::kNoProvince;
        army.road_edge_v = world::kNoProvince;
        army.hop_end_x = end_x;
        army.hop_end_y = end_y;
        army.move_start_time = now;
        army.move_eta_time = now + hop_sec;
        army.state = (army.state == OperationalState::Retreating)
                         ? OperationalState::Retreating
                         : OperationalState::InTransit;
        army.move_event_id = sim_->schedule_in(
            hop_sec,
            kMilitaryMoveArriveEvent,
            kMilitarySubsystemId,
            20,
            static_cast<std::uint64_t>(army.id),
            army.move_token,
            is_final_road_goal ? "Llegada a punto de carretera" : "Llegada a ciudad provincial");

        schedule_road_contact_checks(army, now);
        return;
    }

    float dist = 0.0f;
    const std::int64_t hop_sec = compute_hop_seconds(army, army.location_province, next_pid, dist);
    ++army.move_token;
    if (world_ != nullptr && army.location_province < world_->provinces.size() && next_pid < world_->provinces.size()) {
        army.hop_start_x = world_->provinces[army.location_province].center_x;
        army.hop_start_y = world_->provinces[army.location_province].center_y;
        army.hop_end_x = world_->provinces[next_pid].center_x;
        army.hop_end_y = world_->provinces[next_pid].center_y;
    }
    army.has_border_cross = false;
    army.move_start_time = now;
    army.move_eta_time = now + hop_sec;
    army.state = (army.state == OperationalState::Retreating) ? OperationalState::Retreating : OperationalState::InTransit;
    army.move_event_id = sim_->schedule_in(
        hop_sec,
        kMilitaryMoveArriveEvent,
        kMilitarySubsystemId,
        20,
        static_cast<std::uint64_t>(army.id),
        army.move_token,
        "Llegada de ejército");
}

core::Error MilitarySystem::issue_naval_move_to_node(
    std::uint32_t army_id,
    std::uint32_t goal_node_id) noexcept {
    Army* army = find_army_mut(army_id);
    if (army == nullptr || !army->is_alive() || army->domain != UnitDomain::Naval) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Flota naval no válida");
    }
    if (army->active_battle_id != kInvalidMilitaryId) {
        return core::Error::make(core::ErrorCode::InvalidState, "Use Retirada para salir de un combate activo");
    }
    if (army->amphibious_state == AmphibiousState::Landing ||
        army->amphibious_state == AmphibiousState::PreparingLanding) {
        return core::Error::make(core::ErrorCode::InvalidState,
                                 "Cancele el desembarco antes de mover la flota");
    }
    const NavalNode* goal_n = naval_graph_.node(goal_node_id);
    if (army->naval_node_id == kInvalidNavalNode || goal_n == nullptr) {
        return core::Error::make(core::ErrorCode::InvalidState, "Nodo marítimo inválido");
    }
    if (!army->has_naval_hold_pos && army->move_event_id == simulation::kInvalidEventId &&
        army->naval_node_id == goal_node_id) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "La flota ya está en esa posición marítima");
    }

    NavalEdgePointPick pick = {};
    pick.valid = true;
    pick.on_edge = false;
    pick.world_x = goal_n->x;
    pick.world_y = goal_n->y;
    pick.nearest_node = goal_node_id;

    std::vector<std::uint32_t> nodes;
    float total_dist = 0.0f;
    std::int64_t total_sec = 0;
    bool start_hold = false, same_edge = false;
    std::uint32_t su = kInvalidNavalNode, sv = kInvalidNavalNode;
    float sx = 0.0f, sy = 0.0f;
    const core::Error perr = plan_naval_point_route(
        *army, pick, nodes, total_dist, total_sec, start_hold, su, sv, sx, sy, same_edge);
    if (!perr.is_ok()) {
        ++diagnostics_.invalid_routes_rejected;
        set_status_message("Ruta marítima rechazada: sin paso navegable por agua.");
        return perr;
    }

    cancel_pending_delay(*army);
    stop_bombardment(army_id);
    cancel_border_and_contact_events(*army);
    if (army->move_event_id != simulation::kInvalidEventId && sim_ != nullptr) {
        sim_->cancel_event(army->move_event_id);
        army->move_event_id = simulation::kInvalidEventId;
    }

    army->origin_province = army->location_province;
    army->destination_province = goal_n->province_id;
    army->auto_disembark_pending = false;
    army->auto_disembark_province = world::kNoProvince;
    army->auto_disembark_final_province = world::kNoProvince;
    army->route.clear();
    army->route_index = 0;
    army->sub_nodes.clear();
    army->sub_node_index = 0;
    army->naval_route = std::move(nodes);
    army->naval_route_index = 0;
    army->has_naval_hold_pos = start_hold;
    army->nav_x = sx;
    army->nav_y = sy;
    army->naval_edge_u = su;
    army->naval_edge_v = sv;
    army->has_naval_goal_pos = false;
    army->naval_goal_x = 0.0f;
    army->naval_goal_y = 0.0f;
    army->naval_goal_edge_u = kInvalidNavalNode;
    army->naval_goal_edge_v = kInvalidNavalNode;
    army->state = OperationalState::InTransit;
    schedule_next_move_hop(*army, sim_->current_time());
    ++diagnostics_.moves_ordered;

    if (goal_n->province_id != world::kNoProvince && goal_n->province_id < world_->provinces.size()) {
        set_status_message("%s navega hacia puerto de %s (~%.1f h).",
                           army->name.c_str(),
                           world_->provinces[goal_n->province_id].name.c_str(),
                           static_cast<double>(total_sec) / 3600.0);
    } else {
        set_status_message("%s navega hacia zona marítima #%u (~%.1f h).",
                           army->name.c_str(),
                           static_cast<unsigned>(goal_n->sea_zone_id),
                           static_cast<double>(total_sec) / 3600.0);
    }
    return core::Error::ok();
}

core::Error MilitarySystem::issue_naval_move_to_point(
    std::uint32_t army_id,
    float world_x,
    float world_y,
    float max_edge_snap_px) noexcept {
    Army* army = find_army_mut(army_id);
    if (army == nullptr || !army->is_alive() || army->domain != UnitDomain::Naval) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Flota naval no válida");
    }
    if (army->active_battle_id != kInvalidMilitaryId) {
        return core::Error::make(core::ErrorCode::InvalidState, "Use Retirada para salir de un combate activo");
    }
    if (army->amphibious_state == AmphibiousState::Landing ||
        army->amphibious_state == AmphibiousState::PreparingLanding) {
        return core::Error::make(core::ErrorCode::InvalidState,
                                 "Cancele el desembarco antes de mover la flota");
    }
    const int ix = static_cast<int>(std::floor(world_x));
    const int iy = static_cast<int>(std::floor(world_y));
    if (!naval_graph_.is_water(ix, iy)) {
        ++diagnostics_.invalid_routes_rejected;
        set_status_message("Ruta marítima rechazada: destino en tierra.");
        return core::Error::make(core::ErrorCode::InvalidState,
                                 "Destino en tierra: elija agua o puerto");
    }
    const NavalEdgePointPick pick = naval_graph_.pick_water_point(world_x, world_y, max_edge_snap_px, 2.5f);
    if (!pick.valid) {
        ++diagnostics_.invalid_routes_rejected;
        set_status_message("Ruta marítima rechazada: sin zona navegable cercana.");
        return core::Error::make(core::ErrorCode::InvalidState,
                                 "No hay zona marítima navegable cercana");
    }
    if (!pick.on_edge && pick.nearest_node != kInvalidNavalNode) {
        return issue_naval_move_to_node(army_id, pick.nearest_node);
    }

    std::vector<std::uint32_t> nodes;
    float dist = 0.0f;
    std::int64_t secs = 0;
    bool start_hold = false, same_edge = false;
    std::uint32_t su = kInvalidNavalNode, sv = kInvalidNavalNode;
    float sx = 0.0f, sy = 0.0f;
    const core::Error err = plan_naval_point_route(
        *army, pick, nodes, dist, secs, start_hold, su, sv, sx, sy, same_edge);
    if (!err.is_ok()) {
        ++diagnostics_.invalid_routes_rejected;
        set_status_message("Ruta marítima rechazada: %s.", err.message);
        return err;
    }

    cancel_pending_delay(*army);
    stop_bombardment(army_id);
    cancel_border_and_contact_events(*army);
    if (army->move_event_id != simulation::kInvalidEventId && sim_ != nullptr) {
        sim_->cancel_event(army->move_event_id);
        army->move_event_id = simulation::kInvalidEventId;
    }

    army->origin_province = army->location_province;
    army->destination_province = world::kNoProvince;
    army->auto_disembark_pending = false;
    army->auto_disembark_province = world::kNoProvince;
    army->auto_disembark_final_province = world::kNoProvince;
    army->route.clear();
    army->route_index = 0;
    army->sub_nodes.clear();
    army->sub_node_index = 0;
    army->naval_route = std::move(nodes);
    army->naval_route_index = 0;
    army->has_naval_hold_pos = start_hold;
    army->nav_x = sx;
    army->nav_y = sy;
    army->naval_edge_u = su;
    army->naval_edge_v = sv;
    army->has_naval_goal_pos = true;
    army->naval_goal_x = pick.world_x;
    army->naval_goal_y = pick.world_y;
    const bool has_pick_edge = (pick.edge_u != kInvalidNavalNode && pick.edge_v != kInvalidNavalNode);
    army->naval_goal_edge_u = has_pick_edge ? pick.edge_u : army->naval_route[army->naval_route.size() - 2U];
    army->naval_goal_edge_v = has_pick_edge ? pick.edge_v : army->naval_route.back();
    army->state = OperationalState::InTransit;
    schedule_next_move_hop(*army, sim_->current_time());
    ++diagnostics_.moves_ordered;
    set_status_message("%s navega en rumbo libre (~%.1f h).",
                       army->name.c_str(),
                       static_cast<double>(secs) / 3600.0);
    return core::Error::ok();
}

core::Error MilitarySystem::issue_move_order(
    std::uint32_t army_id,
    std::uint16_t destination_province) noexcept {
    Army* army = find_army_mut(army_id);
    if (army == nullptr || !army->is_alive()) {
        if (is_army_embarked(army_id)) {
            return core::Error::make(core::ErrorCode::InvalidState,
                                     "Las tropas embarcadas no pueden moverse por tierra");
        }
        return core::Error::make(core::ErrorCode::InvalidArgument, "Ejército no válido");
    }
    if (army->active_battle_id != kInvalidMilitaryId) {
        return core::Error::make(core::ErrorCode::InvalidState, "Use Retirada para salir de un combate activo");
    }
    if (army->amphibious_state == AmphibiousState::PreparingEmbark) {
        return core::Error::make(core::ErrorCode::InvalidState,
                                 "Cancele el embarque antes de mover el ejército");
    }
    if (army->amphibious_state == AmphibiousState::Landing ||
        army->amphibious_state == AmphibiousState::PreparingLanding) {
        return core::Error::make(core::ErrorCode::InvalidState,
                                 "Cancele el desembarco antes de mover la flota");
    }

    // Ruta estrictamente marítima para buques y transportes.
    if (army->domain == UnitDomain::Naval) {
        if (army->is_auto_transport && army->is_carrying_troops()) {
            return order_naval_disembark_at_province(army_id, destination_province);
        }
        if (army->is_carrying_troops() &&
            destination_province == army->location_province &&
            valid_docked_port(naval_graph_, *army, destination_province)) {
            return order_disembark(army_id, destination_province, 0, UnitType::Infantry, 0);
        }
        std::vector<std::uint32_t> nodes;
        float total_dist = 0.0f;
        std::int64_t total_sec = 0;
        const core::Error rerr = find_naval_route_to_province(
            army_id, destination_province, nodes, total_dist, total_sec);
        if (!rerr.is_ok()) {
            ++diagnostics_.invalid_routes_rejected;
            set_status_message("Ruta rechazada: %s.", rerr.message);
            return rerr;
        }
        return issue_naval_move_to_node(army_id, nodes.back());
    }

    std::vector<std::uint16_t> route;
    float total_dist = 0.0f;
    std::int64_t total_sec = 0;
    const core::Error rerr = find_route(army_id, destination_province, route, total_dist, total_sec);
    if (!rerr.is_ok()) {
        // Embarque automático (Supremacy 1914): unidades terrestres y globos de observación
        // sin ruta por tierra cruzan estrechos/mares mediante transporte temporal.
        if ((army->domain == UnitDomain::Land || is_observation_balloon_only(*army)) &&
            destination_province != army->location_province &&
            destination_province < world_->provinces.size()) {
            std::uint16_t embark_pid = world::kNoProvince;
            std::uint32_t embark_node = kInvalidNavalNode;
            std::uint32_t land_node = kInvalidNavalNode;
            std::uint16_t disembark_pid = world::kNoProvince;
            std::uint16_t final_land_pid = world::kNoProvince;
            std::vector<std::uint16_t> land_route;
            std::int64_t sea_total_sec = 0;
            if (plan_auto_sea_crossing(*army, destination_province,
                                       embark_pid, embark_node, land_node,
                                       disembark_pid, final_land_pid,
                                       land_route, sea_total_sec)) {
                clear_auto_embark_pending(*army);
                army->has_road_goal_pos = false;
                army->road_goal_province = world::kNoProvince;
                if (embark_pid == army->location_province) {
                    return start_auto_embark(*army, embark_pid, embark_node, land_node,
                                             disembark_pid, final_land_pid);
                }
                if (sim_ != nullptr && army->move_event_id != simulation::kInvalidEventId &&
                    army->location_province < world_->provinces.size()) {
                    float cx = 0.0f, cy = 0.0f;
                    army_world_position(*army, sim_->current_time(), cx, cy);
                    const auto& lp = world_->provinces[army->location_province];
                    if (std::hypot(cx - lp.center_x, cy - lp.center_y) > 0.05f) {
                        army->road_hold_x = cx;
                        army->road_hold_y = cy;
                        army->has_road_hold_pos = true;
                    }
                }
                cancel_pending_delay(*army);
                stop_bombardment(army_id);
                cancel_border_and_contact_events(*army);
                if (army->move_event_id != simulation::kInvalidEventId && sim_ != nullptr) {
                    sim_->cancel_event(army->move_event_id);
                    army->move_event_id = simulation::kInvalidEventId;
                }
                army->origin_province = army->location_province;
                army->destination_province = destination_province;
                army->route = std::move(land_route);
                army->route_index = 0;
                army->sub_nodes.clear();
                army->sub_node_index = 0;
                army->naval_route.clear();
                army->naval_route_index = 0;
                army->garrison_entrench_hours = 0;
                army->auto_embark_pending = true;
                army->auto_embark_dest_province = disembark_pid;
                army->auto_embark_final_province = final_land_pid;
                army->auto_embark_from_node = embark_node;
                army->auto_embark_to_node = land_node;
                army->state = OperationalState::InTransit;
                schedule_next_move_hop(*army, sim_->current_time());
                ++diagnostics_.moves_ordered;
                set_status_message("%s marcha hacia puerto de %s para embarcar rumbo a %s (~%.1f h).",
                                   army->name.c_str(),
                                   world_->provinces[embark_pid].name.c_str(),
                                   world_->provinces[destination_province].name.c_str(),
                                   static_cast<double>(sea_total_sec) / 3600.0);
                return core::Error::ok();
            }
        }
        ++diagnostics_.invalid_routes_rejected;
        set_status_message("Ruta rechazada: %s.", rerr.message);
        return rerr;
    }

    // Capturar posición actual si ya se encontraba en marcha sobre carretera antes de re-enrutar.
    if (sim_ != nullptr && army->domain == UnitDomain::Land &&
        army->move_event_id != simulation::kInvalidEventId && world_ != nullptr &&
        army->location_province < world_->provinces.size()) {
        float cx = 0.0f, cy = 0.0f;
        army_world_position(*army, sim_->current_time(), cx, cy);
        const auto& lp = world_->provinces[army->location_province];
        if (std::hypot(cx - lp.center_x, cy - lp.center_y) > 0.05f) {
            army->road_hold_x = cx;
            army->road_hold_y = cy;
            army->has_road_hold_pos = true;
            if (army->route_index < army->route.size() && army->route[army->route_index] != army->location_province) {
                army->road_edge_u = army->location_province;
                army->road_edge_v = army->route[army->route_index];
            } else {
                infer_road_edge_for_point(*army, cx, cy, army->road_edge_u, army->road_edge_v);
            }
        }
    }

    // Si parte desde un tramo de carretera distinto al primer salto, regresar primero al nodo de conexión para no cruzar campo traviesa.
    if (army->domain == UnitDomain::Land && army->has_road_hold_pos &&
        army->location_province < world_->provinces.size() && !route.empty()) {
        std::uint16_t eu = army->road_edge_u;
        std::uint16_t ev = army->road_edge_v;
        if (eu == world::kNoProvince || ev == world::kNoProvince) {
            infer_road_edge_for_point(*army, army->road_hold_x, army->road_hold_y, eu, ev);
        }
        const std::uint16_t first_hop = route.front();
        const bool on_first_edge = (eu == army->location_province && ev == first_hop) ||
                                   (ev == army->location_province && eu == first_hop);
        if (!on_first_edge && first_hop != army->location_province) {
            route.insert(route.begin(), army->location_province);
        }
    }

    cancel_pending_delay(*army);
    stop_bombardment(army_id);
    cancel_border_and_contact_events(*army);
    if (army->move_event_id != simulation::kInvalidEventId && sim_ != nullptr) {
        sim_->cancel_event(army->move_event_id);
        army->move_event_id = simulation::kInvalidEventId;
    }

    clear_auto_embark_pending(*army);
    army->has_road_goal_pos = false;
    army->road_goal_province = world::kNoProvince;
    army->road_goal_edge_u = world::kNoProvince;
    army->road_goal_edge_v = world::kNoProvince;
    army->origin_province = army->location_province;
    army->destination_province = destination_province;
    army->route = std::move(route);
    army->route_index = 0;
    army->sub_nodes.clear();
    army->sub_node_index = 0;
    army->naval_route.clear();
    army->naval_route_index = 0;
    army->garrison_entrench_hours = 0;
    army->state = OperationalState::InTransit;
    schedule_next_move_hop(*army, sim_->current_time());
    ++diagnostics_.moves_ordered;
    set_status_message("%s hacia %s (ETA ~%.1f h).",
                       army->name.c_str(),
                       world_->provinces[destination_province].name.c_str(),
                       static_cast<double>(total_sec) / 3600.0);
    return core::Error::ok();
}

bool MilitarySystem::infer_road_edge_for_point(
    const Army& army,
    float wx,
    float wy,
    std::uint16_t& out_u,
    std::uint16_t& out_v) const noexcept {
    out_u = world::kNoProvince;
    out_v = world::kNoProvince;
    if (world_ == nullptr || army.domain != UnitDomain::Land) {
        return false;
    }
    float best_d2 = 36.0f * 36.0f;
    for (std::size_t ui = 0; ui < world_->provinces.size(); ++ui) {
        const auto& up = world_->provinces[ui];
        for (const world::ProvinceNeighbor& nb : up.neighbors) {
            const std::uint16_t v = nb.province_id;
            if (v <= ui || v >= world_->provinces.size()) continue;
            float tmp_d = 0.0f;
            if (!can_step_between_for_army(army, static_cast<std::uint16_t>(ui), v, tmp_d)) continue;
            const auto& vp = world_->provinces[v];
            float bx = (up.center_x + vp.center_x) * 0.5f;
            float by = (up.center_y + vp.center_y) * 0.5f;
            land_hop_crossing_point(static_cast<std::uint16_t>(ui), v, bx, by);
            const float d1 = point_segment_dist_sq_local(wx, wy, up.center_x, up.center_y, bx, by);
            const float d2 = point_segment_dist_sq_local(wx, wy, bx, by, vp.center_x, vp.center_y);
            const float dmin = std::min(d1, d2);
            if (dmin < best_d2) {
                best_d2 = dmin;
                out_u = static_cast<std::uint16_t>(ui);
                out_v = v;
            }
        }
    }
    return (out_u != world::kNoProvince && out_v != world::kNoProvince);
}

RoadPointPick MilitarySystem::snap_world_point_for_army(
    std::uint32_t army_id,
    float world_x,
    float world_y,
    float max_road_snap_px) const noexcept {
    RoadPointPick pick;
    if (world_ == nullptr) return pick;
    const Army* army = find_army(army_id);
    if (army == nullptr || !army->is_alive()) return pick;

    const int ix = static_cast<int>(std::lround(world_x));
    const int iy = static_cast<int>(std::lround(world_y));
    const std::uint16_t click_pid = world_->province_at(ix, iy);
    if (click_pid == world::kNoProvince) {
        pick.valid = true;
        pick.is_water = true;
        pick.world_x = world_x;
        pick.world_y = world_y;
        return pick;
    }

    if (army->domain != UnitDomain::Land) {
        const auto& cp = world_->provinces[click_pid];
        pick.valid = true;
        pick.on_road = false;
        pick.province_id = click_pid;
        pick.world_x = cp.center_x;
        pick.world_y = cp.center_y;
        return pick;
    }

    const float road_snap = std::max(8.0f, max_road_snap_px);
    const float city_snap = std::max(3.5f, std::min(8.5f, road_snap * 0.35f));
    const float city_snap2 = city_snap * city_snap;
    float best_city_d2 = city_snap2;
    std::uint16_t near_city = world::kNoProvince;
    for (std::size_t pi = 0; pi < world_->provinces.size(); ++pi) {
        const auto& cp = world_->provinces[pi];
        const float dx = world_x - cp.center_x;
        const float dy = world_y - cp.center_y;
        const float d2 = dx * dx + dy * dy;
        if (d2 <= best_city_d2) {
            best_city_d2 = d2;
            near_city = static_cast<std::uint16_t>(pi);
        }
    }
    if (near_city < world_->provinces.size()) {
        const auto& cp = world_->provinces[near_city];
        pick.valid = true;
        pick.on_road = false;
        pick.province_id = near_city;
        pick.world_x = cp.center_x;
        pick.world_y = cp.center_y;
        return pick;
    }

    auto project_to_seg = [](float px, float py, float ax, float ay, float bx, float by,
                             float& qx, float& qy, float& t_out, float& d2) noexcept {
        const float abx = bx - ax;
        const float aby = by - ay;
        const float denom = abx * abx + aby * aby;
        float t = 0.0f;
        if (denom > 1e-6f) {
            t = std::max(0.0f, std::min(1.0f, ((px - ax) * abx + (py - ay) * aby) / denom));
        }
        qx = ax + abx * t;
        qy = ay + aby * t;
        t_out = t;
        d2 = (px - qx) * (px - qx) + (py - qy) * (py - qy);
    };

    float best_d2 = road_snap * road_snap;
    for (std::size_t ui = 0; ui < world_->provinces.size(); ++ui) {
        const auto& up = world_->provinces[ui];
        for (const world::ProvinceNeighbor& nb : up.neighbors) {
            const std::uint16_t v = nb.province_id;
            if (v <= ui || v >= world_->provinces.size()) continue;
            float tmp_d = 0.0f;
            if (!can_step_between_for_army(*army, static_cast<std::uint16_t>(ui), v, tmp_d)) continue;
            const auto& vp = world_->provinces[v];
            float bx = (up.center_x + vp.center_x) * 0.5f;
            float by = (up.center_y + vp.center_y) * 0.5f;
            land_hop_crossing_point(static_cast<std::uint16_t>(ui), v, bx, by);
            const float l1 = std::max(1.0f, std::hypot(bx - up.center_x, by - up.center_y));
            const float l2 = std::max(1.0f, std::hypot(vp.center_x - bx, vp.center_y - by));
            const float ltot = l1 + l2;

            float q1x = 0.0f, q1y = 0.0f, t1 = 0.0f, d1 = 0.0f;
            project_to_seg(world_x, world_y, up.center_x, up.center_y, bx, by, q1x, q1y, t1, d1);
            if (d1 < best_d2) {
                best_d2 = d1;
                pick.valid = true;
                pick.on_road = true;
                pick.edge_u = static_cast<std::uint16_t>(ui);
                pick.edge_v = v;
                pick.province_id = static_cast<std::uint16_t>(ui);
                pick.world_x = q1x;
                pick.world_y = q1y;
                pick.edge_progress_pct = static_cast<std::int32_t>(std::lround((l1 * t1 / ltot) * 100.0f));
            }
            float q2x = 0.0f, q2y = 0.0f, t2 = 0.0f, d2 = 0.0f;
            project_to_seg(world_x, world_y, bx, by, vp.center_x, vp.center_y, q2x, q2y, t2, d2);
            if (d2 < best_d2) {
                best_d2 = d2;
                pick.valid = true;
                pick.on_road = true;
                pick.edge_u = static_cast<std::uint16_t>(ui);
                pick.edge_v = v;
                pick.province_id = v;
                pick.world_x = q2x;
                pick.world_y = q2y;
                pick.edge_progress_pct = static_cast<std::int32_t>(std::lround(((l1 + l2 * t2) / ltot) * 100.0f));
            }
        }
    }

    if (pick.valid) {
        return pick;
    }

    // Fuera del radio de carretera: apunta al nodo de ciudad de la provincia bajo el cursor.
    const auto& cp = world_->provinces[click_pid];
    pick.valid = true;
    pick.on_road = false;
    pick.province_id = click_pid;
    pick.world_x = cp.center_x;
    pick.world_y = cp.center_y;
    return pick;
}

core::Error MilitarySystem::plan_road_point_route(
    const Army& army,
    float world_x,
    float world_y,
    float max_road_snap_px,
    RoadPointPick& out_pick,
    std::vector<std::uint16_t>& out_route,
    std::uint16_t& out_final_goal_pid) const noexcept {
    out_route.clear();
    out_final_goal_pid = world::kNoProvince;
    out_pick = snap_world_point_for_army(army.id, world_x, world_y, max_road_snap_px);
    if (!out_pick.valid || out_pick.is_water || out_pick.province_id >= world_->provinces.size()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Punto de destino inválido");
    }

    const simulation::WorldTime now = (sim_ != nullptr) ? sim_->current_time() : 0;
    float cur_x = 0.0f, cur_y = 0.0f;
    army_world_position(army, now, cur_x, cur_y);
    const std::uint16_t loc_pid = army.location_province;
    if (loc_pid >= world_->provinces.size()) {
        return core::Error::make(core::ErrorCode::InvalidState, "Provincia origen inválida");
    }

    const auto& lp = world_->provinces[loc_pid];
    const bool off_center = (std::hypot(cur_x - lp.center_x, cur_y - lp.center_y) > 0.05f);

    if (std::hypot(out_pick.world_x - cur_x, out_pick.world_y - cur_y) < 2.0f) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "El ejército ya está en ese punto");
    }

    std::uint16_t cur_eu = world::kNoProvince;
    std::uint16_t cur_ev = world::kNoProvince;
    if (off_center) {
        if (army.move_event_id != simulation::kInvalidEventId &&
            army.route_index < army.route.size() &&
            army.route[army.route_index] != loc_pid) {
            cur_eu = loc_pid;
            cur_ev = army.route[army.route_index];
        } else if (army.road_edge_u < world_->provinces.size() && army.road_edge_v < world_->provinces.size()) {
            cur_eu = army.road_edge_u;
            cur_ev = army.road_edge_v;
        } else {
            infer_road_edge_for_point(army, cur_x, cur_y, cur_eu, cur_ev);
        }
    }

    out_final_goal_pid = out_pick.province_id;

    // Caso 1: origen y destino están en el mismo tramo de carretera (u <-> v) -> mover directo sobre el tramo.
    if (out_pick.on_road && off_center && cur_eu < world_->provinces.size() && cur_ev < world_->provinces.size() &&
        ((cur_eu == out_pick.edge_u && cur_ev == out_pick.edge_v) ||
         (cur_eu == out_pick.edge_v && cur_ev == out_pick.edge_u))) {
        out_route.push_back(out_pick.province_id);
        return core::Error::ok();
    }

    // Caso 2: destino en tramo de carretera (seg_u <-> seg_v) desde ciudad o desde otra carretera.
    if (out_pick.on_road) {
        const std::uint16_t seg_u = out_pick.edge_u;
        const std::uint16_t seg_v = out_pick.edge_v;
        if (loc_pid == seg_u || loc_pid == seg_v) {
            if (!off_center) {
                if (out_pick.province_id == loc_pid) {
                    out_route.push_back(loc_pid);
                } else {
                    out_route.push_back(out_pick.province_id);
                }
                return core::Error::ok();
            }
            // Estaba en otra carretera conectada a loc_pid: primero regresar a loc_pid.center y luego salir al tramo.
            out_route.push_back(loc_pid);
            out_route.push_back(out_pick.province_id);
            return core::Error::ok();
        }

        // Destino remoto sobre tramo (seg_u <-> seg_v): evaluar entrada por seg_u o por seg_v.
        std::vector<std::uint16_t> r_u, r_v;
        float du = 0.0f, dv = 0.0f;
        std::int64_t su = 0, sv = 0;
        const bool ok_u = find_route(army.id, seg_u, r_u, du, su).is_ok() &&
                          (seg_u == out_pick.province_id ||
                           can_nation_transit(army.owner_nation, world_->provinces[seg_u].nation_id));
        const bool ok_v = find_route(army.id, seg_v, r_v, dv, sv).is_ok() &&
                          (seg_v == out_pick.province_id ||
                           can_nation_transit(army.owner_nation, world_->provinces[seg_v].nation_id));
        if (!ok_u && !ok_v) {
            return core::Error::make(core::ErrorCode::InvalidState, "Sin ruta terrestre hasta el tramo seleccionado");
        }
        const std::uint16_t entry = (ok_u && (!ok_v || su <= sv)) ? seg_u : seg_v;
        out_route = (entry == seg_u) ? std::move(r_u) : std::move(r_v);
        if (off_center && !out_route.empty()) {
            const std::uint16_t first_hop = out_route.front();
            const bool on_first_edge =
                ((cur_eu == loc_pid && cur_ev == first_hop) || (cur_ev == loc_pid && cur_eu == first_hop));
            if (!on_first_edge) {
                out_route.insert(out_route.begin(), loc_pid);
            }
        }
        if (out_pick.province_id == entry) {
            // Ya llegamos a entry.center; el último tramo corto camina desde entry.center hacia (road_goal_x, road_goal_y).
            out_route.push_back(entry);
        } else {
            // Cruzamos desde entry hacia la otra mitad del tramo donde está out_pick.province_id.
            out_route.push_back(out_pick.province_id);
        }
        return core::Error::ok();
    }

    // Caso 3: destino es nodo ciudad (out_pick.on_road == false).
    if (out_pick.province_id == loc_pid) {
        if (!off_center) {
            return core::Error::make(core::ErrorCode::InvalidArgument, "El ejército ya está en esa ciudad");
        }
        out_route.push_back(loc_pid);
        return core::Error::ok();
    }

    float d_tmp = 0.0f;
    std::int64_t s_tmp = 0;
    const core::Error rerr = find_route(army.id, out_pick.province_id, out_route, d_tmp, s_tmp);
    if (!rerr.is_ok()) {
        return rerr;
    }
    if (off_center && !out_route.empty()) {
        const std::uint16_t first_hop = out_route.front();
        const bool on_first_edge =
            ((cur_eu == loc_pid && cur_ev == first_hop) || (cur_ev == loc_pid && cur_eu == first_hop));
        if (!on_first_edge) {
            out_route.insert(out_route.begin(), loc_pid);
        }
    }
    return core::Error::ok();
}

core::Error MilitarySystem::preview_move_to_point(
    std::uint32_t army_id,
    float world_x,
    float world_y,
    float max_road_snap_px,
    RoadPointPick& out_pick,
    std::vector<std::pair<float, float>>& out_polyline,
    std::int64_t& out_travel_seconds,
    float& out_distance_px) const {
    out_polyline.clear();
    out_travel_seconds = 0;
    out_distance_px = 0.0f;
    out_pick = {};
    if (world_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    const Army* army = find_army(army_id);
    if (army == nullptr || !army->is_alive()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Ejército no válido");
    }
    if (army->domain != UnitDomain::Land) {
        out_pick = snap_world_point_for_army(army_id, world_x, world_y, max_road_snap_px);
        if (out_pick.province_id < world_->provinces.size()) {
            std::vector<std::uint16_t> route;
            const core::Error err = find_route(army_id, out_pick.province_id, route, out_distance_px, out_travel_seconds);
            if (!err.is_ok()) return err;
            float sx = 0.0f, sy = 0.0f;
            const simulation::WorldTime now = (sim_ != nullptr) ? sim_->current_time() : 0;
            army_world_position(*army, now, sx, sy);
            out_polyline.push_back({sx, sy});
            for (std::uint16_t hp : route) {
                if (hp < world_->provinces.size()) {
                    out_polyline.push_back({world_->provinces[hp].center_x, world_->provinces[hp].center_y});
                }
            }
            return core::Error::ok();
        }
        return core::Error::make(core::ErrorCode::InvalidArgument, "Destino no válido");
    }

    const simulation::WorldTime now = (sim_ != nullptr) ? sim_->current_time() : 0;
    float sx = 0.0f, sy = 0.0f;
    army_world_position(*army, now, sx, sy);

    std::vector<std::uint16_t> route;
    std::uint16_t final_goal_pid = world::kNoProvince;
    const core::Error perr = plan_road_point_route(
        *army, world_x, world_y, max_road_snap_px, out_pick, route, final_goal_pid);
    if (!perr.is_ok()) {
        if (out_pick.province_id == world::kNoProvince) {
            const std::uint32_t goal_node = naval_graph_.nearest_node_to_water(world_x, world_y, 64.0f);
            if (goal_node != kInvalidNavalNode) {
                std::uint16_t embark_pid = world::kNoProvince;
                std::uint32_t embark_node = kInvalidNavalNode;
                std::vector<std::uint16_t> land_route;
                std::int64_t est_sec = 0;
                if (plan_auto_embark_to_water(*army, goal_node, embark_pid, embark_node, land_route, est_sec)) {
                    out_pick.valid = true;
                    out_pick.on_road = false;
                    if (const NavalNode* gn = naval_graph_.node(goal_node)) {
                        out_pick.world_x = gn->x;
                        out_pick.world_y = gn->y;
                    }
                    out_polyline.push_back({sx, sy});
                    for (std::uint16_t lp_id : land_route) {
                        if (lp_id < world_->provinces.size()) {
                            out_polyline.push_back({world_->provinces[lp_id].center_x,
                                                    world_->provinces[lp_id].center_y});
                        }
                    }
                    std::vector<std::uint32_t> sea_path;
                    float sea_dist = 0.0f;
                    if (embark_node != kInvalidNavalNode &&
                        naval_graph_.find_path_nodes(embark_node, goal_node, sea_path, sea_dist)) {
                        for (std::uint32_t nid : sea_path) {
                            if (const NavalNode* nn = naval_graph_.node(nid)) {
                                out_polyline.push_back({nn->x, nn->y});
                            }
                        }
                    }
                    for (std::size_t k = 0; k + 1U < out_polyline.size(); ++k) {
                        out_distance_px += std::hypot(
                            out_polyline[k + 1U].first - out_polyline[k].first,
                            out_polyline[k + 1U].second - out_polyline[k].second);
                    }
                    out_travel_seconds = est_sec;
                    return core::Error::ok();
                }
            }
        }
        if (out_pick.province_id < world_->provinces.size() &&
            out_pick.province_id != army->location_province) {
            std::uint16_t embark_pid = world::kNoProvince;
            std::uint32_t embark_node = kInvalidNavalNode;
            std::uint32_t land_node = kInvalidNavalNode;
            std::uint16_t disembark_pid = world::kNoProvince;
            std::uint16_t final_land_pid = world::kNoProvince;
            std::vector<std::uint16_t> land_route;
            std::int64_t sea_total_sec = 0;
            if (plan_auto_sea_crossing(*army, out_pick.province_id,
                                       embark_pid, embark_node, land_node,
                                       disembark_pid, final_land_pid,
                                       land_route, sea_total_sec)) {
                out_pick.on_road = false;
                out_pick.edge_u = world::kNoProvince;
                out_pick.edge_v = world::kNoProvince;
                out_pick.world_x = world_->provinces[out_pick.province_id].center_x;
                out_pick.world_y = world_->provinces[out_pick.province_id].center_y;
                out_polyline.push_back({sx, sy});
                for (std::uint16_t lp_id : land_route) {
                    if (lp_id < world_->provinces.size()) {
                        out_polyline.push_back({world_->provinces[lp_id].center_x,
                                                world_->provinces[lp_id].center_y});
                    }
                }
                std::vector<std::uint32_t> sea_path;
                float sea_dist = 0.0f;
                if (embark_node != kInvalidNavalNode && land_node != kInvalidNavalNode &&
                    naval_graph_.find_path_nodes(embark_node, land_node, sea_path, sea_dist)) {
                    for (std::uint32_t nid : sea_path) {
                        if (const NavalNode* nn = naval_graph_.node(nid)) {
                            out_polyline.push_back({nn->x, nn->y});
                        }
                    }
                }
                if (disembark_pid < world_->provinces.size()) {
                    out_polyline.push_back({world_->provinces[disembark_pid].center_x,
                                            world_->provinces[disembark_pid].center_y});
                }
                if (final_land_pid < world_->provinces.size() && final_land_pid != disembark_pid) {
                    out_polyline.push_back({world_->provinces[final_land_pid].center_x,
                                            world_->provinces[final_land_pid].center_y});
                }
                for (std::size_t k = 0; k + 1U < out_polyline.size(); ++k) {
                    out_distance_px += std::hypot(
                        out_polyline[k + 1U].first - out_polyline[k].first,
                        out_polyline[k + 1U].second - out_polyline[k].second);
                }
                out_travel_seconds = sea_total_sec;
                return core::Error::ok();
            }
        }
        return perr;
    }

    out_polyline.push_back({sx, sy});
    std::uint16_t cur_pid = army->location_province;
    for (std::size_t i = 0; i < route.size(); ++i) {
        const std::uint16_t next_pid = route[i];
        const bool is_last = (i + 1U == route.size());
        const bool to_goal_pt = (is_last && out_pick.on_road);
        const auto& ap = world_->provinces[cur_pid];
        const auto& bp = world_->provinces[next_pid];
        const float start_x = out_polyline.back().first;
        const float start_y = out_polyline.back().second;
        const float end_x = to_goal_pt ? out_pick.world_x : bp.center_x;
        const float end_y = to_goal_pt ? out_pick.world_y : bp.center_y;

        float bx = (ap.center_x + bp.center_x) * 0.5f;
        float by = (ap.center_y + bp.center_y) * 0.5f;
        const bool same_prov = (cur_pid == next_pid);
        bool has_bp = !same_prov && land_hop_crossing_point(cur_pid, next_pid, bx, by);
        bool cross_border = has_bp;
        if (i == 0U && has_bp) {
            const float ds1 = point_segment_dist_sq_local(start_x, start_y, ap.center_x, ap.center_y, bx, by);
            const float ds2 = point_segment_dist_sq_local(start_x, start_y, bx, by, bp.center_x, bp.center_y);
            if (ds2 + 1.0f < ds1) {
                cross_border = false;
            }
        }
        if (to_goal_pt && out_pick.province_id == cur_pid) {
            cross_border = false;
        }
        if (same_prov && to_goal_pt && out_pick.edge_u < world_->provinces.size() &&
            out_pick.edge_v < world_->provinces.size()) {
            const std::uint16_t other = (out_pick.edge_u == cur_pid) ? out_pick.edge_v : out_pick.edge_u;
            float ebx = 0.0f, eby = 0.0f;
            if (other < world_->provinces.size() && land_hop_crossing_point(cur_pid, other, ebx, eby)) {
                const auto& ep = world_->provinces[other];
                const float ds_orig = point_segment_dist_sq_local(start_x, start_y, ap.center_x, ap.center_y, ebx, eby);
                const float ds_oth = point_segment_dist_sq_local(start_x, start_y, ebx, eby, ep.center_x, ep.center_y);
                const float de_orig = point_segment_dist_sq_local(end_x, end_y, ap.center_x, ap.center_y, ebx, eby);
                const float de_oth = point_segment_dist_sq_local(end_x, end_y, ebx, eby, ep.center_x, ep.center_y);
                if ((ds_oth + 1.0f < ds_orig && de_orig + 1.0f < de_oth) ||
                    (ds_orig + 1.0f < ds_oth && de_oth + 1.0f < de_orig)) {
                    bx = ebx;
                    by = eby;
                    has_bp = true;
                    cross_border = true;
                }
            }
        }
        if (cross_border) {
            out_polyline.push_back({bx, by});
            const float d1 = std::max(1.0f, std::hypot(bx - start_x, by - start_y));
            const float d2 = std::max(1.0f, std::hypot(end_x - bx, end_y - by));
            out_distance_px += (d1 + d2);
            out_travel_seconds += std::max<std::int64_t>(90, compute_land_subnode_seconds(*army, cur_pid, next_pid, d1)) +
                                  std::max<std::int64_t>(90, compute_land_subnode_seconds(*army, next_pid, cur_pid, d2));
        } else {
            const float d_rem = std::max(1.0f, std::hypot(end_x - start_x, end_y - start_y));
            out_distance_px += d_rem;
            const std::uint16_t other_p = same_prov ? world::kNoProvince : next_pid;
            out_travel_seconds += std::max<std::int64_t>(90, compute_land_subnode_seconds(*army, cur_pid, other_p, d_rem));
        }
        out_polyline.push_back({end_x, end_y});
        cur_pid = next_pid;
    }
    return core::Error::ok();
}

core::Error MilitarySystem::issue_move_order_to_point(
    std::uint32_t army_id,
    float world_x,
    float world_y,
    float max_road_snap_px) noexcept {
    if (world_ == nullptr || sim_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    Army* army = find_army_mut(army_id);
    if (army == nullptr || !army->is_alive()) {
        if (is_army_embarked(army_id)) {
            return core::Error::make(core::ErrorCode::InvalidState,
                                     "Las tropas embarcadas no pueden moverse por tierra");
        }
        return core::Error::make(core::ErrorCode::InvalidArgument, "Ejército no válido");
    }
    if (army->active_battle_id != kInvalidMilitaryId) {
        return core::Error::make(core::ErrorCode::InvalidState, "Use Retirada para salir de un combate activo");
    }
    if (army->amphibious_state == AmphibiousState::PreparingEmbark) {
        return core::Error::make(core::ErrorCode::InvalidState,
                                 "Cancele el embarque antes de mover el ejército");
    }
    if (army->amphibious_state == AmphibiousState::Landing ||
        army->amphibious_state == AmphibiousState::PreparingLanding) {
        return core::Error::make(core::ErrorCode::InvalidState,
                                 "Cancele el desembarco antes de mover la flota");
    }

    const int ix = static_cast<int>(std::lround(world_x));
    const int iy = static_cast<int>(std::lround(world_y));
    const std::uint16_t click_pid = world_->province_at(ix, iy);

    if (army->domain == UnitDomain::Naval) {
        if (click_pid == world::kNoProvince) {
            return issue_naval_move_to_point(army_id, world_x, world_y);
        }
        return issue_move_order(army_id, click_pid);
    }

    if (army->domain == UnitDomain::Air) {
        if (click_pid == world::kNoProvince) {
            return core::Error::make(core::ErrorCode::InvalidArgument, "Seleccione una provincia destino válida");
        }
        return issue_move_order(army_id, click_pid);
    }

    // Dominio terrestre: clic en agua -> embarque automático hacia zona marítima navegable.
    if (click_pid == world::kNoProvince) {
        const std::uint32_t goal_node = naval_graph_.nearest_node_to_water(world_x, world_y, 64.0f);
        if (goal_node == kInvalidNavalNode) {
            return core::Error::make(core::ErrorCode::InvalidState,
                                     "No hay aguas navegables cerca del punto seleccionado");
        }
        std::uint16_t embark_pid = world::kNoProvince;
        std::uint32_t embark_node = kInvalidNavalNode;
        std::vector<std::uint16_t> land_route;
        std::int64_t est_sec = 0;
        if (!plan_auto_embark_to_water(*army, goal_node, embark_pid, embark_node, land_route, est_sec)) {
            ++diagnostics_.invalid_routes_rejected;
            set_status_message("Ruta marítima rechazada: sin costa alcanzable.");
            return core::Error::make(core::ErrorCode::InvalidState,
                                     "Sin costa alcanzable para embarcar hacia ese punto");
        }
        clear_auto_embark_pending(*army);
        army->has_road_goal_pos = false;
        army->road_goal_province = world::kNoProvince;
        army->road_goal_edge_u = world::kNoProvince;
        army->road_goal_edge_v = world::kNoProvince;
        if (embark_pid == army->location_province) {
            return start_auto_embark(*army, embark_pid, embark_node, goal_node,
                                     world::kNoProvince, world::kNoProvince);
        }
        if (army->move_event_id != simulation::kInvalidEventId &&
            army->location_province < world_->provinces.size()) {
            float cx = 0.0f, cy = 0.0f;
            army_world_position(*army, sim_->current_time(), cx, cy);
            const auto& lp = world_->provinces[army->location_province];
            if (std::hypot(cx - lp.center_x, cy - lp.center_y) > 0.05f) {
                army->road_hold_x = cx;
                army->road_hold_y = cy;
                army->has_road_hold_pos = true;
                if (army->route_index < army->route.size() && army->route[army->route_index] != army->location_province) {
                    army->road_edge_u = army->location_province;
                    army->road_edge_v = army->route[army->route_index];
                } else {
                    infer_road_edge_for_point(*army, cx, cy, army->road_edge_u, army->road_edge_v);
                }
            }
        }
        cancel_pending_delay(*army);
        stop_bombardment(army_id);
        cancel_border_and_contact_events(*army);
        if (army->move_event_id != simulation::kInvalidEventId) {
            sim_->cancel_event(army->move_event_id);
            army->move_event_id = simulation::kInvalidEventId;
        }
        army->origin_province = army->location_province;
        army->destination_province = embark_pid;
        army->route = std::move(land_route);
        army->route_index = 0;
        army->sub_nodes.clear();
        army->sub_node_index = 0;
        army->naval_route.clear();
        army->naval_route_index = 0;
        army->garrison_entrench_hours = 0;
        army->auto_embark_pending = true;
        army->auto_embark_dest_province = world::kNoProvince;
        army->auto_embark_final_province = world::kNoProvince;
        army->auto_embark_from_node = embark_node;
        army->auto_embark_to_node = goal_node;
        army->state = OperationalState::InTransit;
        schedule_next_move_hop(*army, sim_->current_time());
        ++diagnostics_.moves_ordered;
        set_status_message("%s marcha hacia %s para embarcar rumbo a aguas abiertas (~%.1f h).",
                           army->name.c_str(),
                           world_->provinces[embark_pid].name.c_str(),
                           static_cast<double>(est_sec) / 3600.0);
        return core::Error::ok();
    }

    RoadPointPick pick;
    std::vector<std::uint16_t> route;
    std::uint16_t final_goal_pid = world::kNoProvince;
    const core::Error perr = plan_road_point_route(
        *army, world_x, world_y, max_road_snap_px, pick, route, final_goal_pid);
    if (!perr.is_ok()) {
        if (pick.province_id < world_->provinces.size() &&
            pick.province_id != army->location_province) {
            return issue_move_order(army_id, pick.province_id);
        }
        return perr;
    }

    if (!pick.on_road && pick.province_id != army->location_province && !army->has_road_hold_pos &&
        army->move_event_id == simulation::kInvalidEventId) {
        return issue_move_order(army_id, pick.province_id);
    }

    // Capturar posición actual si estaba en marcha sobre carretera antes de re-enrutar.
    float cur_x = 0.0f, cur_y = 0.0f;
    army_world_position(*army, sim_->current_time(), cur_x, cur_y);
    if (army->move_event_id != simulation::kInvalidEventId &&
        army->location_province < world_->provinces.size()) {
        const auto& lp = world_->provinces[army->location_province];
        if (std::hypot(cur_x - lp.center_x, cur_y - lp.center_y) > 0.05f) {
            army->road_hold_x = cur_x;
            army->road_hold_y = cur_y;
            army->has_road_hold_pos = true;
            if (army->route_index < army->route.size() && army->route[army->route_index] != army->location_province) {
                army->road_edge_u = army->location_province;
                army->road_edge_v = army->route[army->route_index];
            } else {
                infer_road_edge_for_point(*army, cur_x, cur_y, army->road_edge_u, army->road_edge_v);
            }
        }
    }

    cancel_pending_delay(*army);
    stop_bombardment(army_id);
    cancel_border_and_contact_events(*army);
    if (army->move_event_id != simulation::kInvalidEventId) {
        sim_->cancel_event(army->move_event_id);
        army->move_event_id = simulation::kInvalidEventId;
    }

    clear_auto_embark_pending(*army);
    if (pick.on_road) {
        army->has_road_goal_pos = true;
        army->road_goal_x = pick.world_x;
        army->road_goal_y = pick.world_y;
        army->road_goal_province = final_goal_pid;
        army->road_goal_edge_u = pick.edge_u;
        army->road_goal_edge_v = pick.edge_v;
    } else {
        army->has_road_goal_pos = false;
        army->road_goal_province = world::kNoProvince;
        army->road_goal_edge_u = world::kNoProvince;
        army->road_goal_edge_v = world::kNoProvince;
    }
    army->origin_province = army->location_province;
    army->destination_province = final_goal_pid;
    army->route = std::move(route);
    army->route_index = 0;
    army->sub_nodes.clear();
    army->sub_node_index = 0;
    army->naval_route.clear();
    army->naval_route_index = 0;
    army->garrison_entrench_hours = 0;
    army->state = OperationalState::InTransit;
    schedule_next_move_hop(*army, sim_->current_time());
    ++diagnostics_.moves_ordered;
    const std::int64_t rem_sec = remaining_route_seconds(army_id, sim_->current_time());
    if (pick.on_road && pick.edge_u < world_->provinces.size() && pick.edge_v < world_->provinces.size()) {
        set_status_message("%s hacia tramo %s <-> %s (%d%%, ETA ~%.1f h).",
                           army->name.c_str(),
                           world_->provinces[pick.edge_u].name.c_str(),
                           world_->provinces[pick.edge_v].name.c_str(),
                           pick.edge_progress_pct,
                           static_cast<double>(rem_sec) / 3600.0);
    } else {
        set_status_message("%s hacia %s (ETA ~%.1f h).",
                           army->name.c_str(),
                           world_->provinces[final_goal_pid].name.c_str(),
                           static_cast<double>(rem_sec) / 3600.0);
    }
    return core::Error::ok();
}

core::Error MilitarySystem::change_move_destination(
    std::uint32_t army_id,
    std::uint16_t new_destination_province) noexcept {
    return issue_move_order(army_id, new_destination_province);
}

bool MilitarySystem::cancel_move_order(std::uint32_t army_id) noexcept {
    Army* army = find_army_mut(army_id);
    if (army == nullptr) {
        return false;
    }
    const bool cancelled_delay = cancel_pending_delay(*army);
    const bool had_active_move =
        !army->route.empty() || !army->naval_route.empty() || !army->sub_nodes.empty() ||
        army->move_event_id != simulation::kInvalidEventId ||
        army->border_event_id != simulation::kInvalidEventId ||
        army->contact_event_id != simulation::kInvalidEventId;
    if (!had_active_move) {
        return cancelled_delay;
    }
    if (sim_ != nullptr && army->domain == UnitDomain::Land &&
        army->move_event_id != simulation::kInvalidEventId &&
        world_ != nullptr && army->location_province < world_->provinces.size()) {
        float cx = 0.0f, cy = 0.0f;
        army_world_position(*army, sim_->current_time(), cx, cy);
        const auto& lp = world_->provinces[army->location_province];
        if (std::hypot(cx - lp.center_x, cy - lp.center_y) > 0.05f) {
            army->road_hold_x = cx;
            army->road_hold_y = cy;
            army->has_road_hold_pos = true;
            if (army->route_index < army->route.size() && army->route[army->route_index] != army->location_province) {
                army->road_edge_u = army->location_province;
                army->road_edge_v = army->route[army->route_index];
            } else {
                infer_road_edge_for_point(*army, cx, cy, army->road_edge_u, army->road_edge_v);
            }
        }
    }
    const bool had_move_event = (army->move_event_id != simulation::kInvalidEventId);
    float naval_cx = army->nav_x;
    float naval_cy = army->nav_y;
    if (sim_ != nullptr && army->domain == UnitDomain::Naval && had_move_event) {
        army_world_position(*army, sim_->current_time(), naval_cx, naval_cy);
    }
    if (army->move_event_id != simulation::kInvalidEventId && sim_ != nullptr) {
        sim_->cancel_event(army->move_event_id);
        army->move_event_id = simulation::kInvalidEventId;
    }
    cancel_border_and_contact_events(*army);
    if (army->domain == UnitDomain::Naval) {
        if (sim_ != nullptr && had_move_event) {
            const float cx = naval_cx;
            const float cy = naval_cy;
            std::uint32_t eu = kInvalidNavalNode;
            std::uint32_t ev = kInvalidNavalNode;
            if (army->naval_route_index + 1U < army->naval_route.size()) {
                eu = army->naval_route[army->naval_route_index];
                ev = army->naval_route[army->naval_route_index + 1U];
            }
            const NavalNode* nu = (eu != kInvalidNavalNode) ? naval_graph_.node(eu) : nullptr;
            const NavalNode* nv = (ev != kInvalidNavalNode) ? naval_graph_.node(ev) : nullptr;
            if (nu != nullptr && std::hypot(cx - nu->x, cy - nu->y) <= 0.05f) {
                army->naval_node_id = eu;
                army->nav_x = nu->x;
                army->nav_y = nu->y;
                army->location_province = nu->province_id;
                army->has_naval_hold_pos = false;
                army->naval_edge_u = kInvalidNavalNode;
                army->naval_edge_v = kInvalidNavalNode;
            } else if (nv != nullptr && std::hypot(cx - nv->x, cy - nv->y) <= 0.05f) {
                army->naval_node_id = ev;
                army->nav_x = nv->x;
                army->nav_y = nv->y;
                army->location_province = nv->province_id;
                army->has_naval_hold_pos = false;
                army->naval_edge_u = kInvalidNavalNode;
                army->naval_edge_v = kInvalidNavalNode;
            } else {
                army->nav_x = cx;
                army->nav_y = cy;
                army->has_naval_hold_pos = (eu != kInvalidNavalNode && ev != kInvalidNavalNode);
                army->naval_edge_u = eu;
                army->naval_edge_v = ev;
                army->location_province = world::kNoProvince;
                if (nu != nullptr && nv != nullptr) {
                    const float du = std::hypot(cx - nu->x, cy - nu->y);
                    const float dv = std::hypot(cx - nv->x, cy - nv->y);
                    army->naval_node_id = (du <= dv) ? eu : ev;
                }
            }
            army->hop_start_x = army->nav_x;
            army->hop_start_y = army->nav_y;
            army->hop_end_x = army->nav_x;
            army->hop_end_y = army->nav_y;
        } else if (!army->has_naval_hold_pos) {
            const NavalNode* n = naval_graph_.node(army->naval_node_id);
            if (n != nullptr) {
                army->nav_x = n->x;
                army->nav_y = n->y;
                army->hop_start_x = n->x;
                army->hop_start_y = n->y;
                army->hop_end_x = n->x;
                army->hop_end_y = n->y;
            }
        }
        army->has_naval_goal_pos = false;
        army->naval_goal_edge_u = kInvalidNavalNode;
        army->naval_goal_edge_v = kInvalidNavalNode;
        army->naval_route.clear();
        army->naval_route_index = 0;
    }
    ++army->move_token;
    stop_forced_march_internal(*army);
    army->route.clear();
    army->route_index = 0;
    army->sub_nodes.clear();
    army->sub_node_index = 0;
    army->has_border_cross = false;
    army->has_road_goal_pos = false;
    army->road_goal_province = world::kNoProvince;
    army->road_goal_edge_u = world::kNoProvince;
    army->road_goal_edge_v = world::kNoProvince;
    clear_auto_embark_pending(*army);
    army->attack_move = false;
    army->destination_province = world::kNoProvince;
    if (army->state == OperationalState::InTransit) {
        army->state = OperationalState::Active;
    }
    if (army->has_road_hold_pos && army->domain == UnitDomain::Land && sim_ != nullptr) {
        const simulation::WorldTime now = sim_->current_time();
        for (Army& other : armies_) {
            if (other.id != army->id && other.is_alive() && other.domain == UnitDomain::Land &&
                other.move_event_id != simulation::kInvalidEventId &&
                are_nations_hostile(army->owner_nation, other.owner_nation)) {
                schedule_road_contact_checks(other, now);
            }
        }
    }
    ++diagnostics_.moves_cancelled;
    set_status_message("Movimiento cancelado para %s.", army->name.c_str());
    return true;
}

void MilitarySystem::cancel_invalid_neutral_transits_to(
    std::uint16_t province_id,
    std::uint8_t new_owner) noexcept {
    if (world_ == nullptr || province_id >= world_->provinces.size() || new_owner >= world_->nations.size()) {
        return;
    }
    std::vector<std::uint32_t> to_cancel;
    for (const Army& a : armies_) {
        if (!a.is_alive() || a.domain != UnitDomain::Land || a.owner_nation == new_owner) {
            continue;
        }
        if (a.state != OperationalState::InTransit &&
            a.move_event_id == simulation::kInvalidEventId &&
            a.delay_event_id == simulation::kInvalidEventId) {
            continue;
        }
        if (are_nations_hostile(a.owner_nation, new_owner) || can_nation_transit(a.owner_nation, new_owner)) {
            continue;
        }
        bool hits_prov = (a.destination_province == province_id) ||
                         (a.delayed_destination_province == province_id) ||
                         (a.auto_embark_pending &&
                          (a.auto_embark_dest_province == province_id ||
                           a.auto_embark_final_province == province_id));
        if (!hits_prov) {
            for (std::size_t ri = a.route_index; ri < a.route.size(); ++ri) {
                if (a.route[ri] == province_id) {
                    hits_prov = true;
                    break;
                }
            }
        }
        if (!hits_prov) {
            for (const std::uint16_t wp_id : a.waypoints) {
                if (wp_id == province_id) {
                    hits_prov = true;
                    break;
                }
            }
        }
        if (hits_prov) {
            to_cancel.push_back(a.id);
        }
    }
    for (const std::uint32_t aid : to_cancel) {
        (void)cancel_move_order(aid);
    }
}

bool MilitarySystem::cancel_all_orders(std::uint32_t army_id) noexcept {
    Army* army = find_army_mut(army_id);
    if (army == nullptr || !army->is_alive()) {
        return false;
    }
    bool any = false;
    any = cancel_pending_delay(*army) || any;
    any = stop_bombardment(army_id) || any;
    any = cancel_move_order(army_id) || any;
    if (!army->waypoints.empty() || !army->naval_waypoints.empty()) {
        army->waypoints.clear();
        army->naval_waypoints.clear();
        any = true;
    }
    any = cancel_air_mission(army_id) || any;
    any = cancel_amphibious_operation(army_id) || any;
    if (army->forced_march) {
        stop_forced_march_internal(*army);
        any = true;
    }
    army->attack_move = false;
    if (army->active_battle_id == kInvalidMilitaryId && army->state == OperationalState::InTransit) {
        army->state = OperationalState::Active;
    }
    if (any) {
        set_status_message("Órdenes canceladas para %s.", army->name.c_str());
    }
    return any;
}

core::Error MilitarySystem::set_combat_posture(std::uint32_t army_id, CombatPosture posture) noexcept {
    Army* army = find_army_mut(army_id);
    if (army == nullptr || !army->is_alive()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Ejército inválido");
    }
    army->posture = posture;
    if (posture == CombatPosture::Passive) {
        army->attack_move = false;
    }
    set_status_message("%s en postura %s.", army->name.c_str(), combat_posture_es(posture));
    return core::Error::ok();
}

core::Error MilitarySystem::set_garrison_mode(
    std::uint32_t army_id,
    bool enabled,
    std::uint16_t assigned_province) noexcept {
    Army* army = find_army_mut(army_id);
    if (army == nullptr || !army->is_alive()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Ejército inválido");
    }
    if (army->domain == UnitDomain::Naval) {
        return core::Error::make(core::ErrorCode::InvalidState, "Las flotas no pueden asignarse como guarnición terrestre");
    }
    if (!enabled) {
        army->garrison_mode = false;
        army->garrison_province = world::kNoProvince;
        army->garrison_entrench_hours = 0;
        set_status_message("%s liberado de guarnición.", army->name.c_str());
        return core::Error::ok();
    }
    const std::uint16_t target_pid = (assigned_province != world::kNoProvince)
                                         ? assigned_province
                                         : army->location_province;
    if (world_ == nullptr || target_pid >= world_->provinces.size()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Provincia de guarnición inválida");
    }
    if (world_->provinces[target_pid].nation_id != army->owner_nation) {
        return core::Error::make(core::ErrorCode::InvalidState, "Solo se puede guarnecer una provincia propia");
    }
    army->garrison_mode = true;
    army->garrison_province = target_pid;
    army->posture = CombatPosture::Defensive;
    army->attack_move = false;
    if (army->location_province != target_pid) {
        army->garrison_entrench_hours = 0;
        issue_move_order(army_id, target_pid);
    }
    ++diagnostics_.garrison_assignments;
    set_status_message("%s asignado como guarnición de %s.",
                       army->name.c_str(),
                       world_->provinces[target_pid].name.c_str());
    return core::Error::ok();
}

core::Error MilitarySystem::rename_army(std::uint32_t army_id, const char* new_name) noexcept {
    Army* army = find_army_mut(army_id);
    if (army == nullptr || !army->is_alive()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Ejército inválido");
    }
    if (new_name == nullptr || new_name[0] == '\0') {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Nombre de ejército vacío");
    }
    army->name = std::string(new_name).substr(0, 48U);
    ++diagnostics_.units_reorganized;
    set_status_message("Ejército renombrado a %s.", army->name.c_str());
    return core::Error::ok();
}

core::Error MilitarySystem::reassign_army_base(std::uint32_t army_id, std::uint16_t base_province) noexcept {
    Army* army = find_army_mut(army_id);
    if (army == nullptr || !army->is_alive() || world_ == nullptr) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Ejército inválido");
    }
    if (base_province >= world_->provinces.size() ||
        world_->provinces[base_province].nation_id != army->owner_nation) {
        return core::Error::make(core::ErrorCode::InvalidState, "La base debe ser una provincia propia");
    }
    if (army->domain == UnitDomain::Air) {
        if (airbase_fn_ != nullptr && !airbase_fn_(airbase_ctx_, base_province)) {
            return core::Error::make(core::ErrorCode::InvalidState, "La provincia destino no dispone de aeródromo operativo");
        }
        army->home_airbase_province = base_province;
        ++diagnostics_.units_reorganized;
        set_status_message("Base aérea de %s reasignada a %s.",
                           army->name.c_str(),
                           world_->provinces[base_province].name.c_str());
        return core::Error::ok();
    }
    if (army->domain == UnitDomain::Land) {
        army->garrison_province = base_province;
        ++diagnostics_.units_reorganized;
        return issue_move_order(army_id, base_province);
    }
    ++diagnostics_.units_reorganized;
    return issue_move_order(army_id, base_province);
}

core::Error MilitarySystem::transfer_units_between_armies(
    std::uint32_t source_army_id,
    std::uint32_t target_army_id,
    UnitType type,
    std::int32_t quantity) noexcept {
    if (source_army_id == target_army_id || quantity <= 0) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Parámetros de transferencia inválidos");
    }
    Army* src = find_army_mut(source_army_id);
    Army* dst = find_army_mut(target_army_id);
    if (src == nullptr || dst == nullptr || !src->is_alive() || dst->state == OperationalState::Destroyed) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Ejército origen o destino inválido");
    }
    if (src->owner_nation != dst->owner_nation || src->domain != dst->domain) {
        return core::Error::make(core::ErrorCode::InvalidState, "Ambos ejércitos deben ser de la misma nación y dominio");
    }
    if (src->domain == UnitDomain::Naval) {
        const bool same_sea = (src->naval_node_id != kInvalidNavalNode && src->naval_node_id == dst->naval_node_id);
        const bool same_port = (src->location_province != world::kNoProvince &&
                                src->location_province == dst->location_province);
        if (!same_sea && !same_port) {
            return core::Error::make(core::ErrorCode::InvalidState, "Ambas flotas deben estar en la misma ubicación");
        }
    } else if (src->location_province != dst->location_province) {
        return core::Error::make(core::ErrorCode::InvalidState, "Ambos ejércitos deben estar en la misma provincia");
    }
    if (src->active_battle_id != kInvalidMilitaryId || dst->active_battle_id != kInvalidMilitaryId) {
        return core::Error::make(core::ErrorCode::InvalidState, "No se pueden transferir unidades durante un combate");
    }
    const auto is_mid_transit = [](const Army& a) noexcept -> bool {
        return a.state == OperationalState::InTransit ||
               a.state == OperationalState::Retreating ||
               a.move_event_id != simulation::kInvalidEventId ||
               a.has_road_hold_pos;
    };
    const bool src_moving = is_mid_transit(*src);
    const bool dst_moving = is_mid_transit(*dst);
    if (src_moving != dst_moving) {
        return core::Error::make(core::ErrorCode::InvalidState,
                                 "No se pueden transferir unidades entre una fuerza estacionada y otra en tránsito");
    }
    if (src_moving && dst_moving && sim_ != nullptr) {
        float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
        army_world_position(*src, sim_->current_time(), x0, y0);
        army_world_position(*dst, sim_->current_time(), x1, y1);
        const float d2 = (x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0);
        if (d2 > 18.0f * 18.0f) {
            return core::Error::make(core::ErrorCode::InvalidState,
                                     "Las unidades en tránsito están demasiado separadas para transferir");
        }
    }
    auto it = std::find_if(src->units.begin(), src->units.end(), [&](const UnitGroup& g) {
        return g.type == type && g.quantity >= quantity;
    });
    if (it == src->units.end()) {
        return core::Error::make(core::ErrorCode::InvalidState, "Unidades insuficientes en el ejército origen");
    }

    const std::int32_t moved_hp = std::max<std::int32_t>(
        1, (it->hp_total * quantity) / std::max<std::int32_t>(1, it->quantity));
    const std::int32_t moved_exp = it->experience;
    it->quantity -= quantity;
    it->hp_total = std::max<std::int32_t>(0, it->hp_total - moved_hp);
    if (it->quantity <= 0) {
        src->units.erase(it);
    }

    auto dst_it = std::find_if(dst->units.begin(), dst->units.end(), [&](const UnitGroup& g) {
        return g.type == type;
    });
    if (dst_it != dst->units.end()) {
        const std::int32_t total_q = dst_it->quantity + quantity;
        dst_it->experience = (dst_it->experience * dst_it->quantity + moved_exp * quantity) /
                             std::max<std::int32_t>(1, total_q);
        dst_it->quantity = total_q;
        dst_it->hp_total += moved_hp;
    } else {
        UnitGroup g = {};
        g.unit_id = next_unit_id_++;
        g.owner_nation = dst->owner_nation;
        g.type = type;
        g.quantity = quantity;
        g.hp_total = moved_hp;
        g.experience = moved_exp;
        g.state = OperationalState::Active;
        dst->units.push_back(g);
    }

    if (src->total_quantity() <= 0 && !src->is_carrying_troops()) {
        cancel_pending_delay(*src);
        stop_bombardment(src->id);
        cancel_move_order(src->id);
        src->state = OperationalState::Destroyed;
    } else if (sim_ != nullptr) {
        rescale_active_hop(*src, sim_->current_time());
    }
    if (sim_ != nullptr) {
        rescale_active_hop(*dst, sim_->current_time());
    }
    ++diagnostics_.units_reorganized;
    set_status_message("Transferidas %d %s hacia %s.",
                       quantity, unit_def(config_, type).name_es, dst->name.c_str());
    return core::Error::ok();
}

core::Error MilitarySystem::issue_attack_move_order(
    std::uint32_t army_id,
    std::uint16_t destination_province) noexcept {
    Army* army = find_army_mut(army_id);
    if (army == nullptr || !army->is_alive()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Ejército inválido");
    }
    const core::Error err = issue_move_order(army_id, destination_province);
    if (!err.is_ok()) {
        return err;
    }
    army->attack_move = true;
    army->posture = CombatPosture::Offensive;
    set_status_message("%s en movimiento con ataque hacia %s.",
                       army->name.c_str(),
                       (destination_province < world_->provinces.size())
                           ? world_->provinces[destination_province].name.c_str()
                           : "destino");
    return core::Error::ok();
}

bool MilitarySystem::cancel_pending_delay(Army& army) noexcept {
    bool had = false;
    if (army.delay_event_id != simulation::kInvalidEventId) {
        if (sim_ != nullptr) {
            sim_->cancel_event(army.delay_event_id);
        }
        army.delay_event_id = simulation::kInvalidEventId;
        had = true;
    }
    if (army.delayed_destination_province != world::kNoProvince || army.delay_until_time != 0) {
        had = true;
    }
    army.delay_until_time = 0;
    army.delayed_destination_province = world::kNoProvince;
    army.delayed_attack_move = false;
    ++army.delay_token;
    return had;
}

core::Error MilitarySystem::issue_delayed_move_order(
    std::uint32_t army_id,
    std::uint16_t destination_province,
    std::int64_t delay_seconds,
    bool attack_move) noexcept {
    if (world_ == nullptr || sim_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    if (delay_seconds <= 0) {
        return attack_move
                   ? issue_attack_move_order(army_id, destination_province)
                   : issue_move_order(army_id, destination_province);
    }
    Army* army = find_army_mut(army_id);
    if (army == nullptr || !army->is_alive()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Ejército inválido");
    }
    if (army->active_battle_id != kInvalidMilitaryId) {
        return core::Error::make(core::ErrorCode::InvalidState, "No se puede programar Delay durante combate");
    }
    std::vector<std::uint16_t> route_chk;
    float d_chk = 0.0f;
    std::int64_t s_chk = 0;
    const core::Error rerr = find_route(army_id, destination_province, route_chk, d_chk, s_chk);
    if (!rerr.is_ok()) {
        return rerr;
    }

    cancel_move_order(army_id);
    stop_bombardment(army_id);
    const simulation::WorldTime now = sim_->current_time();
    ++army->delay_token;
    army->delayed_destination_province = destination_province;
    army->delayed_attack_move = attack_move;
    army->delay_until_time = now + delay_seconds;
    army->delay_event_id = sim_->schedule_in(
        delay_seconds,
        kMilitaryDelayStartEvent,
        kMilitarySubsystemId,
        19,
        static_cast<std::uint64_t>(army->id),
        army->delay_token,
        "Salida diferida (Delay)");
    ++diagnostics_.delays_scheduled;
    set_status_message("%s esperará %.1f h antes de partir hacia %s.",
                       army->name.c_str(),
                       static_cast<double>(delay_seconds) / 3600.0,
                       world_->provinces[destination_province].name.c_str());
    return core::Error::ok();
}

core::Error MilitarySystem::set_move_delay(
    std::uint32_t army_id,
    std::int64_t delay_seconds) noexcept {
    if (world_ == nullptr || sim_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    Army* army = find_army_mut(army_id);
    if (army == nullptr || !army->is_alive()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Ejército inválido");
    }
    std::uint16_t target_pid = world::kNoProvince;
    bool atk_mv = false;
    if (army->delayed_destination_province != world::kNoProvince) {
        target_pid = army->delayed_destination_province;
        atk_mv = army->delayed_attack_move;
    } else if (army->destination_province != world::kNoProvince) {
        target_pid = army->destination_province;
        atk_mv = army->attack_move;
    } else {
        return core::Error::make(core::ErrorCode::InvalidState,
                                 "Asigne primero un destino antes de aplicar Delay");
    }
    return issue_delayed_move_order(army_id, target_pid, delay_seconds, atk_mv);
}

core::Error MilitarySystem::synchronize_armies_arrival(
    const std::vector<std::uint32_t>& army_ids,
    std::uint16_t destination_province,
    bool attack_move) noexcept {
    if (world_ == nullptr || sim_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    if (destination_province >= world_->provinces.size()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Provincia destino inválida");
    }
    struct SyncEntry {
        std::uint32_t id = kInvalidMilitaryId;
        std::int64_t eta_sec = 0;
    };
    std::vector<SyncEntry> entries;
    entries.reserve(army_ids.size());
    std::uint8_t common_nation = world::kNoNation;
    std::int64_t max_eta = 0;

    for (const std::uint32_t aid : army_ids) {
        const Army* a = find_army(aid);
        if (a == nullptr || !a->is_alive() || a->active_battle_id != kInvalidMilitaryId) {
            continue;
        }
        if (common_nation == world::kNoNation) {
            common_nation = a->owner_nation;
        } else if (a->owner_nation != common_nation) {
            continue;
        }
        std::vector<std::uint16_t> route;
        float dist = 0.0f;
        std::int64_t secs = 0;
        if (find_route(aid, destination_province, route, dist, secs).is_ok() && secs > 0) {
            entries.push_back(SyncEntry{aid, secs});
            max_eta = std::max(max_eta, secs);
        }
    }
    if (entries.size() < 2U) {
        return core::Error::make(core::ErrorCode::InvalidState,
                                 "Se requieren al menos 2 ejércitos con ruta válida para sincronizar");
    }

    for (const SyncEntry& e : entries) {
        const std::int64_t delay_s = std::max<std::int64_t>(0, max_eta - e.eta_sec);
        if (delay_s < 60) {
            const core::Error err = attack_move
                                        ? issue_attack_move_order(e.id, destination_province)
                                        : issue_move_order(e.id, destination_province);
            if (!err.is_ok()) return err;
        } else {
            const core::Error err = issue_delayed_move_order(
                e.id, destination_province, delay_s, attack_move);
            if (!err.is_ok()) return err;
        }
    }
    ++diagnostics_.synchronizations_ordered;
    set_status_message("%zu ejércitos sincronizados sobre %s (llegada en ~%.1f h).",
                       entries.size(),
                       world_->provinces[destination_province].name.c_str(),
                       static_cast<double>(max_eta) / 3600.0);
    return core::Error::ok();
}

void MilitarySystem::handle_delay_start(
    const simulation::SimulationEvent& ev,
    simulation::WorldTime /*now*/) {
    const std::uint32_t army_id = static_cast<std::uint32_t>(ev.payload_a);
    const std::int64_t tok = ev.payload_b;
    Army* army = find_army_mut(army_id);
    if (army == nullptr || !army->is_alive() || army->delay_token != tok) {
        return;
    }
    const std::uint16_t dest = army->delayed_destination_province;
    const bool atk_mv = army->delayed_attack_move;
    army->delay_event_id = simulation::kInvalidEventId;
    army->delay_until_time = 0;
    army->delayed_destination_province = world::kNoProvince;
    army->delayed_attack_move = false;
    if (dest == world::kNoProvince || army->active_battle_id != kInvalidMilitaryId ||
        army->state == OperationalState::Retreating) {
        return;
    }
    if (atk_mv) {
        (void)issue_attack_move_order(army->id, dest);
    } else {
        (void)issue_move_order(army->id, dest);
    }
}

core::Error MilitarySystem::append_waypoint(std::uint32_t army_id, std::uint16_t province_id) noexcept {
    Army* army = find_army_mut(army_id);
    if (army == nullptr || !army->is_alive() || world_ == nullptr) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Ejército inválido");
    }
    if (province_id >= world_->provinces.size()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Provincia waypoint inválida");
    }
    if (army->waypoints.size() >= 16U) {
        return core::Error::make(core::ErrorCode::BudgetExceeded, "Límite de waypoints alcanzado (16)");
    }
    if (army->route.empty() && army->naval_route.empty() && army->active_battle_id == kInvalidMilitaryId) {
        return issue_move_order(army_id, province_id);
    }
    army->waypoints.push_back(province_id);
    ++diagnostics_.waypoints_chained;
    set_status_message("Waypoint %s añadido (%zu en cola).",
                       world_->provinces[province_id].name.c_str(),
                       army->waypoints.size());
    return core::Error::ok();
}

bool MilitarySystem::clear_waypoints(std::uint32_t army_id) noexcept {
    Army* army = find_army_mut(army_id);
    if (army == nullptr || (army->waypoints.empty() && army->naval_waypoints.empty())) {
        return false;
    }
    army->waypoints.clear();
    army->naval_waypoints.clear();
    return true;
}

core::Error MilitarySystem::issue_waypoint_route(
    std::uint32_t army_id,
    const std::vector<std::uint16_t>& waypoints,
    bool attack_move) noexcept {
    if (waypoints.empty()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "La lista de waypoints está vacía");
    }
    Army* army = find_army_mut(army_id);
    if (army == nullptr || !army->is_alive()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Ejército inválido");
    }
    army->waypoints.clear();
    const core::Error first_err = attack_move
                                      ? issue_attack_move_order(army_id, waypoints.front())
                                      : issue_move_order(army_id, waypoints.front());
    if (!first_err.is_ok()) {
        return first_err;
    }
    for (std::size_t i = 1U; i < waypoints.size() && i <= 16U; ++i) {
        army->waypoints.push_back(waypoints[i]);
        ++diagnostics_.waypoints_chained;
    }
    army->attack_move = attack_move;
    return core::Error::ok();
}

core::Error MilitarySystem::append_naval_waypoint(std::uint32_t army_id, std::uint32_t node_id) noexcept {
    Army* army = find_army_mut(army_id);
    if (army == nullptr || !army->is_alive() || army->domain != UnitDomain::Naval) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Flota naval inválida");
    }
    if (naval_graph_.node(node_id) == nullptr) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Nodo marítimo waypoint inválido");
    }
    if (army->naval_waypoints.size() >= 16U) {
        return core::Error::make(core::ErrorCode::BudgetExceeded, "Límite de waypoints navales alcanzado");
    }
    if (army->naval_route.empty() && army->active_battle_id == kInvalidMilitaryId) {
        return issue_naval_move_to_node(army_id, node_id);
    }
    army->naval_waypoints.push_back(node_id);
    ++diagnostics_.waypoints_chained;
    return core::Error::ok();
}

bool MilitarySystem::is_province_in_air_range(
    std::uint32_t army_id,
    std::uint16_t target_province) const noexcept {
    const Army* army = find_army(army_id);
    if (army == nullptr || !army->is_alive() || army->domain != UnitDomain::Air ||
        world_ == nullptr || target_province >= world_->provinces.size()) {
        return false;
    }
    const std::uint16_t base_pid = (army->home_airbase_province < world_->provinces.size())
                                       ? army->home_airbase_province
                                       : army->location_province;
    if (geo_scale_.is_bound_to_projection()) {
        if (is_observation_balloon_only(*army)) {
            return province_dist_km(base_pid, target_province) <= static_cast<double>(unit_view_range_km(UnitType::ObservationBalloon));
        }
        float min_air_km = std::numeric_limits<float>::max();
        bool has_bomber = false;
        for (const UnitGroup& g : army->units) {
            if (g.quantity > 0 && g.hp_total > 0) {
                if (g.type == UnitType::Bomber) has_bomber = true;
                const float r = air_operational_range_km(g.type);
                if (r > 0.0f && r < min_air_km) {
                    min_air_km = r;
                }
            }
        }
        double max_km = (min_air_km == std::numeric_limits<float>::max()) ? 250.0 : static_cast<double>(min_air_km);
        if (world_->provinces.size() > 40U) {
            // Margen operativo en mapas continentales para cruzar el Canal de la Mancha (Normandía/Flandes/Irlanda -> Inglaterra).
            max_km *= has_bomber ? 1.5 : 1.4;
        }
        return province_dist_km(base_pid, target_province) <= max_km;
    }
    const float max_dist = is_observation_balloon_only(*army)
                               ? 110.0f
                               : static_cast<float>(config_.air_resupply_range_px);
    return province_dist_px(*world_, base_pid, target_province) <= max_dist;
}

core::Error MilitarySystem::issue_air_patrol_order(
    std::uint32_t army_id,
    std::uint16_t target_province,
    std::int32_t radius_px) noexcept {
    Army* army = find_army_mut(army_id);
    if (army == nullptr || !army->is_alive() || army->domain != UnitDomain::Air || world_ == nullptr) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Se requiere un escuadrón aéreo");
    }
    if (target_province >= world_->provinces.size()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Provincia objetivo inválida");
    }
    if (is_observation_balloon_only(*army) && target_province != army->location_province &&
        !is_province_in_air_range(army_id, target_province)) {
        return core::Error::make(core::ErrorCode::InvalidState, "El globo cautivo no puede patrullar a larga distancia");
    }
    if (!is_province_in_air_range(army_id, target_province)) {
        return core::Error::make(core::ErrorCode::InvalidState, "Objetivo fuera del rango de autonomía aérea");
    }
    if (army->air_autonomy_pct <= config_.air_rtb_threshold_pct) {
        return core::Error::make(core::ErrorCode::InvalidState, "Autonomía aérea insuficiente: requiere reabastecimiento");
    }
    army->air_mission = AirMission::Patrol;
    army->air_mission_province = target_province;
    army->patrol_radius_px = clamp_i32(radius_px, 40, config_.air_resupply_range_px);
    if (target_province != army->location_province) {
        issue_move_order(army_id, target_province);
    }
    set_status_message("%s en patrulla aérea sobre %s.",
                       army->name.c_str(),
                       world_->provinces[target_province].name.c_str());
    return core::Error::ok();
}

core::Error MilitarySystem::issue_air_intercept_order(
    std::uint32_t army_id,
    std::uint16_t target_province) noexcept {
    Army* army = find_army_mut(army_id);
    if (army == nullptr || !army->is_alive() || army->domain != UnitDomain::Air || world_ == nullptr) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Se requiere un escuadrón aéreo");
    }
    if (is_observation_balloon_only(*army)) {
        return core::Error::make(core::ErrorCode::InvalidState, "Un globo de observación no puede interceptar");
    }
    bool has_fighter = false;
    for (const UnitGroup& g : army->units) {
        if (g.quantity > 0 && g.type == UnitType::Fighter) {
            has_fighter = true;
            break;
        }
    }
    if (!has_fighter) {
        return core::Error::make(core::ErrorCode::InvalidState, "Solo los cazas pueden ejecutar intercepción aérea");
    }
    if (target_province >= world_->provinces.size() || !is_province_in_air_range(army_id, target_province)) {
        return core::Error::make(core::ErrorCode::InvalidState, "Zona de intercepción fuera de autonomía aérea");
    }
    if (army->air_autonomy_pct <= config_.air_rtb_threshold_pct) {
        return core::Error::make(core::ErrorCode::InvalidState, "Autonomía aérea baja: reabastézcase en base");
    }
    army->air_mission = AirMission::Intercept;
    army->air_mission_province = target_province;
    army->patrol_radius_px = clamp_i32(config_.air_resupply_range_px / 2, 80, 220);
    set_status_message("%s asignado a intercepción sobre %s.",
                       army->name.c_str(),
                       world_->provinces[target_province].name.c_str());
    return core::Error::ok();
}

bool MilitarySystem::cancel_air_mission(std::uint32_t army_id) noexcept {
    Army* army = find_army_mut(army_id);
    if (army == nullptr || army->air_mission == AirMission::None) {
        return false;
    }
    army->air_mission = AirMission::None;
    army->air_mission_province = world::kNoProvince;
    return true;
}

bool MilitarySystem::chain_next_waypoint_if_any(Army& army, simulation::WorldTime now) noexcept {
    if (army.domain == UnitDomain::Naval) {
        while (!army.naval_waypoints.empty()) {
            const std::uint32_t next_node = army.naval_waypoints.front();
            army.naval_waypoints.erase(army.naval_waypoints.begin());
            if (next_node == army.naval_node_id || naval_graph_.node(next_node) == nullptr) {
                continue;
            }
            const bool keep_atk = army.attack_move;
            if (issue_naval_move_to_node(army.id, next_node).is_ok()) {
                army.attack_move = keep_atk;
                return true;
            }
        }
        return false;
    }
    while (!army.waypoints.empty()) {
        const std::uint16_t next_pid = army.waypoints.front();
        army.waypoints.erase(army.waypoints.begin());
        if (next_pid == army.location_province || world_ == nullptr || next_pid >= world_->provinces.size()) {
            continue;
        }
        const bool keep_atk = army.attack_move;
        if (issue_move_order(army.id, next_pid).is_ok()) {
            army.attack_move = keep_atk;
            (void)now;
            return true;
        }
    }
    return false;
}

void MilitarySystem::stop_forced_march_internal(Army& army) noexcept {
    if (army.forced_march_event_id != simulation::kInvalidEventId && sim_ != nullptr) {
        sim_->cancel_event(army.forced_march_event_id);
        army.forced_march_event_id = simulation::kInvalidEventId;
    }
    ++army.forced_march_token;
    army.forced_march = false;
}

void MilitarySystem::rescale_active_land_hop(Army& army, simulation::WorldTime now) {
    rescale_active_hop(army, now);
}

void MilitarySystem::rescale_active_hop(Army& army, simulation::WorldTime now) {
    if (sim_ == nullptr || army.move_event_id == simulation::kInvalidEventId) {
        return;
    }
    if (army.domain == UnitDomain::Naval) {
        if (army.naval_route.empty() || army.naval_route_index + 1U >= army.naval_route.size()) {
            return;
        }
        const float dist = std::hypot(army.hop_end_x - army.hop_start_x, army.hop_end_y - army.hop_start_y);
        if (dist <= 0.1f) {
            return;
        }
        const double span = static_cast<double>(std::max<std::int64_t>(1, army.move_eta_time - army.move_start_time));
        const double frac = std::max(0.0, std::min(0.99, static_cast<double>(now - army.move_start_time) / span));
        const double rem_frac = std::max(0.01, 1.0 - frac);
        const bool port_boost = naval_edge_has_port_boost(
            naval_graph_, *this, army,
            army.naval_route[army.naval_route_index],
            army.naval_route[army.naval_route_index + 1U]);
        const double dist_km = geo_scale_.is_bound_to_projection()
            ? geo_scale_.distance_km_map(army.hop_start_x, army.hop_start_y, army.hop_end_x, army.hop_end_y)
            : -1.0;
        const std::int64_t full_hop = compute_naval_hop_seconds_impl(
            config_, army, dist, port_boost, &geo_scale_, dist_km);
        const std::int64_t new_rem = std::max<std::int64_t>(
            60, static_cast<std::int64_t>(std::llround(rem_frac * static_cast<double>(full_hop))));
        const std::int64_t new_elapsed = std::max<std::int64_t>(0, full_hop - new_rem);
        sim_->cancel_event(army.move_event_id);
        ++army.move_token;
        army.move_start_time = now - new_elapsed;
        army.move_eta_time = now + new_rem;
        army.move_event_id = sim_->schedule_in(
            new_rem, kMilitaryMoveArriveEvent, kMilitarySubsystemId, 20,
            static_cast<std::uint64_t>(army.id), army.move_token, "Tramo naval completado");
        schedule_naval_contact_checks(army, now);
        return;
    }

    if (army.route.empty() || army.route_index >= army.route.size()) {
        return;
    }

    const std::uint16_t next_pid = army.route[army.route_index];
    if (army.domain == UnitDomain::Land && world_ != nullptr &&
        army.location_province < world_->provinces.size() &&
        next_pid < world_->provinces.size()) {
        float cur_x = army.hop_start_x;
        float cur_y = army.hop_start_y;
        army_world_position(army, now, cur_x, cur_y);

        sim_->cancel_event(army.move_event_id);
        army.move_event_id = simulation::kInvalidEventId;
        cancel_border_and_contact_events(army);

        std::int64_t new_rem = 60;
        if (army.has_border_cross && now < army.hop_border_time) {
            const float d1 = std::max(1.0f, std::hypot(army.border_cross_x - cur_x, army.border_cross_y - cur_y));
            const float d2 = std::max(1.0f, std::hypot(army.hop_end_x - army.border_cross_x, army.hop_end_y - army.border_cross_y));
            const std::int64_t sec1 = std::max<std::int64_t>(
                60, compute_land_subnode_seconds(army, army.location_province, next_pid, d1));
            const std::int64_t sec2 = std::max<std::int64_t>(
                60, compute_land_subnode_seconds(army, next_pid, army.location_province, d2));
            new_rem = sec1 + sec2;
            army.hop_border_time = now + sec1;
            ++army.border_token;
            army.border_event_id = sim_->schedule_in(
                sec1,
                kMilitaryBorderCrossEvent,
                kMilitarySubsystemId,
                21,
                static_cast<std::uint64_t>(army.id),
                army.border_token,
                "Cruce de frontera");
        } else {
            army.has_border_cross = false;
            const float d_rem = std::max(1.0f, std::hypot(army.hop_end_x - cur_x, army.hop_end_y - cur_y));
            new_rem = std::max<std::int64_t>(
                60, compute_land_subnode_seconds(army, army.location_province, next_pid, d_rem));
        }

        ++army.move_token;
        army.hop_start_x = cur_x;
        army.hop_start_y = cur_y;
        army.move_start_time = now;
        army.move_eta_time = now + new_rem;
        army.move_event_id = sim_->schedule_in(
            new_rem,
            kMilitaryMoveArriveEvent,
            kMilitarySubsystemId,
            20,
            static_cast<std::uint64_t>(army.id),
            army.move_token,
            "Llegada a ciudad provincial");
        schedule_road_contact_checks(army, now);
        return;
    }

    const double span = static_cast<double>(std::max<std::int64_t>(1, army.move_eta_time - army.move_start_time));
    const double frac = std::max(0.0, std::min(0.99, static_cast<double>(now - army.move_start_time) / span));
    const double rem_frac = std::max(0.01, 1.0 - frac);

    float dist = 0.0f;
    const std::int64_t full_seg = compute_hop_seconds(army, army.location_province, next_pid, dist);
    const std::int64_t new_rem = std::max<std::int64_t>(
        60, static_cast<std::int64_t>(std::llround(rem_frac * static_cast<double>(full_seg))));
    const std::int64_t new_elapsed = std::max<std::int64_t>(0, full_seg - new_rem);

    sim_->cancel_event(army.move_event_id);
    ++army.move_token;
    army.move_start_time = now - new_elapsed;
    army.move_eta_time = now + new_rem;
    army.move_event_id = sim_->schedule_in(
        new_rem,
        kMilitaryMoveArriveEvent,
        kMilitarySubsystemId,
        20,
        static_cast<std::uint64_t>(army.id),
        army.move_token,
        "Llegada de ejército");
}

core::Error MilitarySystem::set_forced_march(std::uint32_t army_id, bool enabled) noexcept {
    if (world_ == nullptr || sim_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    Army* army = find_army_mut(army_id);
    if (army == nullptr || !army->is_alive()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Ejército no válido");
    }
    if (army->domain != UnitDomain::Land) {
        return core::Error::make(core::ErrorCode::InvalidState, "La marcha forzada solo aplica a fuerzas terrestres");
    }
    if (enabled == army->forced_march) {
        return core::Error::ok();
    }
    if (!enabled) {
        stop_forced_march_internal(*army);
        rescale_active_land_hop(*army, sim_->current_time());
        set_status_message("Marcha forzada desactivada para %s.", army->name.c_str());
        return core::Error::ok();
    }
    if (army->active_battle_id != kInvalidMilitaryId || army->state == OperationalState::Retreating) {
        return core::Error::make(core::ErrorCode::InvalidState, "No se puede forzar marcha en combate o retirada");
    }
    if (army->state == OperationalState::LowSupply) {
        return core::Error::make(core::ErrorCode::InvalidState, "Suministro insuficiente para marcha forzada");
    }
    if (army->morale <= config_.forced_march_min_morale_pct) {
        return core::Error::make(core::ErrorCode::InvalidState, "Moral demasiado baja para marcha forzada");
    }

    army->forced_march = true;
    ++army->forced_march_token;
    if (army->forced_march_event_id != simulation::kInvalidEventId) {
        sim_->cancel_event(army->forced_march_event_id);
    }
    army->forced_march_event_id = sim_->schedule_in(
        config_.forced_march_tick_seconds,
        kMilitaryForcedMarchTickEvent,
        kMilitarySubsystemId,
        24,
        static_cast<std::uint64_t>(army->id),
        army->forced_march_token,
        "Desgaste marcha forzada");
    ++diagnostics_.forced_marches_activated;
    rescale_active_land_hop(*army, sim_->current_time());
    set_status_message("%s en marcha forzada (+%d%% vel., -%d%% moral/h).",
                       army->name.c_str(),
                       config_.forced_march_speed_bonus_pct,
                       config_.forced_march_morale_loss_per_hour);
    return core::Error::ok();
}

void MilitarySystem::handle_forced_march_tick(
    const simulation::SimulationEvent& ev,
    simulation::WorldTime now) {
    const std::uint32_t aid = static_cast<std::uint32_t>(ev.payload_a);
    const std::int64_t tok = ev.payload_b;
    Army* army = find_army_mut(aid);
    if (army == nullptr || !army->is_alive() || !army->forced_march || army->forced_march_token != tok) {
        return;
    }
    army->forced_march_event_id = simulation::kInvalidEventId;

    if (army->domain != UnitDomain::Land ||
        army->active_battle_id != kInvalidMilitaryId ||
        army->state == OperationalState::LowSupply ||
        army->state == OperationalState::Retreating) {
        stop_forced_march_internal(*army);
        return;
    }

    const bool on_operational_rail =
        is_railroad_operational_for(army->location_province, army->owner_nation);
    if (army->state == OperationalState::InTransit && !army->route.empty() && !on_operational_rail) {
        if (config_.forced_march_hp_attrition_pct > 0) {
            const std::int32_t mhp = std::max<std::int32_t>(1, army->max_hp_total(config_));
            const std::int32_t cur_hp = army->total_hp();
            const std::int32_t min_hp = std::max<std::int32_t>(1, (mhp * config_.forced_march_min_hp_pct) / 100);
            if (cur_hp > min_hp) {
                std::int32_t dmg = std::max<std::int32_t>(1, (mhp * config_.forced_march_hp_attrition_pct) / 100);
                dmg = std::min(dmg, cur_hp - min_hp);
                if (dmg > 0) {
                    std::array<std::int32_t, kUnitTypeCount> losses = {};
                    apply_damage_to_army(*army, dmg, losses);
                }
            }
            if (!army->is_alive()) {
                stop_forced_march_internal(*army);
                return;
            }
        }
        if (config_.forced_march_org_loss_per_hour > 0) {
            army->organization = clamp_i32(army->organization - config_.forced_march_org_loss_per_hour, 10, 100);
        }
        army->morale = clamp_i32(army->morale - config_.forced_march_morale_loss_per_hour,
                                 config_.forced_march_min_morale_pct, 100);
        ++diagnostics_.forced_march_ticks;

        if (army->morale <= config_.forced_march_min_morale_pct) {
            stop_forced_march_internal(*army);
            rescale_active_land_hop(*army, now);
            set_status_message("%s detiene marcha forzada por baja moral (%d%%).",
                               army->name.c_str(), army->morale);
            return;
        }
        rescale_active_land_hop(*army, now);
    }

    army->forced_march_event_id = sim_->schedule_in(
        config_.forced_march_tick_seconds,
        kMilitaryForcedMarchTickEvent,
        kMilitarySubsystemId,
        24,
        static_cast<std::uint64_t>(army->id),
        army->forced_march_token,
        "Desgaste marcha forzada");
}

core::Error MilitarySystem::order_railroad_construction(
    std::uint8_t nation_id,
    std::uint16_t province_id) noexcept {
    if (world_ == nullptr || sim_ == nullptr || econ_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    if (nation_id >= world_->nations.size() || province_id >= world_->provinces.size() ||
        province_id >= infra_.size()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Provincia o nación inválida");
    }
    const world::Province& prov = world_->provinces[province_id];
    if (prov.nation_id != nation_id) {
        return core::Error::make(core::ErrorCode::InvalidState, "La provincia no pertenece a la nación");
    }
    ProvinceInfrastructure& pi = infra_[province_id];
    if (pi.has_railroad || pi.railroad_building) {
        return core::Error::make(core::ErrorCode::InvalidState, "El ferrocarril ya existe o está en obra");
    }
    if (!econ_->spend_resources(nation_id, config_.railroad_build_cost, sim_->current_time(),
                                simulation::kInvalidEventId, economy::TransactionKind::Construction)) {
        ++diagnostics_.insufficient_funds_rejections;
        set_status_message("Recursos insuficientes para construir ferrocarril en %s.", prov.name.c_str());
        return core::Error::make(core::ErrorCode::BudgetExceeded, "Recursos insuficientes para ferrocarril");
    }

    ++pi.railroad_token;
    pi.railroad_building = true;
    const std::int64_t dur = std::max<std::int64_t>(60, config_.railroad_build_time_seconds);
    pi.railroad_complete_time = sim_->current_time() + dur;
    pi.railroad_event_id = sim_->schedule_in(
        dur,
        kMilitaryInfraCompleteEvent,
        kMilitarySubsystemId,
        12,
        static_cast<std::uint64_t>(province_id) | (static_cast<std::uint64_t>(InfrastructureType::Railroad) << 16U),
        pi.railroad_token,
        "Ferrocarril completado");
    set_status_message("Construyendo ferrocarril en %s (%.0f h).",
                       prov.name.c_str(), static_cast<double>(dur) / 3600.0);
    return core::Error::ok();
}

core::Error MilitarySystem::order_harbor_construction(
    std::uint8_t nation_id,
    std::uint16_t province_id) noexcept {
    if (world_ == nullptr || sim_ == nullptr || econ_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    if (nation_id >= world_->nations.size() || province_id >= world_->provinces.size() ||
        province_id >= infra_.size()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Provincia o nación inválida");
    }
    const world::Province& prov = world_->provinces[province_id];
    if (prov.nation_id != nation_id) {
        return core::Error::make(core::ErrorCode::InvalidState, "La provincia no pertenece a la nación");
    }
    if (!prov.is_coastal) {
        return core::Error::make(core::ErrorCode::InvalidState, "Solo las provincias costeras admiten puertos");
    }
    ProvinceInfrastructure& pi = infra_[province_id];
    if (pi.has_harbor || pi.harbor_building) {
        return core::Error::make(core::ErrorCode::InvalidState, "El puerto ya existe o está en obra");
    }
    if (!econ_->spend_resources(nation_id, config_.harbor_build_cost, sim_->current_time(),
                                simulation::kInvalidEventId, economy::TransactionKind::Construction)) {
        ++diagnostics_.insufficient_funds_rejections;
        set_status_message("Recursos insuficientes para construir puerto en %s.", prov.name.c_str());
        return core::Error::make(core::ErrorCode::BudgetExceeded, "Recursos insuficientes para puerto");
    }

    ++pi.harbor_token;
    pi.harbor_building = true;
    const std::int64_t dur = std::max<std::int64_t>(60, config_.harbor_build_time_seconds);
    pi.harbor_complete_time = sim_->current_time() + dur;
    pi.harbor_event_id = sim_->schedule_in(
        dur,
        kMilitaryInfraCompleteEvent,
        kMilitarySubsystemId,
        12,
        static_cast<std::uint64_t>(province_id) | (static_cast<std::uint64_t>(InfrastructureType::Harbor) << 16U),
        pi.harbor_token,
        "Puerto completado");
    set_status_message("Construyendo puerto en %s (%.0f h).",
                       prov.name.c_str(), static_cast<double>(dur) / 3600.0);
    return core::Error::ok();
}

core::Error MilitarySystem::start_delegated_infra_from_queue(
    std::uint8_t nation_id,
    std::uint16_t province_id,
    InfrastructureType kind,
    std::int64_t duration_seconds) noexcept {
    if (world_ == nullptr || sim_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    if (nation_id >= world_->nations.size() || province_id >= world_->provinces.size() ||
        province_id >= infra_.size()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Provincia o nación inválida");
    }
    const world::Province& prov = world_->provinces[province_id];
    if (prov.nation_id != nation_id) {
        return core::Error::make(core::ErrorCode::InvalidState, "La provincia no pertenece a la nación");
    }
    ProvinceInfrastructure& pi = infra_[province_id];
    const std::int64_t dur = std::max<std::int64_t>(60, duration_seconds);
    if (kind == InfrastructureType::Railroad) {
        if (pi.has_railroad || pi.railroad_building) {
            return core::Error::make(core::ErrorCode::InvalidState, "El ferrocarril ya existe o está en obra");
        }
        ++pi.railroad_token;
        pi.railroad_building = true;
        pi.railroad_complete_time = sim_->current_time() + dur;
        pi.railroad_event_id = sim_->schedule_in(
            dur,
            kMilitaryInfraCompleteEvent,
            kMilitarySubsystemId,
            12,
            static_cast<std::uint64_t>(province_id) | (static_cast<std::uint64_t>(InfrastructureType::Railroad) << 16U),
            pi.railroad_token,
            "Ferrocarril de cola");
        set_status_message("Construyendo ferrocarril en %s (cola).", prov.name.c_str());
        return core::Error::ok();
    }
    if (!prov.is_coastal) {
        return core::Error::make(core::ErrorCode::InvalidState, "Solo las provincias costeras admiten puertos");
    }
    if (pi.has_harbor || pi.harbor_building) {
        return core::Error::make(core::ErrorCode::InvalidState, "El puerto ya existe o está en obra");
    }
    ++pi.harbor_token;
    pi.harbor_building = true;
    pi.harbor_complete_time = sim_->current_time() + dur;
    pi.harbor_event_id = sim_->schedule_in(
        dur,
        kMilitaryInfraCompleteEvent,
        kMilitarySubsystemId,
        12,
        static_cast<std::uint64_t>(province_id) | (static_cast<std::uint64_t>(InfrastructureType::Harbor) << 16U),
        pi.harbor_token,
        "Puerto de cola");
    set_status_message("Construyendo puerto en %s (cola).", prov.name.c_str());
    return core::Error::ok();
}

core::Error MilitarySystem::cancel_railroad_construction(
    std::uint8_t nation_id,
    std::uint16_t province_id,
    std::int32_t refund_pct) noexcept {
    if (world_ == nullptr || sim_ == nullptr || econ_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    if (nation_id >= world_->nations.size() || province_id >= infra_.size()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Provincia o nación inválida");
    }
    if (world_->provinces[province_id].nation_id != nation_id) {
        return core::Error::make(core::ErrorCode::InvalidState, "La provincia no pertenece a la nación");
    }
    ProvinceInfrastructure& pi = infra_[province_id];
    if (!pi.railroad_building) {
        return core::Error::make(core::ErrorCode::InvalidState, "No hay obra ferroviaria activa");
    }
    if (pi.railroad_event_id != simulation::kInvalidEventId) {
        sim_->cancel_event(pi.railroad_event_id);
    }
    pi.railroad_building = false;
    pi.railroad_event_id = simulation::kInvalidEventId;
    ++pi.railroad_token;

    if (refund_pct > 0) {
        std::array<std::int64_t, economy::kResourceCount> refund = {};
        const std::int32_t clamped = std::clamp<std::int32_t>(refund_pct, 0, 100);
        for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
            refund[r] = (config_.railroad_build_cost[r] * static_cast<std::int64_t>(clamped)) / 100LL;
        }
        econ_->refund_resources(nation_id, refund, sim_->current_time());
    }
    set_status_message("Obra ferroviaria cancelada en %s.", world_->provinces[province_id].name.c_str());
    return core::Error::ok();
}

core::Error MilitarySystem::cancel_harbor_construction(
    std::uint8_t nation_id,
    std::uint16_t province_id,
    std::int32_t refund_pct) noexcept {
    if (world_ == nullptr || sim_ == nullptr || econ_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    if (nation_id >= world_->nations.size() || province_id >= infra_.size()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Provincia o nación inválida");
    }
    if (world_->provinces[province_id].nation_id != nation_id) {
        return core::Error::make(core::ErrorCode::InvalidState, "La provincia no pertenece a la nación");
    }
    ProvinceInfrastructure& pi = infra_[province_id];
    if (!pi.harbor_building) {
        return core::Error::make(core::ErrorCode::InvalidState, "No hay obra portuaria activa");
    }
    if (pi.harbor_event_id != simulation::kInvalidEventId) {
        sim_->cancel_event(pi.harbor_event_id);
    }
    pi.harbor_building = false;
    pi.harbor_event_id = simulation::kInvalidEventId;
    ++pi.harbor_token;

    if (refund_pct > 0) {
        std::array<std::int64_t, economy::kResourceCount> refund = {};
        const std::int32_t clamped = std::clamp<std::int32_t>(refund_pct, 0, 100);
        for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
            refund[r] = (config_.harbor_build_cost[r] * static_cast<std::int64_t>(clamped)) / 100LL;
        }
        econ_->refund_resources(nation_id, refund, sim_->current_time());
    }
    set_status_message("Obra portuaria cancelada en %s.", world_->provinces[province_id].name.c_str());
    return core::Error::ok();
}

core::Error MilitarySystem::demolish_railroad(
    std::uint8_t nation_id,
    std::uint16_t province_id,
    std::int32_t refund_pct) noexcept {
    if (world_ == nullptr || sim_ == nullptr || econ_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    if (nation_id >= world_->nations.size() || province_id >= infra_.size()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Provincia o nación inválida");
    }
    if (world_->provinces[province_id].nation_id != nation_id) {
        return core::Error::make(core::ErrorCode::InvalidState, "La provincia no pertenece a la nación");
    }
    ProvinceInfrastructure& pi = infra_[province_id];
    if (!pi.has_railroad) {
        return core::Error::make(core::ErrorCode::InvalidState, "No hay ferrocarril operativo que demoler");
    }
    pi.has_railroad = false;
    sync_all_nation_upkeep();
    if (refund_pct > 0) {
        std::array<std::int64_t, economy::kResourceCount> refund = {};
        const std::int32_t clamped = std::clamp<std::int32_t>(refund_pct, 0, 100);
        for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
            refund[r] = (config_.railroad_build_cost[r] * static_cast<std::int64_t>(clamped)) / 100LL;
        }
        econ_->refund_resources(nation_id, refund, sim_->current_time());
    }
    set_status_message("Ferrocarril desmantelado en %s.", world_->provinces[province_id].name.c_str());
    return core::Error::ok();
}

core::Error MilitarySystem::demolish_harbor(
    std::uint8_t nation_id,
    std::uint16_t province_id,
    std::int32_t refund_pct) noexcept {
    if (world_ == nullptr || sim_ == nullptr || econ_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    if (nation_id >= world_->nations.size() || province_id >= infra_.size()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Provincia o nación inválida");
    }
    if (world_->provinces[province_id].nation_id != nation_id) {
        return core::Error::make(core::ErrorCode::InvalidState, "La provincia no pertenece a la nación");
    }
    ProvinceInfrastructure& pi = infra_[province_id];
    if (!pi.has_harbor) {
        return core::Error::make(core::ErrorCode::InvalidState, "No hay puerto operativo que demoler");
    }
    pi.has_harbor = false;
    if (refund_pct > 0) {
        std::array<std::int64_t, economy::kResourceCount> refund = {};
        const std::int32_t clamped = std::clamp<std::int32_t>(refund_pct, 0, 100);
        for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
            refund[r] = (config_.harbor_build_cost[r] * static_cast<std::int64_t>(clamped)) / 100LL;
        }
        econ_->refund_resources(nation_id, refund, sim_->current_time());
    }
    set_status_message("Puerto desmantelado en %s.", world_->provinces[province_id].name.c_str());
    return core::Error::ok();
}

void MilitarySystem::grant_infrastructure_direct(
    std::uint16_t province_id,
    bool has_railroad,
    bool has_harbor) noexcept {
    if (province_id >= infra_.size()) {
        return;
    }
    ProvinceInfrastructure& pi = infra_[province_id];
    pi.has_railroad = has_railroad;
    pi.railroad_building = false;
    pi.has_harbor = has_harbor && world_ != nullptr && province_id < world_->provinces.size() &&
                    world_->provinces[province_id].is_coastal;
    pi.harbor_building = false;
    sync_all_nation_upkeep();
}

void MilitarySystem::handle_infra_complete(
    const simulation::SimulationEvent& ev,
    simulation::WorldTime now) {
    const std::uint16_t pid = static_cast<std::uint16_t>(ev.payload_a & 0xFFFFU);
    const auto kind = static_cast<InfrastructureType>((ev.payload_a >> 16U) & 0xFFU);
    if (world_ == nullptr || pid >= infra_.size() || pid >= world_->provinces.size()) {
        return;
    }
    ProvinceInfrastructure& pi = infra_[pid];
    if (kind == InfrastructureType::Railroad) {
        if (!pi.railroad_building || pi.railroad_token != ev.payload_b) {
            return;
        }
        pi.railroad_building = false;
        pi.railroad_event_id = simulation::kInvalidEventId;
        pi.has_railroad = true;
        ++diagnostics_.railroads_built;
        sync_all_nation_upkeep();
        set_status_message("Ferrocarril operativo en %s.", world_->provinces[pid].name.c_str());
        if (infra_complete_fn_ != nullptr) {
            infra_complete_fn_(infra_complete_ctx_, pid, kind, now);
        }
    } else if (kind == InfrastructureType::Harbor) {
        if (!pi.harbor_building || pi.harbor_token != ev.payload_b) {
            return;
        }
        pi.harbor_building = false;
        pi.harbor_event_id = simulation::kInvalidEventId;
        pi.has_harbor = true;
        ++diagnostics_.harbors_built;
        set_status_message("Puerto operativo en %s.", world_->provinces[pid].name.c_str());
        if (infra_complete_fn_ != nullptr) {
            infra_complete_fn_(infra_complete_ctx_, pid, kind, now);
        }
    }
}

void MilitarySystem::trigger_neutral_trespass_if_needed(
    std::uint8_t invader_nation,
    std::uint16_t province_id) noexcept {
    if (world_ == nullptr || province_id >= world_->provinces.size()) {
        return;
    }
    const std::uint8_t owner = world_->provinces[province_id].nation_id;
    if (owner >= world_->nations.size() || owner == invader_nation) {
        return;
    }
    if (!can_nation_transit(invader_nation, owner) && trespass_fn_ != nullptr) {
        trespass_fn_(trespass_ctx_, invader_nation, owner, province_id);
        ++diagnostics_.neutral_trespass_wars;
        set_status_message("¡Guerra sorpresa por cruce fronterizo en %s!",
                           world_->provinces[province_id].name.c_str());
    }
}

// ============================================================================
// Combate, bombardeo a distancia y retirada
// ============================================================================

bool MilitarySystem::stop_bombardment(std::uint32_t army_id) noexcept {
    Army* army = find_army_mut(army_id);
    if (army == nullptr) {
        return false;
    }
    const bool was_active = army->bombard_active || army->bombard_event_id != simulation::kInvalidEventId;
    if (army->bombard_event_id != simulation::kInvalidEventId && sim_ != nullptr) {
        sim_->cancel_event(army->bombard_event_id);
        army->bombard_event_id = simulation::kInvalidEventId;
    }
    army->bombard_active = false;
    army->bombard_target_province = world::kNoProvince;
    army->bombard_target_army_id = kInvalidMilitaryId;
    army->bombard_target_x = 0.0f;
    army->bombard_target_y = 0.0f;
    army->bombard_rounds_fired = 0;
    army->bombard_next_fire_time = 0;
    ++army->bombard_token;
    return was_active;
}

bool MilitarySystem::execute_bombard_salvo(
    Army& atk,
    std::uint16_t target_province,
    std::uint32_t preferred_target_army_id,
    bool is_initial_salvo,
    simulation::WorldTime now,
    std::uint32_t* out_battle_id,
    core::Error* out_err) noexcept {
    if (world_ == nullptr || sim_ == nullptr) {
        if (out_err != nullptr) *out_err = core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
        return false;
    }
    if (!atk.is_alive()) {
        if (out_err != nullptr) *out_err = core::Error::make(core::ErrorCode::InvalidArgument, "Ejército atacante inválido");
        return false;
    }
    if (atk.active_battle_id != kInvalidMilitaryId || atk.state == OperationalState::Retreating) {
        if (out_err != nullptr) *out_err = core::Error::make(core::ErrorCode::InvalidState, "El ejército no puede bombardear mientras combate o se retira");
        return false;
    }
    if (is_observation_balloon_only(atk)) {
        if (out_err != nullptr) *out_err = core::Error::make(core::ErrorCode::InvalidState, "El globo de observación es exclusivamente de reconocimiento (sin ataque)");
        return false;
    }
    const float max_range_px = army_bombard_range_px(atk.id);
    if (max_range_px <= 0.0f) {
        if (out_err != nullptr) *out_err = core::Error::make(core::ErrorCode::InvalidState, "El ejército no tiene unidades con alcance");
        return false;
    }
    if (atk.domain == UnitDomain::Air && atk.air_autonomy_pct <= config_.air_rtb_threshold_pct) {
        if (out_err != nullptr) *out_err = core::Error::make(core::ErrorCode::InvalidState, "Autonomía aérea insuficiente para ejecutar el ataque");
        return false;
    }

    float ax = 0.0f, ay = 0.0f;
    army_world_position(atk, now, ax, ay);

    Army* def = nullptr;
    float tx = 0.0f, ty = 0.0f;
    float target_dist = 0.0f;

    if (preferred_target_army_id != kInvalidMilitaryId) {
        Army* pref = find_army_mut(preferred_target_army_id);
        if (pref != nullptr && pref->is_alive() && are_nations_hostile(atk.owner_nation, pref->owner_nation)) {
            def = pref;
            army_world_position(*def, now, tx, ty);
            target_dist = std::hypot(tx - ax, ty - ay);
            if (def->location_province < world_->provinces.size()) {
                target_province = def->location_province;
            }
        }
    }

    if (def == nullptr) {
        if (target_province >= world_->provinces.size()) {
            if (out_err != nullptr) *out_err = core::Error::make(core::ErrorCode::InvalidArgument, "Provincia objetivo inválida");
            return false;
        }
        float best_dist = std::numeric_limits<float>::max();
        for (Army& cand : armies_) {
            if (!cand.is_alive() || !are_nations_hostile(atk.owner_nation, cand.owner_nation)) {
                continue;
            }
            if (cand.location_province != target_province) {
                continue;
            }
            float cx = 0.0f, cy = 0.0f;
            army_world_position(cand, now, cx, cy);
            const float d = std::hypot(cx - ax, cy - ay);
            if (d < best_dist) {
                best_dist = d;
                def = &cand;
                tx = cx;
                ty = cy;
                target_dist = d;
            }
        }
    }

    if (def == nullptr) {
        if (out_err != nullptr) *out_err = core::Error::make(core::ErrorCode::InvalidState, "No hay fuerzas enemigas en el objetivo");
        return false;
    }

    bool in_range = (target_dist <= max_range_px + 1.0f);
    if (!in_range && atk.domain == UnitDomain::Air && target_province < world_->provinces.size() &&
        atk.location_province < world_->provinces.size()) {
        in_range = is_province_in_air_range(atk.id, target_province) ||
                   province_dist_px(*world_, atk.location_province, target_province) <=
                       static_cast<float>(config_.max_air_hop_distance_px);
    }
    if (!in_range) {
        if (out_err != nullptr) *out_err = core::Error::make(core::ErrorCode::InvalidState, "Objetivo fuera de alcance");
        return false;
    }

    const ArmyStrengthBreakdown ab = evaluate_ranged_bombard_strength(atk.id, target_dist, target_province);
    if (ab.effective_attack <= 0) {
        if (out_err != nullptr) *out_err = core::Error::make(core::ErrorCode::InvalidState, "Objetivo fuera del alcance efectivo de las piezas");
        return false;
    }

    if (is_initial_salvo && (!atk.route.empty() || !atk.naval_route.empty() || atk.move_event_id != simulation::kInvalidEventId)) {
        cancel_move_order(atk.id);
    }

    const std::uint16_t safe_tpid =
        (target_province < world_->provinces.size()) ? target_province : atk.location_province;
    const std::uint32_t bid = next_battle_id_++;
    const TerrainModifier tm = terrain_modifier_for_province(safe_tpid);

    std::int32_t atk_power = ab.effective_attack;
    if (def->domain == UnitDomain::Air) {
        std::int32_t aa_bonus = 0;
        const float r_sc = 1.0f + static_cast<float>(army_general_skill_pct(atk, GeneralSkillType::ArtilleryRangePct)) / 100.0f;
        for (const UnitGroup& g : atk.units) {
            if (unit_bombard_range_px(g.type) * r_sc + 1.0f >= target_dist) {
                aa_bonus = std::max(aa_bonus, unit_def(config_, g.type).air_attack_bonus_pct);
            }
        }
        atk_power = (atk_power * (100 + aa_bonus)) / 100;
    }
    if ((atk.domain == UnitDomain::Land || atk.domain == UnitDomain::Naval) &&
        has_friendly_observation_balloon_near(atk.owner_nation, atk.location_province)) {
        atk_power = (atk_power * (100 + config_.balloon_spotter_bonus_pct)) / 100;
    }
    if (atk.domain == UnitDomain::Air) {
        const std::int32_t air_gen = army_general_skill_pct(atk, GeneralSkillType::AirStrikePct);
        if (air_gen > 0) atk_power = (atk_power * (100 + air_gen)) / 100;
    }
    if (army_is_submarine_only(*def)) {
        const std::int32_t asw_gen = army_general_skill_pct(atk, GeneralSkillType::AntiSubmarinePct);
        if (asw_gen > 0) atk_power = (atk_power * (100 + asw_gen)) / 100;
    }
    // Superioridad naval de buques de guerra frente a transportes sin escolta.
    if (atk.domain == UnitDomain::Naval && def->domain == UnitDomain::Naval &&
        army_has_warship(atk) && army_is_transport_only(*def)) {
        atk_power = (atk_power * 200) / 100;
    }

    const std::int32_t var_pct = config_.combat_variance_pct;
    const std::int32_t roll = static_cast<std::int32_t>(
        sim_->rng().next_bounded(static_cast<std::uint32_t>(var_pct * 2 + 1))) - var_pct;

    std::int32_t damage = (atk_power * config_.damage_scale_pct) / 100;
    damage = (damage * (100 + roll)) / 100;
    damage = (damage * 100) / std::max<std::int32_t>(50, tm.ranged_defense_pct);

    const bool def_mid_road =
        (def->has_road_hold_pos || def->move_event_id != simulation::kInvalidEventId);
    if (fortress_def_fn_ != nullptr && def->domain == UnitDomain::Land && !def_mid_road &&
        safe_tpid < world_->provinces.size() && def->owner_nation == world_->provinces[safe_tpid].nation_id) {
        std::int32_t fort_red = std::clamp<std::int32_t>(fortress_def_fn_(fortress_def_ctx_, safe_tpid), 0, 75);
        const std::int32_t siege_gen = army_general_skill_pct(atk, GeneralSkillType::SiegeFortMitigation);
        if (siege_gen > 0) {
            fort_red = (fort_red * (100 - std::min<std::int32_t>(75, siege_gen))) / 100;
        }
        damage = (damage * (100 - fort_red)) / 100;
    }

    std::array<std::int32_t, kUnitTypeCount> intercept_losses = {};
    if (atk.domain == UnitDomain::Air) {
        atk.air_autonomy_pct = clamp_i32(atk.air_autonomy_pct - config_.air_fuel_burn_strike, 0, 100);
        const std::int32_t intercept_dmg = try_air_intercept_strike(atk, safe_tpid, now);
        std::int32_t aa_counter_dmg = 0;
        if (def->domain != UnitDomain::Air) {
            std::int32_t aa_raw = 0;
            for (const UnitGroup& dg : def->units) {
                if (dg.quantity <= 0 || dg.hp_total <= 0) continue;
                const UnitDefinition& ddef = unit_def(config_, dg.type);
                if (ddef.air_attack_bonus_pct > 0) {
                    const std::int32_t base_aa = std::max(ddef.attack, ddef.defense);
                    aa_raw += (dg.quantity * base_aa * ddef.air_attack_bonus_pct) / 100;
                }
            }
            // Sumar defensa AA de globos cautivos u otras unidades amigas estacionadas en la misma provincia.
            for (const Army& ally : armies_) {
                if (!ally.is_alive() || ally.id == def->id || ally.owner_nation != def->owner_nation) continue;
                if (ally.location_province != safe_tpid) continue;
                for (const UnitGroup& ag : ally.units) {
                    if (ag.quantity <= 0 || ag.hp_total <= 0) continue;
                    const UnitDefinition& adef = unit_def(config_, ag.type);
                    if (adef.air_attack_bonus_pct > 0 && ag.type == UnitType::ObservationBalloon) {
                        aa_raw += (ag.quantity * adef.defense * adef.air_attack_bonus_pct) / 100;
                    }
                }
            }
            if (aa_raw > 0) {
                aa_counter_dmg = std::min<std::int32_t>(
                    65,
                    std::max<std::int32_t>(1, (aa_raw * config_.damage_scale_pct) / 160));
            }
        }
        const std::int32_t total_air_ret = intercept_dmg + aa_counter_dmg;
        if (total_air_ret > 0) {
            apply_damage_to_army(atk, total_air_ret, intercept_losses);
        }
        if (intercept_dmg > 0) {
            damage = (damage * (100 - config_.interceptor_damage_reduction_pct)) / 100;
        }
    }
    damage = std::max<std::int32_t>(6, damage);

    BattleReport rep = {};
    rep.battle_id = bid;
    rep.province_id = atk.location_province;
    rep.target_province_id = safe_tpid;
    rep.domain = atk.domain;
    rep.is_ranged_strike = true;
    rep.impact_x = tx;
    rep.impact_y = ty;
    rep.attacker_nation = atk.owner_nation;
    rep.defender_nation = def->owner_nation;
    rep.attacker_army_id = atk.id;
    rep.defender_army_id = def->id;
    rep.start_time = now;
    rep.end_time = now;
    rep.rounds = atk.bombard_rounds_fired + 1;
    rep.terrain = (safe_tpid < terrain_profile_.size()) ? terrain_profile_[safe_tpid].primary_terrain : TerrainType::Plains;
    rep.defender_bonus_pct = tm.ranged_defense_pct - 100;
    rep.attacker_morale_start = atk.morale;
    rep.defender_morale_start = def->morale;
    rep.attacker_losses = intercept_losses;
    for (std::size_t i = 0; i < kUnitTypeCount; ++i) {
        rep.attacker_total_lost += rep.attacker_losses[i];
    }
    rep.outcome = BattleOutcome::RangedBombardment;

    if (def->domain == UnitDomain::Naval &&
        (def->amphibious_state == AmphibiousState::Landing ||
         def->amphibious_state == AmphibiousState::PreparingLanding)) {
        damage = (damage * (100 + config_.landing_defender_vulnerability_pct)) / 100;
    }

    const std::uint32_t primary_def_id = def->id;
    const bool def_had_cargo = def->is_carrying_troops();
    apply_damage_to_army(*def, damage, rep.defender_losses);

    // Daño colateral a infraestructura urbana solo si el impacto cae cerca del centro de ciudad (<= 20px).
    if (province_dmg_fn_ != nullptr && def->domain == UnitDomain::Land &&
        safe_tpid < world_->provinces.size()) {
        const auto& tp = world_->provinces[safe_tpid];
        const float cdx = tx - tp.center_x;
        const float cdy = ty - tp.center_y;
        if ((cdx * cdx + cdy * cdy) <= 20.0f * 20.0f) {
            province_dmg_fn_(province_dmg_ctx_, safe_tpid, damage, now);
        }
    }

    // Daño de área (splash + fuego amigo sobre tropas trabadas en combate cercano en el punto de impacto).
    const float splash_r = std::max(0.0f, config_.bombard_splash_radius_px);
    const std::int32_t splash_dmg = std::max<std::int32_t>(
        1, (damage * std::clamp<std::int32_t>(config_.bombard_splash_pct, 0, 100)) / 100);
    if (splash_r > 0.0f && config_.bombard_splash_pct > 0) {
        const float splash_r2 = splash_r * splash_r;
        std::vector<std::uint32_t> splash_victims;
        for (Army& nearby : armies_) {
            if (!nearby.is_alive() || nearby.id == atk.id || nearby.id == primary_def_id) {
                continue;
            }
            const bool domain_ok =
                (nearby.domain == def->domain) ||
                (nearby.domain == UnitDomain::Land && def->domain == UnitDomain::Naval);
            if (!domain_ok) {
                continue;
            }
            float nx = 0.0f, ny = 0.0f;
            army_world_position(nearby, now, nx, ny);
            const float dx = nx - tx;
            const float dy = ny - ty;
            if ((dx * dx + dy * dy) <= splash_r2) {
                splash_victims.push_back(nearby.id);
            }
        }
        for (const std::uint32_t vid : splash_victims) {
            Army* vic = find_army_mut(vid);
            if (vic == nullptr || !vic->is_alive()) continue;
            std::array<std::int32_t, kUnitTypeCount> splash_losses = {};
            const bool vic_cargo = vic->is_carrying_troops();
            apply_damage_to_army(*vic, splash_dmg, splash_losses);
            if (are_nations_hostile(atk.owner_nation, vic->owner_nation)) {
                for (std::size_t i = 0; i < kUnitTypeCount; ++i) {
                    rep.defender_losses[i] += splash_losses[i];
                }
            }
            if (vic_cargo) {
                if (!vic->is_alive()) {
                    rep.embarked_casualties += apply_sinking_casualties(
                        *vic, config_.sinking_cargo_loss_pct, safe_tpid);
                } else {
                    apply_damage_to_embarked_cargo(*vic, splash_dmg);
                }
            }
            vic->morale = clamp_i32(vic->morale - 2, 0, 100);
            if (!vic->is_alive()) {
                cancel_ops_for_fleet(vic->id);
            }
        }
    }

    for (std::size_t i = 0; i < kUnitTypeCount; ++i) {
        rep.defender_total_lost += rep.defender_losses[i];
    }
    if (def_had_cargo) {
        if (!def->is_alive()) {
            rep.embarked_casualties += apply_sinking_casualties(
                *def, config_.sinking_cargo_loss_pct, safe_tpid);
        } else {
            apply_damage_to_embarked_cargo(*def, damage);
        }
    }
    def->morale = clamp_i32(def->morale - 4, 0, 100);
    const bool killed_primary = !def->is_alive();
    if (killed_primary) {
        cancel_ops_for_fleet(def->id);
        rep.outcome = BattleOutcome::AttackerVictory;
        award_general_xp(atk.id, 30, true);
        sync_all_nation_upkeep();
    } else {
        award_general_xp(atk.id, 10, false);
    }

    record_battle_report(rep);
    ++diagnostics_.ranged_strikes;
    if (!is_initial_salvo) {
        ++diagnostics_.persistent_bombard_ticks;
    }
    if (out_battle_id != nullptr) {
        *out_battle_id = bid;
    }

    // Si murió el objetivo primario, adquirir otro objetivo enemigo dentro del alcance con cooldown de 60s.
    std::uint32_t next_target_id = kInvalidMilitaryId;
    std::uint16_t next_target_pid = safe_tpid;
    float next_tx = tx;
    float next_ty = ty;
    if (!killed_primary) {
        next_target_id = def->id;
        next_target_pid = (def->location_province < world_->provinces.size()) ? def->location_province : safe_tpid;
    } else {
        float best_d = std::numeric_limits<float>::max();
        for (const Army& cand : armies_) {
            if (!cand.is_alive() || !are_nations_hostile(atk.owner_nation, cand.owner_nation)) {
                continue;
            }
            if (atk.domain == UnitDomain::Land && cand.domain == UnitDomain::Air &&
                cand.air_mission != AirMission::None) {
                continue;
            }
            float cx = 0.0f, cy = 0.0f;
            army_world_position(cand, now, cx, cy);
            const float d_atk = std::hypot(cx - ax, cy - ay);
            if (d_atk > max_range_px + 1.0f) {
                continue;
            }
            if (evaluate_ranged_bombard_strength(atk.id, d_atk, cand.location_province).effective_attack <= 0) {
                continue;
            }
            const float d_imp = std::hypot(cx - tx, cy - ty);
            if (d_imp < best_d) {
                best_d = d_imp;
                next_target_id = cand.id;
                next_target_pid = (cand.location_province < world_->provinces.size())
                                      ? cand.location_province
                                      : safe_tpid;
                next_tx = cx;
                next_ty = cy;
            }
        }
    }

    const bool air_ok = (atk.domain != UnitDomain::Air || atk.air_autonomy_pct > config_.air_rtb_threshold_pct);
    if (atk.is_alive() && next_target_id != kInvalidMilitaryId && air_ok) {
        const std::int64_t next_delay = killed_primary
                                            ? std::max<std::int64_t>(30, config_.bombard_kill_reset_seconds)
                                            : std::max<std::int64_t>(60, config_.combat_round_seconds);
        if (atk.bombard_event_id != simulation::kInvalidEventId) {
            sim_->cancel_event(atk.bombard_event_id);
        }
        atk.bombard_active = true;
        atk.bombard_target_province = next_target_pid;
        atk.bombard_target_army_id = next_target_id;
        atk.bombard_target_x = next_tx;
        atk.bombard_target_y = next_ty;
        atk.bombard_next_fire_time = now + next_delay;
        ++atk.bombard_rounds_fired;
        ++atk.bombard_token;
        atk.bombard_event_id = sim_->schedule_in(
            next_delay,
            kMilitaryBombardTickEvent,
            kMilitarySubsystemId,
            28,
            static_cast<std::uint64_t>(atk.id),
            atk.bombard_token,
            killed_primary ? "Reasignación de fuego artillero" : "Salva horaria de bombardeo");
    } else {
        const bool resume_atk_move = atk.attack_move;
        stop_bombardment(atk.id);
        if (atk.is_alive() && resume_atk_move && atk.active_battle_id == kInvalidMilitaryId) {
            atk.attack_move = true;
            if (!chain_next_waypoint_if_any(atk, now)) {
                atk.attack_move = false;
                atk.destination_province = world::kNoProvince;
            }
        }
    }

    const char* tname = (safe_tpid < world_->provinces.size())
                            ? world_->provinces[safe_tpid].name.c_str()
                            : "sector";
    set_status_message("Bombardeo sobre %s (%d bajas enemigas).", tname, rep.defender_total_lost);
    if (out_err != nullptr) *out_err = core::Error::ok();
    return true;
}

core::Error MilitarySystem::issue_ranged_attack(
    std::uint32_t attacker_army_id,
    std::uint16_t target_province,
    std::uint32_t* out_battle_id) noexcept {
    if (world_ == nullptr || sim_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    Army* atk = find_army_mut(attacker_army_id);
    if (atk == nullptr || !atk->is_alive()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Ejército atacante inválido");
    }
    atk->bombard_rounds_fired = 0;
    core::Error err = core::Error::ok();
    execute_bombard_salvo(*atk, target_province, kInvalidMilitaryId, true, sim_->current_time(), out_battle_id, &err);
    return err;
}

core::Error MilitarySystem::issue_ranged_attack_army(
    std::uint32_t attacker_army_id,
    std::uint32_t target_army_id,
    std::uint32_t* out_battle_id) noexcept {
    if (world_ == nullptr || sim_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    Army* atk = find_army_mut(attacker_army_id);
    if (atk == nullptr || !atk->is_alive()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Ejército atacante inválido");
    }
    const Army* tgt = find_army(target_army_id);
    if (tgt == nullptr || !tgt->is_alive() || !are_nations_hostile(atk->owner_nation, tgt->owner_nation)) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Objetivo enemigo inválido");
    }
    atk->bombard_rounds_fired = 0;
    core::Error err = core::Error::ok();
    execute_bombard_salvo(*atk, tgt->location_province, target_army_id, true, sim_->current_time(), out_battle_id, &err);
    return err;
}

void MilitarySystem::handle_bombard_tick(
    const simulation::SimulationEvent& ev,
    simulation::WorldTime now) {
    const std::uint32_t army_id = static_cast<std::uint32_t>(ev.payload_a);
    const std::int64_t tok = ev.payload_b;
    Army* atk = find_army_mut(army_id);
    if (atk == nullptr || !atk->is_alive() || !atk->bombard_active || atk->bombard_token != tok) {
        return;
    }
    atk->bombard_event_id = simulation::kInvalidEventId;
    if (atk->state == OperationalState::InTransit ||
        atk->state == OperationalState::Retreating ||
        atk->active_battle_id != kInvalidMilitaryId) {
        stop_bombardment(army_id);
        return;
    }
    const std::uint16_t target_pid = atk->bombard_target_province;
    const std::uint32_t target_aid = atk->bombard_target_army_id;
    if (!execute_bombard_salvo(*atk, target_pid, target_aid, false, now, nullptr, nullptr)) {
        stop_bombardment(army_id);
    }
}

void MilitarySystem::run_auto_artillery_fire(simulation::WorldTime now) noexcept {
    if (world_ == nullptr || sim_ == nullptr) {
        return;
    }
    std::vector<std::uint32_t> shooters;
    for (const Army& a : armies_) {
        if (!a.is_alive() || a.domain == UnitDomain::Air) {
            continue;
        }
        if (a.active_battle_id != kInvalidMilitaryId || a.state == OperationalState::Retreating || a.bombard_active) {
            continue;
        }
        if (a.posture == CombatPosture::Passive) {
            continue;
        }
        const bool is_moving = (a.move_event_id != simulation::kInvalidEventId);
        if (is_moving && !(a.attack_move && a.posture == CombatPosture::Offensive)) {
            continue;
        }
        if (army_bombard_range_px(a.id) > 0.0f) {
            shooters.push_back(a.id);
        }
    }
    for (const std::uint32_t sid : shooters) {
        Army* atk = find_army_mut(sid);
        if (atk == nullptr || !atk->is_alive() || atk->bombard_active ||
            atk->active_battle_id != kInvalidMilitaryId) {
            continue;
        }
        const float max_r = army_bombard_range_px(atk->id);
        if (max_r <= 0.0f) continue;
        float ax = 0.0f, ay = 0.0f;
        army_world_position(*atk, now, ax, ay);

        std::uint32_t best_tid = kInvalidMilitaryId;
        std::uint16_t best_pid = world::kNoProvince;
        float best_dist = std::numeric_limits<float>::max();
        for (const Army& cand : armies_) {
            if (!cand.is_alive() || !are_nations_hostile(atk->owner_nation, cand.owner_nation)) {
                continue;
            }
            if (atk->domain == UnitDomain::Land && cand.domain == UnitDomain::Air &&
                cand.air_mission != AirMission::None) {
                continue;
            }
            float cx = 0.0f, cy = 0.0f;
            army_world_position(cand, now, cx, cy);
            const float d = std::hypot(cx - ax, cy - ay);
            if (d > max_r + 1.0f || d >= best_dist) {
                continue;
            }
            if (evaluate_ranged_bombard_strength(atk->id, d, cand.location_province).effective_attack > 0) {
                best_dist = d;
                best_tid = cand.id;
                best_pid = cand.location_province;
            }
        }
        if (best_tid != kInvalidMilitaryId) {
            const bool was_moving = (atk->move_event_id != simulation::kInvalidEventId);
            const bool was_atk_move = atk->attack_move;
            const std::uint16_t resume_dest = atk->destination_province;
            if (was_moving && was_atk_move && resume_dest != world::kNoProvince &&
                (atk->waypoints.empty() || atk->waypoints.front() != resume_dest)) {
                atk->waypoints.insert(atk->waypoints.begin(), resume_dest);
            }
            atk->bombard_rounds_fired = 0;
            if (execute_bombard_salvo(*atk, best_pid, best_tid, true, now, nullptr, nullptr) &&
                was_moving && was_atk_move) {
                ++diagnostics_.attack_moves_engaged;
                if (atk->bombard_active) {
                    atk->attack_move = true;
                } else if (atk->is_alive() && atk->active_battle_id == kInvalidMilitaryId) {
                    atk->attack_move = true;
                    if (!chain_next_waypoint_if_any(*atk, now)) {
                        atk->attack_move = false;
                        atk->destination_province = world::kNoProvince;
                    }
                }
            }
        }
    }
}

std::uint16_t MilitarySystem::find_friendly_retreat_province(const Army& army) const noexcept {
    if (world_ == nullptr) {
        return world::kNoProvince;
    }
    if (army.domain == UnitDomain::Naval) {
        if (army.naval_node_id == kInvalidNavalNode) {
            return world::kNoProvince;
        }
        float best_dist = std::numeric_limits<float>::max();
        std::uint16_t best_pid = world::kNoProvince;
        std::vector<std::uint32_t> tmp;
        for (std::uint16_t pid : world_->nations[army.owner_nation].provinces) {
            if (pid >= world_->provinces.size() || !world_->provinces[pid].is_coastal) continue;
            if (pid == army.location_province) continue;
            float d = 0.0f;
            if (naval_graph_.find_path_to_province(army.naval_node_id, pid, tmp, d) && d < best_dist) {
                best_dist = d;
                best_pid = pid;
            }
        }
        return best_pid;
    }
    if (army.location_province >= world_->provinces.size()) {
        return world::kNoProvince;
    }
    const world::Province& loc = world_->provinces[army.location_province];
    if (army.origin_province != army.location_province &&
        army.origin_province < world_->provinces.size() &&
        world_->provinces[army.origin_province].nation_id == army.owner_nation) {
        return army.origin_province;
    }
    for (const world::ProvinceNeighbor& nb : loc.neighbors) {
        if (nb.province_id >= world_->provinces.size()) continue;
        if (world_->provinces[nb.province_id].nation_id != army.owner_nation) continue;
        return nb.province_id;
    }
    return world::kNoProvince;
}

void MilitarySystem::resolve_post_battle_province_control(
    Army* winner,
    std::uint16_t province_id,
    std::uint32_t battle_id,
    simulation::WorldTime now,
    bool& out_captured,
    bool is_road_skirmish,
    float battle_x,
    float battle_y) noexcept {
    if (winner == nullptr || !winner->is_alive() || world_ == nullptr) {
        return;
    }
    if (winner->active_battle_id != kInvalidMilitaryId ||
        winner->state == OperationalState::Retreating) {
        return;
    }

    // 1. Si aún existen otros ejércitos enemigos vivos en el mismo punto/provincia, encadenar combate.
    if (province_id < world_->provinces.size() || winner->domain == UnitDomain::Naval) {
        const float skirmish_r2 =
            config_.road_contact_radius_px * config_.road_contact_radius_px;
        for (const Army& cand : armies_) {
            if (!cand.is_alive() || cand.id == winner->id) continue;
            if (cand.domain != winner->domain) continue;
            if (cand.state == OperationalState::Retreating ||
                cand.state == OperationalState::OutOfCombat) continue;
            if (!are_nations_hostile(winner->owner_nation, cand.owner_nation)) continue;
            const bool cand_in_transit =
                (cand.move_event_id != simulation::kInvalidEventId && cand.move_eta_time > cand.move_start_time);
            bool same_spot = false;
            if (winner->domain == UnitDomain::Naval) {
                float cx = 0.0f, cy = 0.0f;
                army_world_position(cand, now, cx, cy);
                const float ref_x = is_road_skirmish ? battle_x : winner->nav_x;
                const float ref_y = is_road_skirmish ? battle_y : winner->nav_y;
                const float dx = cx - ref_x;
                const float dy = cy - ref_y;
                same_spot = ((!cand_in_transit && !cand.has_naval_hold_pos &&
                              cand.naval_node_id == winner->naval_node_id &&
                              cand.naval_node_id != kInvalidNavalNode) ||
                             (dx * dx + dy * dy) <= 14.0f * 14.0f);
            } else if (is_road_skirmish) {
                float cx = 0.0f, cy = 0.0f;
                army_world_position(cand, now, cx, cy);
                const float dx = cx - battle_x;
                const float dy = cy - battle_y;
                same_spot = ((dx * dx + dy * dy) <= skirmish_r2);
            } else {
                same_spot = (!cand_in_transit && !cand.has_road_hold_pos && cand.location_province == province_id);
                if (!same_spot && cand.domain == UnitDomain::Land && province_id < world_->provinces.size()) {
                    float cx = 0.0f, cy = 0.0f;
                    army_world_position(cand, now, cx, cy);
                    const auto& pr = world_->provinces[province_id];
                    const float dx = cx - pr.center_x;
                    const float dy = cy - pr.center_y;
                    same_spot = ((dx * dx + dy * dy) <= skirmish_r2);
                }
            }
            if (same_spot && winner->domain == UnitDomain::Land) {
                // Proximidad física REAL entre ambos ejércitos: el punto de referencia
                // (centro de provincia o punto de la batalla previa) no basta para encadenar.
                float wx = 0.0f, wy = 0.0f, cxp = 0.0f, cyp = 0.0f;
                army_world_position(*winner, now, wx, wy);
                army_world_position(cand, now, cxp, cyp);
                const float ddx = cxp - wx;
                const float ddy = cyp - wy;
                if ((ddx * ddx + ddy * ddy) > skirmish_r2) {
                    continue;
                }
            }
            if (same_spot) {
                start_battle(winner->id, cand.id, province_id, now, false, is_road_skirmish, battle_x, battle_y);
                return;
            }
        }
    }

    // 2. Sin defensores enemigos restantes: capturar la provincia solo en centro de ciudad (no en escaramuza en ruta).
    // La postura Pasiva NO impide la captura: su propósito es evitar iniciar combates nuevos,
    // no negar la ocupación de territorio. Un ejército que gana una batalla captura la
    // provincia aunque esté en postura Pasiva (recuperación), para que no queden países
    // sin rematar ni territorio libre sin ocupar por culpa de la morale baja.
    if (!is_road_skirmish &&
        winner->domain == UnitDomain::Land &&
        province_id < world_->provinces.size() &&
        are_nations_hostile(winner->owner_nation, world_->provinces[province_id].nation_id)) {
        occupy_province(province_id, winner->owner_nation, winner->id, battle_id, now);
        winner->isolated = is_province_isolated(province_id, winner->owner_nation);
        out_captured = true;
    }

    // 3. Reanudar ruta restante o waypoints encadenados del vencedor.
    if (!winner->is_alive() || winner->active_battle_id != kInvalidMilitaryId) {
        return;
    }
    // Si otro combate sigue activo con este ejército (combate múltiple), mantenerlo anclado en él.
    for (const ActiveBattle& ob : active_battles_) {
        if (ob.attacker_army_id == winner->id || ob.defender_army_id == winner->id) {
            winner->active_battle_id = ob.battle_id;
            winner->state = OperationalState::InCombat;
            return;
        }
    }
    if (winner->move_event_id != simulation::kInvalidEventId) {
        return;
    }
    if (winner->domain == UnitDomain::Naval &&
        winner->naval_route_index + 1U < winner->naval_route.size()) {
        const NavalNode* cur_n = (winner->naval_node_id != kInvalidNavalNode)
                                     ? naval_graph_.node(winner->naval_node_id)
                                     : nullptr;
        if (cur_n == nullptr ||
            std::hypot(winner->nav_x - cur_n->x, winner->nav_y - cur_n->y) > 0.05f) {
            winner->has_naval_hold_pos = true;
        }
        schedule_next_move_hop(*winner, now);
    } else if (winner->route_index < winner->route.size()) {
        winner->sub_nodes.clear();
        winner->sub_node_index = 0;
        schedule_next_move_hop(*winner, now);
    } else {
        winner->sub_nodes.clear();
        winner->sub_node_index = 0;
        winner->route.clear();
        winner->naval_route.clear();
        if (!chain_next_waypoint_if_any(*winner, now)) {
            winner->attack_move = false;
            winner->destination_province = world::kNoProvince;
            run_auto_artillery_fire(now);
        }
    }
}

core::Error MilitarySystem::order_retreat(
    std::uint32_t army_id,
    std::uint16_t retreat_province) noexcept {
    Army* army = find_army_mut(army_id);
    if (army == nullptr || !army->is_alive()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Ejército no válido");
    }
    const std::uint16_t dest = (retreat_province != world::kNoProvince)
                                   ? retreat_province
                                   : find_friendly_retreat_province(*army);
    if (dest == world::kNoProvince || dest >= world_->provinces.size()) {
        return core::Error::make(core::ErrorCode::InvalidState, "No hay provincia aliada de retirada");
    }
    if (army->domain == UnitDomain::Naval && !world_->provinces[dest].is_coastal) {
        return core::Error::make(core::ErrorCode::InvalidState, "Retirada naval requiere costa");
    }

    bool had_battle = false;
    ActiveBattle closed_b = {};
    Army* other_victor = nullptr;
    bool was_attacker = false;

    if (army->active_battle_id != kInvalidMilitaryId) {
        const std::uint32_t bid = army->active_battle_id;
        for (std::size_t i = 0; i < active_battles_.size(); ++i) {
            if (active_battles_[i].battle_id == bid) {
                closed_b = active_battles_[i];
                was_attacker = (closed_b.attacker_army_id == army_id);
                other_victor = find_army_mut(was_attacker ? closed_b.defender_army_id : closed_b.attacker_army_id);
                if (other_victor != nullptr) {
                    other_victor->active_battle_id = kInvalidMilitaryId;
                    if (other_victor->is_alive()) {
                        other_victor->state = OperationalState::Active;
                        other_victor->morale = clamp_i32(other_victor->morale + config_.victory_morale_gain, 0, 100);
                    }
                }
                if (closed_b.next_event_id != simulation::kInvalidEventId && sim_ != nullptr) {
                    sim_->cancel_event(closed_b.next_event_id);
                    closed_b.next_event_id = simulation::kInvalidEventId;
                }
                active_battles_.erase(active_battles_.begin() + static_cast<std::ptrdiff_t>(i));
                had_battle = true;
                break;
            }
        }
        army->active_battle_id = kInvalidMilitaryId;
    }

    cancel_pending_delay(*army);
    stop_bombardment(army_id);
    cancel_move_order(army_id);
    if (army->amphibious_state == AmphibiousState::Landing ||
        army->amphibious_state == AmphibiousState::PreparingLanding ||
        army->amphibious_state == AmphibiousState::PreparingEmbark) {
        cancel_amphibious_operation(army_id);
    }
    army->morale = clamp_i32(army->morale - 6, 0, 100);
    army->organization = clamp_i32(army->organization - 10, 0, 100);
    army->origin_province = army->location_province;
    army->destination_province = dest;
    army->sub_nodes.clear();
    army->sub_node_index = 0;
    if (army->domain == UnitDomain::Naval) {
        // Preservar posición exacta en alta mar antes de iniciar retirada (evita teletransporte al nodo naval).
        float ret_x = army->nav_x, ret_y = army->nav_y;
        army_world_position(*army, sim_->current_time(), ret_x, ret_y);
        army->nav_x = ret_x;
        army->nav_y = ret_y;
        army->has_naval_hold_pos = true;
        std::vector<std::uint32_t> nodes;
        float dist = 0.0f;
        if (!naval_graph_.find_path_to_province(army->naval_node_id, dest, nodes, dist) || nodes.size() < 2U) {
            return core::Error::make(core::ErrorCode::InvalidState,
                                     "Sin ruta marítima disponible para la retirada naval");
        }
        army->route.clear();
        army->route_index = 0;
        army->naval_route = std::move(nodes);
        army->naval_route_index = 0;
    } else {
        army->route = {dest};
        army->route_index = 0;
    }
    army->state = OperationalState::Retreating;
    schedule_next_move_hop(*army, sim_->current_time());
    ++diagnostics_.retreats_triggered;

    if (had_battle) {
        bool captured = false;
        resolve_post_battle_province_control(
            other_victor,
            closed_b.province_id,
            closed_b.battle_id,
            sim_->current_time(),
            captured,
            closed_b.is_road_skirmish,
            closed_b.battle_x,
            closed_b.battle_y);

        BattleReport rep = {};
        rep.battle_id = closed_b.battle_id;
        rep.province_id = closed_b.province_id;
        rep.target_province_id = closed_b.province_id;
        rep.domain = closed_b.domain;
        rep.attacker_nation = closed_b.attacker_nation;
        rep.defender_nation = closed_b.defender_nation;
        rep.attacker_army_id = closed_b.attacker_army_id;
        rep.defender_army_id = closed_b.defender_army_id;
        rep.start_time = closed_b.start_time;
        rep.end_time = sim_->current_time();
        rep.rounds = closed_b.rounds;
        rep.terrain = closed_b.terrain;
        rep.defender_bonus_pct = closed_b.defender_bonus_pct;
        rep.attacker_morale_start = closed_b.attacker_morale_start;
        rep.defender_morale_start = closed_b.defender_morale_start;
        rep.attacker_losses = closed_b.attacker_losses;
        rep.defender_losses = closed_b.defender_losses;
        for (std::size_t k = 0; k < kUnitTypeCount; ++k) {
            rep.attacker_total_lost += closed_b.attacker_losses[k];
            rep.defender_total_lost += closed_b.defender_losses[k];
        }
        rep.outcome = was_attacker ? BattleOutcome::AttackerRetreat : BattleOutcome::DefenderRetreat;
        rep.province_captured = captured;
        record_battle_report(rep);
        sync_all_nation_upkeep();
        ++diagnostics_.battles_finished;
    }

    set_status_message("%s se retira hacia %s.",
                       army->name.c_str(),
                       world_->provinces[dest].name.c_str());
    return core::Error::ok();
}

// ============================================================================
// Despacho de eventos discretos
// ============================================================================

void MilitarySystem::handle_production_complete(
    const simulation::SimulationEvent& ev,
    simulation::WorldTime /*now*/) {
    const std::uint32_t oid = static_cast<std::uint32_t>(ev.payload_a);
    for (std::size_t i = 0; i < production_orders_.size(); ++i) {
        if (production_orders_[i].order_id == oid) {
            const ProductionOrder ord = production_orders_[i];
            production_orders_.erase(production_orders_.begin() + static_cast<std::ptrdiff_t>(i));
            if (world_ == nullptr || ord.nation_id >= world_->nations.size() ||
                ord.province_id >= world_->provinces.size() ||
                world_->provinces[ord.province_id].nation_id != ord.nation_id ||
                world_->nations[ord.nation_id].provinces.empty()) {
                return;
            }
            // Solo agrupar con un ejército estacionado en ciudad e inactivo (nunca con unidades en marcha/espera/combate/ruta).
            std::uint32_t target_id = kInvalidMilitaryId;
            const UnitDomain dom = unit_def(config_, ord.unit_type).domain;
            for (const Army& a : armies_) {
                if (a.is_alive() && a.owner_nation == ord.nation_id &&
                    a.location_province == ord.province_id && a.domain == dom &&
                    a.state == OperationalState::Active &&
                    a.route.empty() && a.naval_route.empty() &&
                    !a.has_road_hold_pos && !a.has_border_cross &&
                    a.move_event_id == simulation::kInvalidEventId &&
                    a.delay_event_id == simulation::kInvalidEventId &&
                    !a.bombard_active &&
                    a.active_battle_id == kInvalidMilitaryId &&
                    a.amphibious_state == AmphibiousState::None) {
                    target_id = a.id;
                    break;
                }
            }
            std::uint32_t spawned_id = kInvalidMilitaryId;
            if (spawn_units_direct(ord.nation_id, ord.province_id, ord.unit_type, ord.quantity, &spawned_id).is_ok()) {
                if (target_id != kInvalidMilitaryId && spawned_id != kInvalidMilitaryId) {
                    merge_armies(target_id, spawned_id);
                }
                set_status_message("Reclutamiento completado: %d %s.",
                                   ord.quantity, unit_def(config_, ord.unit_type).name_es);
            }
            return;
        }
    }
}

void MilitarySystem::start_battle(
    std::uint32_t attacker_army_id,
    std::uint32_t defender_army_id,
    std::uint16_t province_id,
    simulation::WorldTime now,
    bool is_amphibious_assault,
    bool is_road_skirmish,
    float battle_x,
    float battle_y) {
    Army* atk = find_army_mut(attacker_army_id);
    Army* def = find_army_mut(defender_army_id);
    if (atk == nullptr || def == nullptr || !atk->is_alive() || !def->is_alive()) {
        return;
    }
    if (def->amphibious_state == AmphibiousState::PreparingEmbark) {
        cancel_amphibious_operation(def->id);
    }
    const TerrainModifier tm = terrain_modifier_for_province(province_id);

    ActiveBattle b = {};
    b.battle_id = next_battle_id_++;
    b.province_id = province_id;
    b.attacker_army_id = atk->id;
    b.defender_army_id = def->id;
    b.attacker_nation = atk->owner_nation;
    b.defender_nation = def->owner_nation;
    b.domain = atk->domain;
    b.terrain = (province_id < terrain_profile_.size())
                    ? terrain_profile_[province_id].primary_terrain
                    : TerrainType::Coast;
    b.defender_bonus_pct = tm.defender_power_pct - 100;
    b.rounds = 0;
    b.round_token = 1;
    b.start_time = now;
    b.attacker_morale_start = atk->morale;
    b.defender_morale_start = def->morale;
    b.is_amphibious_assault = is_amphibious_assault;
    b.target_is_landing = (def->amphibious_state == AmphibiousState::Landing ||
                           def->amphibious_state == AmphibiousState::PreparingLanding);
    b.is_road_skirmish = is_road_skirmish;
    b.battle_x = battle_x;
    b.battle_y = battle_y;
    if (!is_road_skirmish && world_ != nullptr && province_id < world_->provinces.size()) {
        b.battle_x = world_->provinces[province_id].center_x;
        b.battle_y = world_->provinces[province_id].center_y;
    }
    b.next_event_id = sim_->schedule_in(
        config_.combat_round_seconds,
        kMilitaryCombatTickEvent,
        kMilitarySubsystemId,
        30,
        static_cast<std::uint64_t>(b.battle_id),
        b.round_token,
        "Ronda de combate");

    // También cerrar cualquier batalla residual en la que alguno de los dos ya estuviera involucrado
    // no es deseable si no aplica; en cambio, capturar su posición real antes de reasignar active_battle_id.
    atk->active_battle_id = b.battle_id;
    def->active_battle_id = b.battle_id;
    cancel_pending_delay(*atk);
    cancel_pending_delay(*def);
    cancel_border_and_contact_events(*atk);
    cancel_border_and_contact_events(*def);
    stop_bombardment(atk->id);
    stop_bombardment(def->id);
    stop_forced_march_internal(*atk);
    stop_forced_march_internal(*def);
    atk->state = OperationalState::InCombat;
    def->state = OperationalState::InCombat;
    auto capture_live_pos = [&](Army& u) {
        if (u.domain == UnitDomain::Naval) {
            const bool was_moving = (u.move_event_id != simulation::kInvalidEventId);
            float ux = u.nav_x, uy = u.nav_y;
            army_world_position(u, now, ux, uy);
            u.nav_x = ux;
            u.nav_y = uy;
            const NavalNode* cur_n = (u.naval_node_id != kInvalidNavalNode)
                                         ? naval_graph_.node(u.naval_node_id)
                                         : nullptr;
            if (cur_n == nullptr || std::hypot(ux - cur_n->x, uy - cur_n->y) > 0.05f) {
                u.has_naval_hold_pos = true;
                if (was_moving && u.naval_route_index + 1U < u.naval_route.size()) {
                    u.naval_edge_u = u.naval_route[u.naval_route_index];
                    u.naval_edge_v = u.naval_route[u.naval_route_index + 1U];
                }
            } else {
                u.has_naval_hold_pos = false;
            }
        } else if (u.domain == UnitDomain::Land && !u.has_road_hold_pos) {
            const bool was_moving = (u.move_event_id != simulation::kInvalidEventId);
            if (was_moving || is_road_skirmish) {
                float ux = 0.0f, uy = 0.0f;
                army_world_position(u, now, ux, uy);
                bool off_center = true;
                if (world_ != nullptr && u.location_province < world_->provinces.size()) {
                    const auto& lp = world_->provinces[u.location_province];
                    off_center = (std::hypot(ux - lp.center_x, uy - lp.center_y) > 0.05f);
                }
                if (off_center) {
                    u.has_road_hold_pos = true;
                    u.road_hold_x = ux;
                    u.road_hold_y = uy;
                    if (was_moving && u.route_index < u.route.size() &&
                        u.route[u.route_index] != u.location_province) {
                        u.road_edge_u = u.location_province;
                        u.road_edge_v = u.route[u.route_index];
                    } else {
                        infer_road_edge_for_point(u, ux, uy, u.road_edge_u, u.road_edge_v);
                    }
                }
            }
        }
    };
    capture_live_pos(*atk);
    capture_live_pos(*def);
    if (atk->move_event_id != simulation::kInvalidEventId) {
        sim_->cancel_event(atk->move_event_id);
        atk->move_event_id = simulation::kInvalidEventId;
    }
    if (def->move_event_id != simulation::kInvalidEventId) {
        sim_->cancel_event(def->move_event_id);
        def->move_event_id = simulation::kInvalidEventId;
    }

    active_battles_.push_back(b);
    ++diagnostics_.battles_started;
    set_status_message("%s en %s (%s vs %s).",
                       is_road_skirmish ? "Escaramuza en ruta" : "Combate iniciado",
                       (province_id < world_->provinces.size()) ? world_->provinces[province_id].name.c_str() : "alta mar",
                       atk->name.c_str(),
                       def->name.c_str());
}

void MilitarySystem::handle_move_arrive(
    const simulation::SimulationEvent& ev,
    simulation::WorldTime now) {
    const std::uint32_t army_id = static_cast<std::uint32_t>(ev.payload_a);
    const std::int64_t token = ev.payload_b;
    Army* army = find_army_mut(army_id);
    if (army == nullptr || !army->is_alive() || army->move_token != token) {
        return;
    }
    army->move_event_id = simulation::kInvalidEventId;

    if (army->domain == UnitDomain::Naval) {
        if (army->naval_route_index + 1U >= army->naval_route.size()) {
            army->state = OperationalState::Active;
            return;
        }
        const bool arrived_at_edge_goal =
            (army->naval_route_index + 2U == army->naval_route.size()) && army->has_naval_goal_pos;
        if (arrived_at_edge_goal) {
            const float gx = army->naval_goal_x;
            const float gy = army->naval_goal_y;
            const std::uint32_t gu = army->naval_goal_edge_u;
            const std::uint32_t gv = army->naval_goal_edge_v;
            const NavalNode* nu = (gu != kInvalidNavalNode) ? naval_graph_.node(gu) : nullptr;
            const NavalNode* nv = (gv != kInvalidNavalNode) ? naval_graph_.node(gv) : nullptr;
            army->origin_province = army->location_province;
            army->nav_x = gx;
            army->nav_y = gy;
            army->hop_start_x = gx;
            army->hop_start_y = gy;
            army->hop_end_x = gx;
            army->hop_end_y = gy;
            army->has_naval_hold_pos = true;
            army->naval_edge_u = gu;
            army->naval_edge_v = gv;
            army->has_naval_goal_pos = false;
            army->naval_goal_edge_u = kInvalidNavalNode;
            army->naval_goal_edge_v = kInvalidNavalNode;
            if (nu != nullptr && nv != nullptr) {
                const float du = std::hypot(gx - nu->x, gy - nu->y);
                const float dv = std::hypot(gx - nv->x, gy - nv->y);
                army->naval_node_id = (du <= dv) ? gu : gv;
            }
            army->location_province = world::kNoProvince;
            army->isolated = false;
            army->naval_route.clear();
            army->naval_route_index = 0;

            std::uint32_t enemy_id = kInvalidMilitaryId;
            for (const Army& cand : armies_) {
                if (cand.is_alive() && cand.id != army->id &&
                    are_nations_hostile(army->owner_nation, cand.owner_nation) &&
                    cand.domain == UnitDomain::Naval &&
                    cand.active_battle_id == kInvalidMilitaryId) {
                    float cx = 0.0f, cy = 0.0f;
                    army_world_position(cand, now, cx, cy);
                    const float dx = cx - army->nav_x;
                    const float dy = cy - army->nav_y;
                    if ((dx * dx + dy * dy) <= 14.0f * 14.0f) {
                        enemy_id = cand.id;
                        break;
                    }
                }
            }
            if (enemy_id != kInvalidMilitaryId && army->state != OperationalState::Retreating) {
                start_battle(army->id, enemy_id, world::kNoProvince, now, false, true, gx, gy);
                return;
            }
            army->attack_move = false;
            army->destination_province = world::kNoProvince;
            army->state = OperationalState::Active;
            ++diagnostics_.moves_completed;
            run_auto_artillery_fire(now);
            set_status_message("%s se detuvo en ruta marítima.", army->name.c_str());
            return;
        }

        ++army->naval_route_index;
        const std::uint32_t arrived_node_id = army->naval_route[army->naval_route_index];
        const NavalNode* node = naval_graph_.node(arrived_node_id);
        if (node == nullptr) {
            army->naval_route.clear();
            army->naval_route_index = 0;
            army->state = OperationalState::Active;
            return;
        }
        army->origin_province = army->location_province;
        army->naval_node_id = arrived_node_id;
        army->nav_x = node->x;
        army->nav_y = node->y;
        army->hop_start_x = node->x;
        army->hop_start_y = node->y;
        army->hop_end_x = node->x;
        army->hop_end_y = node->y;
        army->has_naval_hold_pos = false;
        army->naval_edge_u = kInvalidNavalNode;
        army->naval_edge_v = kInvalidNavalNode;
        army->location_province = node->province_id; // kNoProvince en alta mar
        army->isolated = false;

        // Combate naval únicamente si otra flota enemiga está detenida en el mismo nodo o a <= 14px reales sobre agua.
        std::uint32_t enemy_id = kInvalidMilitaryId;
        bool naval_enemy_moving = false;
        float naval_meet_x = army->nav_x;
        float naval_meet_y = army->nav_y;
        for (const Army& cand : armies_) {
            if (cand.is_alive() && cand.id != army->id &&
                are_nations_hostile(army->owner_nation, cand.owner_nation) &&
                cand.domain == UnitDomain::Naval &&
                cand.active_battle_id == kInvalidMilitaryId) {
                const bool cand_in_transit =
                    (cand.move_event_id != simulation::kInvalidEventId && cand.move_eta_time > cand.move_start_time);
                float cx = 0.0f, cy = 0.0f;
                army_world_position(cand, now, cx, cy);
                const float dx = cx - army->nav_x;
                const float dy = cy - army->nav_y;
                const bool at_node = (!cand_in_transit && !cand.has_naval_hold_pos && cand.naval_node_id == arrived_node_id);
                const bool physically_close = ((dx * dx + dy * dy) <= 14.0f * 14.0f);
                if (at_node || physically_close) {
                    enemy_id = cand.id;
                    naval_enemy_moving = cand_in_transit;
                    if (cand_in_transit && !at_node) {
                        naval_meet_x = (army->nav_x + cx) * 0.5f;
                        naval_meet_y = (army->nav_y + cy) * 0.5f;
                    }
                    break;
                }
            }
        }
        if (enemy_id != kInvalidMilitaryId && army->state != OperationalState::Retreating) {
            if (naval_enemy_moving) {
                army->has_naval_hold_pos = true;
                if (Army* ec = find_army_mut(enemy_id)) {
                    float ex0 = ec->nav_x, ey0 = ec->nav_y;
                    army_world_position(*ec, now, ex0, ey0);
                    ec->nav_x = ex0;
                    ec->nav_y = ey0;
                    ec->has_naval_hold_pos = true;
                }
                start_battle(army->id, enemy_id, node->province_id, now, false, true, naval_meet_x, naval_meet_y);
            } else {
                start_battle(army->id, enemy_id, node->province_id, now);
            }
            return;
        }

        if (army->naval_route_index + 1U < army->naval_route.size()) {
            schedule_next_move_hop(*army, now);
        } else {
            army->naval_route.clear();
            army->naval_route_index = 0;
            if (army->auto_disembark_pending && army->auto_disembark_province != world::kNoProvince) {
                const std::uint16_t dp = army->auto_disembark_province;
                army->auto_disembark_pending = false;
                army->attack_move = false;
                army->destination_province = world::kNoProvince;
                army->state = OperationalState::Active;
                ++diagnostics_.moves_completed;
                if (order_disembark(army->id, dp, 0, UnitType::Infantry, 0).is_ok()) {
                    return;
                }
            }
            if (chain_next_waypoint_if_any(*army, now)) {
                return;
            }
            army->attack_move = false;
            army->destination_province = world::kNoProvince;
            army->state = OperationalState::Active;
            ++diagnostics_.moves_completed;
            run_auto_artillery_fire(now);
            if (node->province_id != world::kNoProvince && node->province_id < world_->provinces.size()) {
                set_status_message("%s atracó en puerto de %s.",
                                   army->name.c_str(),
                                   world_->provinces[node->province_id].name.c_str());
            } else {
                set_status_message("%s alcanzó zona marítima #%u.",
                                   army->name.c_str(),
                                   static_cast<unsigned>(node->sea_zone_id));
            }
        }
        return;
    }

    if (army->route_index >= army->route.size()) {
        army->sub_nodes.clear();
        army->sub_node_index = 0;
        army->has_border_cross = false;
        army->has_road_hold_pos = false;
        army->road_edge_u = world::kNoProvince;
        army->road_edge_v = world::kNoProvince;
        army->has_road_goal_pos = false;
        army->road_goal_province = world::kNoProvince;
        army->road_goal_edge_u = world::kNoProvince;
        army->road_goal_edge_v = world::kNoProvince;
        cancel_border_and_contact_events(*army);
        army->state = OperationalState::Active;
        return;
    }

    const std::uint16_t arrived_pid = army->route[army->route_index];
    const bool stopped_at_road_point =
        (army->route_index + 1U == army->route.size()) && army->has_road_goal_pos;
    const std::uint16_t final_pid =
        (stopped_at_road_point && army->road_goal_province < world_->provinces.size())
            ? army->road_goal_province
            : arrived_pid;

    army->sub_nodes.clear();
    army->sub_node_index = 0;
    army->has_border_cross = false;
    cancel_border_and_contact_events(*army);

    if (stopped_at_road_point) {
        army->road_hold_x = army->road_goal_x;
        army->road_hold_y = army->road_goal_y;
        army->has_road_hold_pos = true;
        army->road_edge_u = army->road_goal_edge_u;
        army->road_edge_v = army->road_goal_edge_v;
        if (army->road_edge_u == world::kNoProvince || army->road_edge_v == world::kNoProvince) {
            infer_road_edge_for_point(*army, army->road_hold_x, army->road_hold_y, army->road_edge_u, army->road_edge_v);
        }
        army->has_road_goal_pos = false;
        army->road_goal_province = world::kNoProvince;
        army->road_goal_edge_u = world::kNoProvince;
        army->road_goal_edge_v = world::kNoProvince;
    } else {
        army->has_road_hold_pos = false;
        army->road_edge_u = world::kNoProvince;
        army->road_edge_v = world::kNoProvince;
    }

    if (army->location_province != final_pid) {
        army->origin_province = army->location_province;
        army->location_province = final_pid;
    }
    ++army->route_index;
    army->isolated = is_province_isolated(final_pid, army->owner_nation);

    if (army->domain == UnitDomain::Land && army->state != OperationalState::Retreating) {
        trigger_neutral_trespass_if_needed(army->owner_nation, final_pid);
    }

    if (army->state != OperationalState::Retreating && join_active_battle_or_engage(*army, final_pid, now)) {
        return;
    }

    bool near_city_center = !stopped_at_road_point;
    if (stopped_at_road_point && world_ != nullptr && final_pid < world_->provinces.size()) {
        const auto& fp = world_->provinces[final_pid];
        const float r_city = config_.road_contact_radius_px;
        const float dx = army->road_hold_x - fp.center_x;
        const float dy = army->road_hold_y - fp.center_y;
        near_city_center = ((dx * dx + dy * dy) <= r_city * r_city);
    }

    // Detectar si existe ejército enemigo del mismo dominio físicamente en el punto alcanzado.
    // Los ejércitos en tránsito que ya se están alejando de la ciudad no se teletransportan de vuelta al centro.
    std::uint32_t enemy_id = kInvalidMilitaryId;
    bool enemy_caught_moving = false;
    float meet_x = stopped_at_road_point ? army->road_hold_x : 0.0f;
    float meet_y = stopped_at_road_point ? army->road_hold_y : 0.0f;
    if (world_ != nullptr && final_pid < world_->provinces.size()) {
        const float hit_r2 = config_.road_contact_radius_px * config_.road_contact_radius_px;
        const float ref_x = stopped_at_road_point ? army->road_hold_x : world_->provinces[final_pid].center_x;
        const float ref_y = stopped_at_road_point ? army->road_hold_y : world_->provinces[final_pid].center_y;
        meet_x = ref_x;
        meet_y = ref_y;
        for (const Army& cand : armies_) {
            if (!cand.is_alive() || cand.id == army->id ||
                !are_nations_hostile(army->owner_nation, cand.owner_nation) ||
                cand.domain != army->domain ||
                cand.state == OperationalState::Retreating) {
                continue;
            }
            const bool cand_in_transit =
                (cand.move_event_id != simulation::kInvalidEventId && cand.move_eta_time > cand.move_start_time);
            bool hit = (!stopped_at_road_point && !cand_in_transit && !cand.has_road_hold_pos &&
                        cand.location_province == final_pid);
            float cx = ref_x, cy = ref_y;
            if (!hit && cand.domain == UnitDomain::Land) {
                army_world_position(cand, now, cx, cy);
                const float dx = cx - ref_x;
                const float dy = cy - ref_y;
                if ((dx * dx + dy * dy) <= hit_r2) {
                    hit = true;
                }
            }
            if (hit) {
                enemy_id = cand.id;
                enemy_caught_moving = (cand_in_transit && !stopped_at_road_point);
                if (enemy_caught_moving) {
                    meet_x = (ref_x + cx) * 0.5f;
                    meet_y = (ref_y + cy) * 0.5f;
                }
                break;
            }
        }
    }

    const bool avoid_engagement = (army->posture == CombatPosture::Passive && !army->attack_move);
    if (enemy_id != kInvalidMilitaryId && army->state != OperationalState::Retreating && !avoid_engagement) {
        if (army->attack_move) {
            ++diagnostics_.attack_moves_engaged;
        }
        const bool fight_as_skirmish = stopped_at_road_point || enemy_caught_moving;
        if (enemy_caught_moving) {
            // Mantener cada ejército en su propia posición real sin teletransportarlo al punto medio.
            if (Army* ec = find_army_mut(enemy_id)) {
                float ex0 = 0.0f, ey0 = 0.0f;
                army_world_position(*ec, now, ex0, ey0);
                ec->has_road_hold_pos = true;
                ec->road_hold_x = ex0;
                ec->road_hold_y = ey0;
            }
        }
        start_battle(army->id, enemy_id, final_pid, now,
                     /*is_amphibious_assault=*/false,
                     /*is_road_skirmish=*/fight_as_skirmish,
                     fight_as_skirmish ? meet_x : 0.0f,
                     fight_as_skirmish ? meet_y : 0.0f);
        return;
    }

    // Un ejército en postura Pasiva evita INICIAR combate, pero NO debe atravesar
    // posiciones enemigas: queda BLOQUEADO en el punto de contacto y espera a que
    // el obstáculo desapareci. Antes se omitía el combate y se continuaba el
    // movimiento (schedule_next_move_hop), lo que permitía que un ejército pasivo
    // cruzara una batalla activa y siguiera hacia territorio enemigo desprotegido.
    if (avoid_engagement && enemy_id != kInvalidMilitaryId &&
        army->state != OperationalState::Retreating && army->domain == UnitDomain::Land) {
        army->has_road_hold_pos = true;
        army->road_hold_x = meet_x;
        army->road_hold_y = meet_y;
        army->road_edge_u = world::kNoProvince;
        army->road_edge_v = world::kNoProvince;
        infer_road_edge_for_point(*army, meet_x, meet_y, army->road_edge_u, army->road_edge_v);
        stop_forced_march_internal(*army);
        army->route.clear();
        army->route_index = 0;
        army->attack_move = false;
        army->destination_province = world::kNoProvince;
        army->state = OperationalState::Active;
        cancel_border_and_contact_events(*army);
        ++diagnostics_.moves_completed;
        set_status_message("%s (pasivo) se detuvo al encontrar enemigo en %s.",
                           army->name.c_str(),
                           (final_pid < world_->provinces.size())
                               ? world_->provinces[final_pid].name.c_str() : "?");
        return;
    }

    // Si es fuerza terrestre y alcanzó el centro de una ciudad enemiga SIN defensores presentes, ocupar territorio.
    // La postura Pasiva NO impide la captura al llegar: solo evita INICIAR combates nuevos.
    // Si la provincia está vacía (enemy_id == kInvalidMilitaryId), un ejército Pasivo debe ocuparla
    // (es territorio libre sin tomar); si hay un enemigo en el punto, no captura ni pelea (Pasiva).
    if (army->domain == UnitDomain::Land &&
        near_city_center &&
        enemy_id == kInvalidMilitaryId &&
        are_nations_hostile(army->owner_nation, world_->provinces[final_pid].nation_id) &&
        army->state != OperationalState::Retreating) {
        occupy_province(final_pid, army->owner_nation, army->id, kInvalidMilitaryId, now);
        army->isolated = is_province_isolated(final_pid, army->owner_nation);
    }

    if (army->route_index < army->route.size()) {
        schedule_next_move_hop(*army, now);
    } else {
        stop_forced_march_internal(*army);
        army->route.clear();
        army->route_index = 0;
        if (army->auto_embark_pending && army->auto_embark_from_node != kInvalidNavalNode &&
            army->auto_embark_to_node != kInvalidNavalNode) {
            const std::uint16_t e_pid = army->location_province;
            const std::uint32_t e_node = army->auto_embark_from_node;
            const std::uint32_t t_node = army->auto_embark_to_node;
            const std::uint16_t d_pid = army->auto_embark_dest_province;
            const std::uint16_t f_pid = army->auto_embark_final_province;
            clear_auto_embark_pending(*army);
            army->attack_move = false;
            army->destination_province = world::kNoProvince;
            army->state = OperationalState::Active;
            if (start_auto_embark(*army, e_pid, e_node, t_node, d_pid, f_pid).is_ok()) {
                return;
            }
        }
        if (chain_next_waypoint_if_any(*army, now)) {
            return;
        }
        army->attack_move = false;
        army->destination_province = world::kNoProvince;
        army->state = OperationalState::Active;
        ++diagnostics_.moves_completed;
        run_auto_artillery_fire(now);
        if (stopped_at_road_point) {
            set_status_message("%s se detuvo en carretera (%s).",
                               army->name.c_str(),
                               world_->provinces[final_pid].name.c_str());
        } else {
            set_status_message("%s llegó a %s.",
                               army->name.c_str(),
                               world_->provinces[final_pid].name.c_str());
        }
    }
}

void MilitarySystem::apply_damage_to_army(
    Army& army,
    std::int32_t total_damage,
    std::array<std::int32_t, kUnitTypeCount>& out_losses) noexcept {
    if (total_damage <= 0 || !army.is_alive()) {
        return;
    }
    const std::int32_t total_hp = std::max<std::int32_t>(1, army.total_hp());
    std::int32_t remaining = total_damage;

    for (std::size_t i = 0; i < army.units.size() && remaining > 0; ++i) {
        UnitGroup& g = army.units[i];
        if (g.quantity <= 0 || g.hp_total <= 0) {
            continue;
        }
        const std::int32_t share = (i + 1U == army.units.size())
                                       ? remaining
                                       : std::max<std::int32_t>(1, static_cast<std::int32_t>(
                                             (static_cast<std::int64_t>(total_damage) * g.hp_total) / total_hp));
        const std::int32_t applied = std::min(g.hp_total, share);
        g.hp_total -= applied;
        remaining -= applied;

        const std::int32_t max_hp = std::max<std::int32_t>(1, unit_def(config_, g.type).max_hp);
        const std::int32_t alive_qty = (g.hp_total <= 0) ? 0 : (g.hp_total + max_hp - 1) / max_hp;
        const std::int32_t lost = std::max<std::int32_t>(0, g.quantity - alive_qty);
        if (lost > 0) {
            g.quantity = alive_qty;
            out_losses[static_cast<std::size_t>(g.type)] += lost;
            army.total_losses += lost;
            diagnostics_.total_units_destroyed += static_cast<std::uint64_t>(lost);
        }
    }
    cleanup_destroyed_units(army);
    if (!army.is_alive()) {
        army.state = OperationalState::Destroyed;
        army.active_battle_id = kInvalidMilitaryId;
        handle_general_on_army_lost(army, (sim_ != nullptr) ? sim_->current_time() : 0);
    }
}

void MilitarySystem::cleanup_destroyed_units(Army& army) noexcept {
    army.units.erase(
        std::remove_if(army.units.begin(), army.units.end(),
                       [](const UnitGroup& g) { return g.quantity <= 0 || g.hp_total <= 0; }),
        army.units.end());
}

void MilitarySystem::handle_combat_tick(
    const simulation::SimulationEvent& ev,
    simulation::WorldTime now) {
    const std::uint32_t bid = static_cast<std::uint32_t>(ev.payload_a);
    const std::int64_t tok = ev.payload_b;

    std::size_t b_idx = active_battles_.size();
    for (std::size_t i = 0; i < active_battles_.size(); ++i) {
        if (active_battles_[i].battle_id == bid && active_battles_[i].round_token == tok) {
            b_idx = i;
            break;
        }
    }
    if (b_idx >= active_battles_.size()) {
        return;
    }

    ActiveBattle b = active_battles_[b_idx];
    Army* atk = find_army_mut(b.attacker_army_id);
    Army* def = find_army_mut(b.defender_army_id);
    if (atk == nullptr || def == nullptr || !atk->is_alive() || !def->is_alive()) {
        active_battles_.erase(active_battles_.begin() + static_cast<std::ptrdiff_t>(b_idx));
        Army* survivor = nullptr;
        if (atk != nullptr && atk->is_alive()) {
            atk->active_battle_id = kInvalidMilitaryId;
            atk->state = OperationalState::Active;
            survivor = atk;
        }
        if (def != nullptr && def->is_alive()) {
            def->active_battle_id = kInvalidMilitaryId;
            def->state = OperationalState::Active;
            if (survivor == nullptr) survivor = def;
        }
        if (survivor != nullptr) {
            bool dummy_cap = false;
            resolve_post_battle_province_control(
                survivor, b.province_id, b.battle_id, now, dummy_cap,
                b.is_road_skirmish, b.battle_x, b.battle_y);
        }
        return;
    }

    ++b.rounds;
    const ArmyStrengthBreakdown ab = evaluate_army_strength(atk->id, true, b.province_id);
    const ArmyStrengthBreakdown db = evaluate_army_strength(def->id, false, b.province_id);

    std::int32_t atk_eff = ab.effective_attack;
    std::int32_t def_eff = db.effective_defense;

    // Penalización anfibia al atacar costa defendida o isla.
    const ProvinceTerrainInfo* ti = province_terrain(b.province_id);
    if (b.is_amphibious_assault) {
        atk_eff = (atk_eff * config_.landing_attacker_power_pct) / 100;
    } else if (b.domain == UnitDomain::Land && ti != nullptr && (ti->flags & kTerrainIsland) != 0U) {
        atk_eff = (atk_eff * (100 - config_.amphibious_penalty_pct)) / 100;
    }
    // Ventajas antiaérea y antisubmarina.
    if (def->domain == UnitDomain::Air) {
        std::int32_t aa = 0;
        for (const UnitGroup& g : atk->units) aa = std::max(aa, unit_def(config_, g.type).air_attack_bonus_pct);
        atk_eff = (atk_eff * (100 + aa)) / 100;
    }
    if (army_is_submarine_only(*def)) {
        std::int32_t asw = 0;
        for (const UnitGroup& g : atk->units) asw = std::max(asw, unit_def(config_, g.type).anti_sub_bonus_pct);
        asw += army_general_skill_pct(*atk, GeneralSkillType::AntiSubmarinePct);
        atk_eff = (atk_eff * (100 + asw)) / 100;
    }
    if (army_is_submarine_only(*atk)) {
        std::int32_t asw = 0;
        for (const UnitGroup& g : def->units) asw = std::max(asw, unit_def(config_, g.type).anti_sub_bonus_pct);
        asw += army_general_skill_pct(*def, GeneralSkillType::AntiSubmarinePct);
        def_eff = (def_eff * (100 + asw)) / 100;
    }

    // Superioridad naval de buques de guerra frente a transportes sin escolta.
    const bool atk_vs_transport =
        (atk->domain == UnitDomain::Naval && def->domain == UnitDomain::Naval &&
         army_has_warship(*atk) && army_is_transport_only(*def));
    const bool def_vs_transport =
        (atk->domain == UnitDomain::Naval && def->domain == UnitDomain::Naval &&
         army_has_warship(*def) && army_is_transport_only(*atk));
    if (atk_vs_transport) {
        atk_eff = (atk_eff * 200) / 100;
    }
    if (def_vs_transport) {
        def_eff = (def_eff * 200) / 100;
    }

    const std::int32_t var_pct = config_.combat_variance_pct;
    const std::int32_t r_atk = static_cast<std::int32_t>(
        sim_->rng().next_bounded(static_cast<std::uint32_t>(var_pct * 2 + 1))) - var_pct;
    const std::int32_t r_def = static_cast<std::int32_t>(
        sim_->rng().next_bounded(static_cast<std::uint32_t>(var_pct * 2 + 1))) - var_pct;

    const std::int32_t atk_floor = def_vs_transport ? 1 : 2;
    const std::int32_t def_floor = atk_vs_transport ? 1 : 2;
    std::int32_t dmg_to_def = std::max<std::int32_t>(
        atk_floor, ((atk_eff * config_.damage_scale_pct) / 100 * (100 + r_atk)) / 100);
    const std::int32_t dmg_to_atk = std::max<std::int32_t>(
        def_floor, ((def_eff * config_.damage_scale_pct) / 100 * (100 + r_def)) / 100);

    if (b.target_is_landing) {
        dmg_to_def = (dmg_to_def * (100 + config_.landing_defender_vulnerability_pct)) / 100;
    }
    if (!b.is_road_skirmish && fortress_def_fn_ != nullptr && def->domain == UnitDomain::Land &&
        b.province_id < world_->provinces.size() &&
        def->owner_nation == world_->provinces[b.province_id].nation_id) {
        std::int32_t fort_red = std::clamp<std::int32_t>(fortress_def_fn_(fortress_def_ctx_, b.province_id), 0, 91);
        const std::int32_t siege_gen = army_general_skill_pct(*atk, GeneralSkillType::SiegeFortMitigation);
        if (siege_gen > 0) {
            fort_red = (fort_red * (100 - std::min<std::int32_t>(75, siege_gen))) / 100;
        }
        dmg_to_def = std::max<std::int32_t>(4, (dmg_to_def * (100 - fort_red)) / 100);
    }

    const bool def_had_cargo = def->is_carrying_troops();
    const bool atk_had_cargo = atk->is_carrying_troops();
    std::int32_t embarked_casualties = 0;

    apply_damage_to_army(*def, dmg_to_def, b.defender_losses);
    apply_damage_to_army(*atk, dmg_to_atk, b.attacker_losses);
    if (province_dmg_fn_ != nullptr && b.domain == UnitDomain::Land) {
        province_dmg_fn_(province_dmg_ctx_, b.province_id, dmg_to_def, now);
    }

    if (def_had_cargo) {
        if (!def->is_alive()) {
            cancel_ops_for_fleet(def->id);
            embarked_casualties += apply_sinking_casualties(
                *def, config_.sinking_cargo_loss_pct, b.province_id);
        } else {
            apply_damage_to_embarked_cargo(*def, dmg_to_def);
        }
    }
    if (atk_had_cargo) {
        if (!atk->is_alive()) {
            cancel_ops_for_fleet(atk->id);
            embarked_casualties += apply_sinking_casualties(
                *atk, config_.sinking_cargo_loss_pct, b.province_id);
        } else {
            apply_damage_to_embarked_cargo(*atk, dmg_to_atk);
        }
    }

    const std::int32_t atk_morale_drop =
        (atk_vs_transport && dmg_to_def >= dmg_to_atk * 3) ? 1 : config_.morale_loss_per_round;
    const std::int32_t def_morale_drop =
        (def_vs_transport && dmg_to_atk >= dmg_to_def * 3) ? 1 : config_.morale_loss_per_round;
    atk->morale = clamp_i32(atk->morale - atk_morale_drop - (atk->isolated ? config_.isolation_morale_penalty : 0), 0, 100);
    def->morale = clamp_i32(def->morale - def_morale_drop - (def->isolated ? config_.isolation_morale_penalty : 0), 0, 100);
    atk->organization = clamp_i32(atk->organization - 2, 0, 100);
    def->organization = clamp_i32(def->organization - 2, 0, 100);

    const std::int32_t def_retreat_thr = config_.retreat_morale_threshold +
        ((def->posture == CombatPosture::Passive) ? config_.posture_passive_retreat_bonus : 0);
    const std::int32_t atk_retreat_thr = config_.retreat_morale_threshold +
        ((atk->posture == CombatPosture::Passive) ? config_.posture_passive_retreat_bonus : 0);

    BattleOutcome outcome = BattleOutcome::Ongoing;
    if (!atk->is_alive() && !def->is_alive()) {
        outcome = BattleOutcome::MutualExhaustion;
    } else if (!def->is_alive()) {
        outcome = BattleOutcome::AttackerVictory;
    } else if (!atk->is_alive()) {
        outcome = BattleOutcome::DefenderVictory;
    } else if (def->morale <= def_retreat_thr &&
               find_friendly_retreat_province(*def) != world::kNoProvince) {
        // La moral crítica NO debe forzar retirada del defensor si está GANANDO el
        // combate (def_eff >= atk_eff): ganar elimina al atacante y sube la moral.
        // Retirar solo por moral baja sería irracional (misma guard que la IA en
        // ai_components.cpp ~4315, PR #25).
        const bool def_winning = (def_eff * 100) >= (atk_eff * 100);
        if (!def_winning) {
            outcome = BattleOutcome::DefenderRetreat;
        }
    } else if (atk->morale <= atk_retreat_thr &&
               find_friendly_retreat_province(*atk) != world::kNoProvince) {
        // La moral crítica NO debe forzar retirada del atacante si está GANANDO el
        // combate (atk_eff >= def_eff): ganar elimina al defensor y sube la moral.
        const bool atk_winning = (atk_eff * 100) >= (def_eff * 100);
        if (!atk_winning) {
            outcome = BattleOutcome::AttackerRetreat;
        }
    } else if (b.rounds >= 48) {
        outcome = BattleOutcome::MutualExhaustion;
    }

    if (outcome == BattleOutcome::Ongoing) {
        ++b.round_token;
        b.next_event_id = sim_->schedule_in(
            config_.combat_round_seconds,
            kMilitaryCombatTickEvent,
            kMilitarySubsystemId,
            30,
            static_cast<std::uint64_t>(b.battle_id),
            b.round_token,
            "Ronda de combate");
        active_battles_[b_idx] = b;
        return;
    }

    // Finalizar batalla y generar informe.
    atk->active_battle_id = kInvalidMilitaryId;
    def->active_battle_id = kInvalidMilitaryId;
    active_battles_.erase(active_battles_.begin() + static_cast<std::ptrdiff_t>(b_idx));

    if (atk->is_alive()) {
        atk->experience = clamp_i32(atk->experience + 2, 0, 100);
        for (UnitGroup& g : atk->units) g.experience = clamp_i32(g.experience + 2, 0, 100);
    }
    if (def->is_alive()) {
        def->experience = clamp_i32(def->experience + 2, 0, 100);
        for (UnitGroup& g : def->units) g.experience = clamp_i32(g.experience + 2, 0, 100);
    }

    bool captured = false;
    auto prepare_retreat_from_pos = [&](Army& u) {
        const bool was_moving = (u.move_event_id != simulation::kInvalidEventId);
        float ux = (u.domain == UnitDomain::Naval) ? u.nav_x : u.road_hold_x;
        float uy = (u.domain == UnitDomain::Naval) ? u.nav_y : u.road_hold_y;
        army_world_position(u, now, ux, uy);
        if (was_moving && sim_ != nullptr) {
            sim_->cancel_event(u.move_event_id);
            u.move_event_id = simulation::kInvalidEventId;
        }
        cancel_border_and_contact_events(u);
        if (u.domain == UnitDomain::Naval) {
            u.nav_x = ux;
            u.nav_y = uy;
            const NavalNode* cur_n = (u.naval_node_id != kInvalidNavalNode)
                                         ? naval_graph_.node(u.naval_node_id)
                                         : nullptr;
            u.has_naval_hold_pos = (cur_n == nullptr || std::hypot(ux - cur_n->x, uy - cur_n->y) > 0.05f);
        } else if (u.domain == UnitDomain::Land) {
            bool off_center = true;
            if (world_ != nullptr && u.location_province < world_->provinces.size()) {
                const auto& lp = world_->provinces[u.location_province];
                off_center = (std::hypot(ux - lp.center_x, uy - lp.center_y) > 0.05f);
            }
            if (off_center) {
                u.has_road_hold_pos = true;
                u.road_hold_x = ux;
                u.road_hold_y = uy;
                if (was_moving && u.route_index < u.route.size() &&
                    u.route[u.route_index] != u.location_province) {
                    u.road_edge_u = u.location_province;
                    u.road_edge_v = u.route[u.route_index];
                } else {
                    infer_road_edge_for_point(u, ux, uy, u.road_edge_u, u.road_edge_v);
                }
            }
        }
    };

    if (outcome == BattleOutcome::AttackerVictory || outcome == BattleOutcome::DefenderRetreat) {
        atk->morale = clamp_i32(atk->morale + config_.victory_morale_gain, 0, 100);
        if (atk->is_alive()) {
            atk->state = OperationalState::Active;
        }
        if (outcome == BattleOutcome::DefenderRetreat && def->is_alive()) {
            cancel_amphibious_operation(def->id);
            const std::uint16_t ret_pid = find_friendly_retreat_province(*def);
            if (ret_pid != world::kNoProvince) {
                prepare_retreat_from_pos(*def);
                def->origin_province = def->location_province;
                def->destination_province = ret_pid;
                def->sub_nodes.clear();
                def->sub_node_index = 0;
                if (def->domain == UnitDomain::Naval) {
                    std::vector<std::uint32_t> nodes;
                    float dist = 0.0f;
                    if (naval_graph_.find_path_to_province(def->naval_node_id, ret_pid, nodes, dist) &&
                        nodes.size() >= 2U) {
                        def->route.clear();
                        def->route_index = 0;
                        def->naval_route = std::move(nodes);
                        def->naval_route_index = 0;
                        def->state = OperationalState::Retreating;
                        schedule_next_move_hop(*def, now);
                        ++diagnostics_.retreats_triggered;
                    }
                } else {
                    def->route = {ret_pid};
                    def->route_index = 0;
                    def->state = OperationalState::Retreating;
                    schedule_next_move_hop(*def, now);
                    ++diagnostics_.retreats_triggered;
                }
            }
        }
        resolve_post_battle_province_control(
            atk, b.province_id, b.battle_id, now, captured, b.is_road_skirmish, b.battle_x, b.battle_y);
    } else if (outcome == BattleOutcome::DefenderVictory || outcome == BattleOutcome::AttackerRetreat) {
        def->morale = clamp_i32(def->morale + config_.victory_morale_gain, 0, 100);
        if (def->is_alive()) {
            def->state = OperationalState::Active;
        }
        if (outcome == BattleOutcome::AttackerRetreat && atk->is_alive()) {
            cancel_amphibious_operation(atk->id);
            const std::uint16_t ret_pid = find_friendly_retreat_province(*atk);
            if (ret_pid != world::kNoProvince) {
                prepare_retreat_from_pos(*atk);
                atk->origin_province = atk->location_province;
                atk->destination_province = ret_pid;
                atk->sub_nodes.clear();
                atk->sub_node_index = 0;
                if (atk->domain == UnitDomain::Naval) {
                    std::vector<std::uint32_t> nodes;
                    float dist = 0.0f;
                    if (naval_graph_.find_path_to_province(atk->naval_node_id, ret_pid, nodes, dist) &&
                        nodes.size() >= 2U) {
                        atk->route.clear();
                        atk->route_index = 0;
                        atk->naval_route = std::move(nodes);
                        atk->naval_route_index = 0;
                        atk->state = OperationalState::Retreating;
                        schedule_next_move_hop(*atk, now);
                        ++diagnostics_.retreats_triggered;
                    }
                } else {
                    atk->route = {ret_pid};
                    atk->route_index = 0;
                    atk->state = OperationalState::Retreating;
                    schedule_next_move_hop(*atk, now);
                    ++diagnostics_.retreats_triggered;
                }
            }
        }
        resolve_post_battle_province_control(
            def, b.province_id, b.battle_id, now, captured, b.is_road_skirmish, b.battle_x, b.battle_y);
    } else {
        if (atk->is_alive()) atk->state = OperationalState::OutOfCombat;
        if (def->is_alive()) def->state = OperationalState::OutOfCombat;
    }

    BattleReport rep = {};
    rep.battle_id = b.battle_id;
    rep.province_id = b.province_id;
    rep.target_province_id = b.province_id;
    rep.domain = b.domain;
    rep.attacker_nation = b.attacker_nation;
    rep.defender_nation = b.defender_nation;
    rep.attacker_army_id = b.attacker_army_id;
    rep.defender_army_id = b.defender_army_id;
    rep.start_time = b.start_time;
    rep.end_time = now;
    rep.rounds = b.rounds;
    rep.terrain = b.terrain;
    rep.defender_bonus_pct = b.defender_bonus_pct;
    rep.attacker_morale_start = b.attacker_morale_start;
    rep.defender_morale_start = b.defender_morale_start;
    rep.attacker_losses = b.attacker_losses;
    rep.defender_losses = b.defender_losses;
    for (std::size_t k = 0; k < kUnitTypeCount; ++k) {
        rep.attacker_total_lost += b.attacker_losses[k];
        rep.defender_total_lost += b.defender_losses[k];
    }
    rep.outcome = outcome;
    rep.province_captured = captured;
    rep.is_amphibious_assault = b.is_amphibious_assault;
    rep.embarked_casualties = embarked_casualties;

    const bool atk_won = (outcome == BattleOutcome::AttackerVictory || outcome == BattleOutcome::DefenderRetreat);
    const bool def_won = (outcome == BattleOutcome::DefenderVictory || outcome == BattleOutcome::AttackerRetreat);
    const std::int32_t battle_xp = std::clamp<std::int32_t>(20 + b.rounds * 6, 20, 120);
    if (atk->is_alive()) {
        award_general_xp(atk->id, atk_won ? (battle_xp + 25) : battle_xp, atk_won);
    }
    if (def->is_alive()) {
        award_general_xp(def->id, def_won ? (battle_xp + 25) : battle_xp, def_won);
    }

    record_battle_report(rep);
    sync_all_nation_upkeep();
    ++diagnostics_.battles_finished;
    set_status_message("%s en %s (%d r., %d/%d bajas).",
                       battle_outcome_es(outcome),
                       (b.province_id < world_->provinces.size()) ? world_->provinces[b.province_id].name.c_str() : "alta mar",
                       b.rounds,
                       rep.attacker_total_lost,
                       rep.defender_total_lost);
}

void MilitarySystem::occupy_province(
    std::uint16_t province_id,
    std::uint8_t new_owner,
    std::uint32_t army_id,
    std::uint32_t battle_id,
    simulation::WorldTime now) noexcept {
    if (world_ == nullptr || province_id >= world_->provinces.size() || new_owner >= world_->nations.size()) {
        return;
    }
    world::Province& prov = world_->provinces[province_id];
    const std::uint8_t prev_owner = prov.nation_id;
    if (prev_owner == new_owner) {
        return;
    }

    prov.nation_id = new_owner;
    if (prev_owner < world_->nations.size()) {
        auto& plist = world_->nations[prev_owner].provinces;
        plist.erase(std::remove(plist.begin(), plist.end(), province_id), plist.end());
    }
    auto& nlist = world_->nations[new_owner].provinces;
    if (std::find(nlist.begin(), nlist.end(), province_id) == nlist.end()) {
        nlist.push_back(province_id);
    }

    if (econ_ != nullptr) {
        econ_->transfer_province_owner(province_id, new_owner, now);
    }

    if (province_id < infra_.size()) {
        ProvinceInfrastructure& pi = infra_[province_id];
        if (pi.railroad_building) {
            if (pi.railroad_event_id != simulation::kInvalidEventId && sim_ != nullptr) {
                sim_->cancel_event(pi.railroad_event_id);
            }
            pi.railroad_building = false;
            pi.railroad_event_id = simulation::kInvalidEventId;
            ++pi.railroad_token;
        }
        if (pi.harbor_building) {
            if (pi.harbor_event_id != simulation::kInvalidEventId && sim_ != nullptr) {
                sim_->cancel_event(pi.harbor_event_id);
            }
            pi.harbor_building = false;
            pi.harbor_event_id = simulation::kInvalidEventId;
            ++pi.harbor_token;
        }
    }
    sync_all_nation_upkeep();
    if (province_capture_fn_ != nullptr) {
        province_capture_fn_(province_capture_ctx_, province_id, prev_owner, new_owner, now);
    }
    cancel_invalid_neutral_transits_to(province_id, new_owner);

    for (std::size_t i = production_orders_.size(); i > 0U; --i) {
        const ProductionOrder& po = production_orders_[i - 1U];
        if (po.province_id == province_id && po.nation_id == prev_owner) {
            if (sim_ != nullptr && po.event_id != simulation::kInvalidEventId) {
                sim_->cancel_event(po.event_id);
            }
            production_orders_.erase(production_orders_.begin() + static_cast<std::ptrdiff_t>(i - 1U));
        }
    }

    TerritoryChangeRecord rec = {};
    rec.change_id = next_change_id_++;
    rec.world_time = now;
    rec.province_id = province_id;
    rec.previous_owner = prev_owner;
    rec.new_owner = new_owner;
    rec.army_id = army_id;
    rec.battle_id = battle_id;
    record_territory_change(rec);

    ++diagnostics_.occupations_completed;
    map_dirty_ = true;
    set_status_message("Provincia %s ocupada por %s.",
                       prov.name.c_str(),
                       world_->nations[new_owner].name.c_str());

    if (prev_owner < world_->nations.size() && world_->nations[prev_owner].provinces.empty()) {
        eliminate_defeated_nation(prev_owner, new_owner, province_id, now);
    }
}

bool MilitarySystem::is_nation_eliminated(std::uint8_t nation_id) const noexcept {
    if (world_ == nullptr || nation_id >= world_->nations.size()) {
        return true;
    }
    return world_->nations[nation_id].provinces.empty();
}

const ConflictDefeatRecord* MilitarySystem::find_conflict_defeat(std::uint32_t defeat_id) const noexcept {
    for (const ConflictDefeatRecord& r : conflict_defeats_) {
        if (r.defeat_id == defeat_id) {
            return &r;
        }
    }
    return nullptr;
}

const ConflictDefeatRecord* MilitarySystem::pending_conflict_defeat_for(std::uint8_t victor_nation) const noexcept {
    for (const ConflictDefeatRecord& r : conflict_defeats_) {
        if (!r.spoils_resolved && r.victor_nation == victor_nation) {
            return &r;
        }
    }
    return nullptr;
}

void MilitarySystem::eliminate_defeated_nation(
    std::uint8_t defeated_nation,
    std::uint8_t victor_nation,
    std::uint16_t last_province_id,
    simulation::WorldTime now) noexcept {
    if (world_ == nullptr || defeated_nation >= world_->nations.size() ||
        victor_nation >= world_->nations.size() || defeated_nation == victor_nation) {
        return;
    }

    ConflictDefeatRecord rec = {};
    rec.defeat_id = next_defeat_id_++;
    rec.world_time = now;
    rec.defeated_nation = defeated_nation;
    rec.victor_nation = victor_nation;
    rec.last_province_id = last_province_id;

    // 1. Cancelar cualquier orden de producción restante de la nación derrotada.
    for (std::size_t i = production_orders_.size(); i > 0U; --i) {
        const ProductionOrder& po = production_orders_[i - 1U];
        if (po.nation_id == defeated_nation) {
            if (sim_ != nullptr && po.event_id != simulation::kInvalidEventId) {
                sim_->cancel_event(po.event_id);
            }
            production_orders_.erase(production_orders_.begin() + static_cast<std::ptrdiff_t>(i - 1U));
            ++rec.cancelled_production_orders;
        }
    }

    // 2. Finalizar batallas activas en curso donde participe la nación derrotada.
    for (std::size_t i = active_battles_.size(); i > 0U; --i) {
        const ActiveBattle& ab = active_battles_[i - 1U];
        if (ab.attacker_nation == defeated_nation || ab.defender_nation == defeated_nation) {
            if (sim_ != nullptr && ab.next_event_id != simulation::kInvalidEventId) {
                sim_->cancel_event(ab.next_event_id);
            }
            Army* a_atk = find_army_mut(ab.attacker_army_id);
            Army* a_def = find_army_mut(ab.defender_army_id);
            if (a_atk != nullptr) {
                a_atk->active_battle_id = kInvalidMilitaryId;
                if (a_atk->owner_nation != defeated_nation && a_atk->is_alive() &&
                    a_atk->state == OperationalState::InCombat) {
                    a_atk->state = OperationalState::Active;
                }
            }
            if (a_def != nullptr) {
                a_def->active_battle_id = kInvalidMilitaryId;
                if (a_def->owner_nation != defeated_nation && a_def->is_alive() &&
                    a_def->state == OperationalState::InCombat) {
                    a_def->state = OperationalState::Active;
                }
            }
            active_battles_.erase(active_battles_.begin() + static_cast<std::ptrdiff_t>(i - 1U));
        }
    }

    // 3. Disolver ejércitos terrestres y congelar o destruir fuerzas navales/aéreas según el vencedor.
    const bool player_takes_spoils =
        (player_nation_id_ == world::kNoNation) || (victor_nation == player_nation_id_);

    std::array<std::int32_t, kUnitTypeCount> spoil_ordinals = {};
    for (std::size_t i = 0U; i < armies_.size(); ++i) {
        Army& a = armies_[i];
        if (a.owner_nation != defeated_nation || a.state == OperationalState::Destroyed ||
            a.awaiting_spoil_decision || a.total_quantity() <= 0) {
            continue;
        }
        const std::uint32_t aid = a.id;
        cancel_all_orders(aid);
        cancel_ops_for_fleet(aid);
        cancel_amphibious_operation(aid);

        // Disolver tropas terrestres embarcadas en flotas derrotadas (sin supervivientes en tierra).
        if (!armies_[i].embarked_forces.empty()) {
            for (const EmbarkedForce& ef : armies_[i].embarked_forces) {
                rec.disbanded_land_units += ef.total_quantity();
                ++rec.disbanded_land_armies;
            }
            armies_[i].embarked_forces.clear();
        }

        if (armies_[i].domain == UnitDomain::Land) {
            rec.disbanded_land_units += armies_[i].total_quantity();
            ++rec.disbanded_land_armies;
            destroy_army(aid);
        } else if (player_takes_spoils) {
            const Army& frozen = armies_[i];
            for (const UnitGroup& g : frozen.units) {
                if (g.quantity <= 0 || g.hp_total <= 0) {
                    continue;
                }
                const UnitDefinition& udef = unit_def(config_, g.type);
                const std::int32_t qty = g.quantity;
                const std::int32_t base_hp = std::max<std::int32_t>(1, g.hp_total / qty);
                std::int32_t rem_hp = std::max<std::int32_t>(0, g.hp_total - base_hp * qty);
                const std::size_t u_idx = static_cast<std::size_t>(g.type);
                for (std::int32_t q = 0; q < qty; ++q) {
                    ConflictSpoilItem sp = {};
                    sp.item_id = next_spoil_item_id_++;
                    sp.source_army_id = aid;
                    sp.domain = frozen.domain;
                    sp.unit_type = g.type;
                    sp.hp = base_hp + ((rem_hp > 0) ? 1 : 0);
                    if (rem_hp > 0) {
                        --rem_hp;
                    }
                    sp.experience = g.experience;
                    sp.location_province = frozen.location_province;
                    sp.naval_node_id = frozen.naval_node_id;
                    sp.nav_x = frozen.nav_x;
                    sp.nav_y = frozen.nav_y;
                    sp.keep = true;
                    sp.resolved = false;
                    ++spoil_ordinals[u_idx];
                    std::snprintf(sp.unit_label, sizeof(sp.unit_label), "%s #%d",
                                  udef.name_es, spoil_ordinals[u_idx]);
                    rec.spoils.push_back(sp);
                }
            }
            armies_[i].awaiting_spoil_decision = true;
            armies_[i].active_battle_id = kInvalidMilitaryId;
            armies_[i].state = OperationalState::Active;
            handle_general_on_army_lost(armies_[i], now);
        } else {
            destroy_army(aid);
        }
    }

    rec.spoils_resolved = rec.spoils.empty();
    conflict_defeats_.push_back(std::move(rec));

    sync_all_nation_upkeep();
    diagnostics_.military_checksum = compute_checksum();
    map_dirty_ = true;

    if (nation_eliminated_fn_ != nullptr) {
        nation_eliminated_fn_(nation_eliminated_ctx_, defeated_nation, victor_nation, last_province_id, now);
    }

    set_status_message("¡Victoria total! %s ha sido derrotada.",
                       world_->nations[defeated_nation].name.c_str());
}

core::Error MilitarySystem::resolve_conflict_spoils(
    std::uint32_t defeat_id,
    const std::vector<bool>& keep_flags) noexcept {
    if (world_ == nullptr) {
        return core::Error::make(core::ErrorCode::InvalidState, "Sistema militar no inicializado");
    }
    ConflictDefeatRecord* rec = nullptr;
    for (ConflictDefeatRecord& r : conflict_defeats_) {
        if (r.defeat_id == defeat_id) {
            rec = &r;
            break;
        }
    }
    if (rec == nullptr) {
        return core::Error::make(core::ErrorCode::FileNotFound, "Registro de derrota no encontrado");
    }
    if (rec->spoils_resolved) {
        return core::Error::ok();
    }

    const std::uint8_t victor = rec->victor_nation;
    if (victor >= world_->nations.size() || world_->nations[victor].provinces.empty()) {
        return core::Error::make(core::ErrorCode::InvalidState, "La nación vencedora no posee provincias");
    }

    // 1. Marcar selección individual sobre cada barco y aeronave.
    std::vector<std::uint32_t> source_ids;
    for (std::size_t i = 0U; i < rec->spoils.size(); ++i) {
        ConflictSpoilItem& sp = rec->spoils[i];
        const bool want_keep = (i < keep_flags.size()) ? keep_flags[i] : sp.keep;
        sp.keep = want_keep;
        sp.resolved = true;
        if (std::find(source_ids.begin(), source_ids.end(), sp.source_army_id) == source_ids.end()) {
            source_ids.push_back(sp.source_army_id);
        }
    }

    // 2. Agrupar capturas conservadas por ejército de origen para preservar ubicaciones navales/aéreas.
    std::int32_t kept_total = 0;
    std::int32_t discarded_total = 0;
    for (const ConflictSpoilItem& sp : rec->spoils) {
        if (sp.keep) ++kept_total;
        else ++discarded_total;
    }

    for (std::uint32_t src_id : source_ids) {
        const Army* src_ro = find_army(src_id);
        Army src_meta = (src_ro != nullptr) ? *src_ro : Army{};

        std::vector<const ConflictSpoilItem*> kept_items;
        for (const ConflictSpoilItem& sp : rec->spoils) {
            if (sp.source_army_id == src_id && sp.keep) {
                kept_items.push_back(&sp);
            }
        }
        if (kept_items.empty()) {
            continue;
        }

        const UnitDomain dom = kept_items.front()->domain;
        Army captured;
        captured.id = next_army_id_++;
        captured.owner_nation = victor;
        captured.domain = dom;
        captured.state = OperationalState::Active;
        captured.morale = 75;
        captured.organization = 80;
        captured.supply_pct = 100;
        captured.posture = CombatPosture::Defensive;

        if (dom == UnitDomain::Naval) {
            char nb[64];
            std::snprintf(nb, sizeof(nb), "Flota capturada #%u", captured.id);
            captured.name = nb;
            captured.naval_node_id = (src_ro != nullptr) ? src_meta.naval_node_id : kept_items.front()->naval_node_id;
            captured.nav_x = (src_ro != nullptr) ? src_meta.nav_x : kept_items.front()->nav_x;
            captured.nav_y = (src_ro != nullptr) ? src_meta.nav_y : kept_items.front()->nav_y;
            captured.has_naval_hold_pos = (src_ro != nullptr) ? src_meta.has_naval_hold_pos : false;
            captured.naval_edge_u = (src_ro != nullptr) ? src_meta.naval_edge_u : kInvalidNavalNode;
            captured.naval_edge_v = (src_ro != nullptr) ? src_meta.naval_edge_v : kInvalidNavalNode;

            std::uint16_t loc_pid = world::kNoProvince;
            if (!captured.has_naval_hold_pos && captured.naval_node_id != kInvalidNavalNode) {
                const NavalNode* node = naval_graph_.node(captured.naval_node_id);
                if (node != nullptr && node->kind == NavalNodeKind::Port &&
                    node->province_id < world_->provinces.size() &&
                    world_->provinces[node->province_id].nation_id == victor) {
                    loc_pid = node->province_id;
                }
            }
            captured.location_province = loc_pid;
        } else {
            char ab[64];
            std::snprintf(ab, sizeof(ab), "Escuadrón capturado #%u", captured.id);
            captured.name = ab;
            const std::uint16_t orig_loc = kept_items.front()->location_province;
            std::uint16_t base_pid = world::kNoProvince;
            if (orig_loc < world_->provinces.size() && world_->provinces[orig_loc].nation_id == victor) {
                base_pid = orig_loc;
            } else {
                const std::uint16_t search_from =
                    (orig_loc < world_->provinces.size()) ? orig_loc : rec->last_province_id;
                base_pid = find_nearest_friendly_airbase(victor, search_from);
            }
            if (base_pid == world::kNoProvince &&
                rec->last_province_id < world_->provinces.size() &&
                world_->provinces[rec->last_province_id].nation_id == victor) {
                base_pid = rec->last_province_id;
            }
            if (base_pid == world::kNoProvince && !world_->nations[victor].provinces.empty()) {
                base_pid = world_->nations[victor].provinces.front();
            }
            captured.location_province = base_pid;
            captured.home_airbase_province = base_pid;
            captured.air_autonomy_pct = 100;
        }

        std::int32_t exp_sum = 0;
        for (const ConflictSpoilItem* sp : kept_items) {
            exp_sum += sp->experience;
            bool merged_group = false;
            for (UnitGroup& g : captured.units) {
                if (g.type == sp->unit_type) {
                    const std::int32_t new_q = g.quantity + 1;
                    g.experience = (g.experience * g.quantity + sp->experience) / new_q;
                    g.quantity = new_q;
                    g.hp_total += sp->hp;
                    merged_group = true;
                    break;
                }
            }
            if (!merged_group) {
                UnitGroup ug;
                ug.unit_id = next_unit_id_++;
                ug.owner_nation = victor;
                ug.type = sp->unit_type;
                ug.quantity = 1;
                ug.hp_total = sp->hp;
                ug.experience = sp->experience;
                ug.state = OperationalState::Active;
                captured.units.push_back(ug);
            }
        }
        captured.experience = exp_sum / std::max<std::int32_t>(1, static_cast<std::int32_t>(kept_items.size()));
        armies_.push_back(std::move(captured));
        ++diagnostics_.armies_created;
    }

    // 3. Liberar ejércitos congelados de origen.
    for (std::uint32_t src_id : source_ids) {
        Army* src = find_army_mut(src_id);
        if (src != nullptr && src->awaiting_spoil_decision) {
            src->awaiting_spoil_decision = false;
            src->units.clear();
            src->embarked_forces.clear();
            src->state = OperationalState::Destroyed;
        }
    }

    rec->spoils_resolved = true;
    sync_all_nation_upkeep();
    diagnostics_.military_checksum = compute_checksum();
    map_dirty_ = true;
    set_status_message("Botín de conflicto resuelto: %d incorporadas, %d desguazadas.",
                       kept_total, discarded_total);
    return core::Error::ok();
}

void MilitarySystem::schedule_upkeep_cycle(simulation::WorldTime from_time) {
    if (sim_ == nullptr) {
        return;
    }
    const std::uint64_t cycle = next_upkeep_cycle_++;
    sim_->schedule_event(
        from_time + config_.upkeep_cycle_seconds,
        kMilitaryUpkeepCycleEvent,
        kMilitarySubsystemId,
        5,
        cycle,
        0,
        "Mantenimiento militar");
}

void MilitarySystem::schedule_air_ops_tick(simulation::WorldTime from_time) {
    if (sim_ == nullptr) {
        return;
    }
    sim_->schedule_event(
        from_time + std::max<std::int64_t>(60, config_.air_ops_tick_seconds),
        kMilitaryAirOpsTickEvent,
        kMilitarySubsystemId,
        4,
        0ULL,
        0,
        "Ciclo aéreo y guarnición");
}

std::uint16_t MilitarySystem::find_nearest_friendly_airbase(
    std::uint8_t nation_id,
    std::uint16_t from_province) const noexcept {
    if (world_ == nullptr || from_province >= world_->provinces.size()) {
        return world::kNoProvince;
    }
    std::uint16_t best_pid = world::kNoProvince;
    float best_dist = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < world_->provinces.size(); ++i) {
        if (world_->provinces[i].nation_id != nation_id) continue;
        const std::uint16_t pid = static_cast<std::uint16_t>(i);
        if (airbase_fn_ != nullptr && !airbase_fn_(airbase_ctx_, pid)) continue;
        const float d = province_dist_px(*world_, from_province, pid);
        if (d < best_dist) {
            best_dist = d;
            best_pid = pid;
        }
    }
    return best_pid;
}

bool MilitarySystem::has_friendly_observation_balloon_near(
    std::uint8_t nation_id,
    std::uint16_t province_id) const noexcept {
    if (world_ == nullptr || province_id >= world_->provinces.size()) {
        return false;
    }
    for (const Army& a : armies_) {
        if (!a.is_alive() || a.owner_nation != nation_id || a.domain != UnitDomain::Air) continue;
        bool has_balloon = false;
        for (const UnitGroup& g : a.units) {
            if (g.quantity > 0 && g.type == UnitType::ObservationBalloon) {
                has_balloon = true;
                break;
            }
        }
        if (!has_balloon) continue;
        if (a.location_province == province_id) return true;
        if (geo_scale_.is_bound_to_projection() &&
            province_dist_km(province_id, a.location_province) <= static_cast<double>(unit_view_range_km(UnitType::ObservationBalloon))) {
            return true;
        }
        for (const world::ProvinceNeighbor& nb : world_->provinces[province_id].neighbors) {
            if (nb.province_id == a.location_province) return true;
        }
    }
    return false;
}

void MilitarySystem::emit_recon_from_province(
    std::uint8_t observer_nation,
    std::uint16_t target_pid,
    simulation::WorldTime now) noexcept {
    if (recon_fn_ == nullptr || world_ == nullptr || target_pid >= world_->provinces.size()) {
        return;
    }
    std::int32_t unit_count = 0;
    std::int32_t est_str = 0;
    for (const Army& cand : armies_) {
        if (!cand.is_alive() || cand.location_province != target_pid) continue;
        if (cand.owner_nation == observer_nation) continue;
        unit_count += cand.total_quantity();
        est_str += evaluate_army_strength(cand.id, false, target_pid).effective_defense;
    }
    recon_fn_(recon_ctx_, observer_nation, target_pid,
              world_->provinces[target_pid].nation_id,
              unit_count, est_str, now);
    ++diagnostics_.recon_reports_generated;
}

std::int32_t MilitarySystem::try_air_intercept_strike(
    Army& attacker,
    std::uint16_t target_province,
    simulation::WorldTime now) noexcept {
    if (world_ == nullptr || target_province >= world_->provinces.size()) {
        return 0;
    }
    std::int32_t total_intercept_dmg = 0;
    for (Army& cand : armies_) {
        if (!cand.is_alive() || cand.domain != UnitDomain::Air || cand.id == attacker.id) continue;
        if (!are_nations_hostile(cand.owner_nation, attacker.owner_nation)) continue;
        if (cand.air_mission != AirMission::Intercept && cand.air_mission != AirMission::Patrol) continue;
        if (cand.air_autonomy_pct <= config_.air_rtb_threshold_pct) continue;
        bool has_fighter = false;
        for (const UnitGroup& g : cand.units) {
            if (g.quantity > 0 && g.type == UnitType::Fighter) {
                has_fighter = true;
                break;
            }
        }
        if (!has_fighter) continue;
        const std::uint16_t cover_pid = (cand.air_mission_province < world_->provinces.size())
                                            ? cand.air_mission_province
                                            : cand.location_province;
        if (province_dist_px(*world_, cover_pid, target_province) > static_cast<float>(cand.patrol_radius_px)) {
            continue;
        }
        const ArmyStrengthBreakdown ib = evaluate_army_strength(cand.id, true, target_province);
        const std::int32_t dmg = std::max<std::int32_t>(4, (ib.effective_attack * 20) / 100);
        total_intercept_dmg += dmg;
        cand.air_autonomy_pct = clamp_i32(cand.air_autonomy_pct - config_.air_fuel_burn_intercept_per_h, 0, 100);
        ++diagnostics_.air_interceptions;
        (void)now;
        break;
    }
    return total_intercept_dmg;
}

void MilitarySystem::update_supply_range_flags() noexcept {
    if (world_ == nullptr) return;
    const std::size_t n = world_->provinces.size();
    for (Army& a : armies_) {
        if (!a.is_alive()) continue;
        if (a.domain == UnitDomain::Naval) {
            a.in_supply_range = true;
            continue;
        }
        if (a.domain == UnitDomain::Air) {
            const std::uint16_t base = (a.home_airbase_province < n) ? a.home_airbase_province : a.location_province;
            if (geo_scale_.is_bound_to_projection()) {
                float max_r_km = 250.0f;
                for (const UnitGroup& g : a.units) {
                    if (g.quantity > 0 && g.hp_total > 0) {
                        max_r_km = std::max(max_r_km, air_operational_range_km(g.type));
                    }
                }
                a.in_supply_range = (a.location_province < n) &&
                    (province_dist_km(a.location_province, base) <= static_cast<double>(max_r_km));
            } else {
                a.in_supply_range = (a.location_province < n) &&
                    (province_dist_px(*world_, a.location_province, base) <= static_cast<float>(config_.air_resupply_range_px));
            }
            continue;
        }
        if (a.location_province >= n) {
            a.in_supply_range = false;
            continue;
        }
        // Rodeo real: el suministro terrestre exige ruta continua hasta la capital
        // (o puerto propio enlazado por mar), no basta cualquier costa/riel a 6 saltos.
        a.in_supply_range = has_capital_supply_route(a.location_province, a.owner_nation);
    }
}

void MilitarySystem::run_air_ops_tick_now(simulation::WorldTime now) noexcept {
    if (world_ == nullptr) return;
    update_supply_range_flags();
    std::vector<std::uint32_t> patrol_strike_ids;
    for (Army& a : armies_) {
        if (!a.is_alive()) continue;

        // Atrincheramiento progresivo para guarniciones estacionarias.
        if (a.domain == UnitDomain::Land && a.garrison_mode &&
            a.location_province == a.garrison_province &&
            a.route.empty() && a.active_battle_id == kInvalidMilitaryId) {
            a.garrison_entrench_hours = std::min<std::int32_t>(24, a.garrison_entrench_hours + 1);
        } else if (!a.route.empty() || a.location_province != a.garrison_province) {
            a.garrison_entrench_hours = 0;
        }

        if (a.domain != UnitDomain::Air) continue;

        const bool is_balloon = is_observation_balloon_only(a);
        if (is_balloon) {
            a.air_autonomy_pct = 100;
            if (a.location_province < world_->provinces.size()) {
                emit_recon_from_province(a.owner_nation, a.location_province, now);
                for (const world::ProvinceNeighbor& nb : world_->provinces[a.location_province].neighbors) {
                    emit_recon_from_province(a.owner_nation, nb.province_id, now);
                }
                if (geo_scale_.is_bound_to_projection()) {
                    const double bal_km = static_cast<double>(unit_view_range_km(UnitType::ObservationBalloon));
                    for (const world::Province& pr : world_->provinces) {
                        if (pr.id != a.location_province &&
                            province_dist_km(a.location_province, pr.id) <= bal_km) {
                            emit_recon_from_province(a.owner_nation, pr.id, now);
                        }
                    }
                }
            }
            continue;
        }

        // Reabastecimiento en base aérea amiga.
        const bool at_friendly_base =
            (a.location_province < world_->provinces.size() &&
             world_->provinces[a.location_province].nation_id == a.owner_nation &&
             (airbase_fn_ == nullptr || airbase_fn_(airbase_ctx_, a.location_province)));

        if (a.air_mission == AirMission::Patrol) {
            a.air_autonomy_pct = clamp_i32(a.air_autonomy_pct - config_.air_fuel_burn_patrol_per_h, 0, 100);
            ++diagnostics_.air_patrol_sweeps;
            const std::uint16_t center = (a.air_mission_province < world_->provinces.size())
                                             ? a.air_mission_province
                                             : a.location_province;
            emit_recon_from_province(a.owner_nation, center, now);
            for (const world::ProvinceNeighbor& nb : world_->provinces[center].neighbors) {
                emit_recon_from_province(a.owner_nation, nb.province_id, now);
            }
            if (!a.bombard_active && a.air_autonomy_pct > config_.air_rtb_threshold_pct) {
                patrol_strike_ids.push_back(a.id);
            }
        } else if (a.air_mission == AirMission::Intercept) {
            a.air_autonomy_pct = clamp_i32(a.air_autonomy_pct - (config_.air_fuel_burn_intercept_per_h / 2), 0, 100);
        } else if (at_friendly_base) {
            a.air_autonomy_pct = clamp_i32(a.air_autonomy_pct + config_.air_fuel_refuel_per_h, 0, 100);
        }

        // Retorno automático a base (RTB) por baja autonomía.
        if (a.air_mission != AirMission::None && a.air_autonomy_pct <= config_.air_rtb_threshold_pct) {
            std::uint16_t rtb = (a.home_airbase_province < world_->provinces.size() &&
                                 world_->provinces[a.home_airbase_province].nation_id == a.owner_nation)
                                    ? a.home_airbase_province
                                    : find_nearest_friendly_airbase(a.owner_nation, a.location_province);
            a.air_mission = AirMission::None;
            a.air_mission_province = world::kNoProvince;
            ++diagnostics_.air_rtb_triggered;
            if (rtb != world::kNoProvince && rtb != a.location_province) {
                issue_move_order(a.id, rtb);
            }
        }
    }

    // Ataques autónomos de patrulla aérea (Supremacy 1914): Bombarderos y Cazas en Patrol
    // atacan objetivos hostiles dentro de su círculo de patrulla y alcance operativo.
    for (std::uint32_t wing_id : patrol_strike_ids) {
        Army* wing = find_army_mut(wing_id);
        if (wing == nullptr || !wing->is_alive() || wing->domain != UnitDomain::Air) continue;
        if (wing->air_mission != AirMission::Patrol || wing->air_autonomy_pct <= config_.air_rtb_threshold_pct) continue;
        bool has_bomber = false;
        for (const UnitGroup& g : wing->units) {
            if (g.quantity > 0 && g.hp_total > 0 && g.type == UnitType::Bomber) {
                has_bomber = true;
                break;
            }
        }
        const std::uint16_t center = (wing->air_mission_province < world_->provinces.size())
                                         ? wing->air_mission_province
                                         : wing->location_province;
        if (center >= world_->provinces.size()) continue;
        const float pat_r = static_cast<float>(std::max<std::int32_t>(40, wing->patrol_radius_px));
        const float cx = world_->provinces[center].center_x;
        const float cy = world_->provinces[center].center_y;

        std::uint32_t best_tgt_id = kInvalidMilitaryId;
        std::uint16_t best_tgt_pid = world::kNoProvince;
        std::int32_t best_prio = -1;
        float best_d = std::numeric_limits<float>::max();
        for (const Army& cand : armies_) {
            if (!cand.is_alive() || !are_nations_hostile(wing->owner_nation, cand.owner_nation)) continue;
            if (!has_bomber && cand.domain != UnitDomain::Air && !is_observation_balloon_only(cand) &&
                cand.location_province != center) {
                continue;
            }
            float tx = 0.0f, ty = 0.0f;
            army_world_position(cand, now, tx, ty);
            const float d_pat = std::hypot(tx - cx, ty - cy);
            if (cand.location_province != center && d_pat > pat_r) continue;
            if (cand.location_province < world_->provinces.size() &&
                !is_province_in_air_range(wing_id, cand.location_province)) {
                continue;
            }
            std::int32_t prio = 1;
            if (cand.domain == UnitDomain::Naval && cand.is_carrying_troops()) prio = 4;
            else if (!has_bomber && cand.domain == UnitDomain::Air) prio = 3;
            else if (has_bomber && cand.domain != UnitDomain::Air) prio = 3;
            if (prio > best_prio || (prio == best_prio && d_pat < best_d)) {
                best_prio = prio;
                best_d = d_pat;
                best_tgt_id = cand.id;
                best_tgt_pid = (cand.location_province < world_->provinces.size()) ? cand.location_province : center;
            }
        }
        if (best_tgt_id != kInvalidMilitaryId && best_tgt_pid < world_->provinces.size()) {
            execute_bombard_salvo(*wing, best_tgt_pid, best_tgt_id, true, now, nullptr, nullptr);
        }
    }

    run_auto_artillery_fire(now);

    // Recuperación horaria de moral, organización y salud (curación) para tropas abastecidas.
    // La tasa diaria se reparte en 24 ticks: cadencia estrictamente horaria, sin salto diario.
    if (config_.morale_recovery_per_day > 0 || config_.org_recovery_per_day > 0 ||
        config_.hp_recovery_pct_per_day > 0) {
        hourly_morale_rem_ += std::max<std::int32_t>(0, config_.morale_recovery_per_day);
        hourly_org_rem_ += std::max<std::int32_t>(0, config_.org_recovery_per_day);
        const std::int32_t m_step = hourly_morale_rem_ / 24;
        const std::int32_t o_step = hourly_org_rem_ / 24;
        hourly_morale_rem_ %= 24;
        hourly_org_rem_ %= 24;
        ++hourly_morale_ticks_in_cycle_;

        for (Army& a : armies_) {
            if (!a.is_alive() || a.active_battle_id != kInvalidMilitaryId || a.isolated || a.forced_march) continue;
            const bool is_embarked_at_sea =
                (a.domain == UnitDomain::Naval) &&
                (a.location_province == world::kNoProvince || a.has_naval_hold_pos ||
                 a.is_carrying_troops() || a.is_auto_transport);
            if (is_embarked_at_sea) continue;

            const economy::NationalEconomy* ne = econ_->nation_economy(a.owner_nation);
            if (ne == nullptr) continue;
            bool has_shortage = false;
            for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
                if (ne->military_upkeep[r] > 0 && ne->resources[r].stock <= 0) {
                    has_shortage = true;
                    break;
                }
            }
            if (has_shortage) continue;

            if (m_step > 0 || o_step > 0) {
                const std::int32_t gen_morale = army_general_skill_pct(a, GeneralSkillType::MoraleRecoveryPct);
                const std::int32_t extra_m = (m_step > 0 && gen_morale >= 15) ? 1 : 0;
                if (m_step > 0) a.morale = clamp_i32(a.morale + m_step + extra_m, 0, 100);
                if (o_step > 0) a.organization = clamp_i32(a.organization + o_step, 0, 100);
            }

            // Curación horaria de HP proporcional al slider de Refuerzos y a la eficiencia de suministro.
            const std::int32_t reinf_pct = ne->ic.reinforcement_rate_pct;
            if (reinf_pct > 0 && config_.hp_recovery_pct_per_day > 0 && ne->ic.supply_efficiency_pct >= 70) {
                for (UnitGroup& g : a.units) {
                    if (g.quantity <= 0) continue;
                    const std::int32_t cap_hp = g.quantity * unit_def(config_, g.type).max_hp;
                    if (g.hp_total >= cap_hp) {
                        g.hp_recovery_rem = 0;
                        continue;
                    }
                    const std::int64_t daily_num = static_cast<std::int64_t>(cap_hp) *
                        config_.hp_recovery_pct_per_day * reinf_pct; // /10000 = HP/día
                    g.hp_recovery_rem = clamp_i32(
                        g.hp_recovery_rem + static_cast<std::int32_t>((daily_num + 12LL) / 24LL), 0, 100000);
                    const std::int32_t heal = g.hp_recovery_rem / 10000;
                    g.hp_recovery_rem %= 10000;
                    if (heal > 0) g.hp_total = std::min<std::int32_t>(cap_hp, g.hp_total + heal);
                }
            }
        }
    }
    const std::int32_t day = static_cast<std::int32_t>(std::max<std::int64_t>(0, now) / 86400LL) + 1;
    update_general_unlocks(day);
}

void MilitarySystem::handle_air_ops_tick(
    const simulation::SimulationEvent& ev,
    simulation::WorldTime now) {
    (void)ev;
    run_air_ops_tick_now(now);
    schedule_air_ops_tick(now);
}

void MilitarySystem::handle_upkeep_cycle(
    const simulation::SimulationEvent& ev,
    simulation::WorldTime now) {
    const std::uint64_t cycle = ev.payload_a;
    if (cycle == last_upkeep_cycle_) {
        return;
    }
    last_upkeep_cycle_ = cycle;
    ++diagnostics_.upkeep_cycles;
    const bool hourly_recovery_applied = (hourly_morale_ticks_in_cycle_ > 0U);
    hourly_morale_ticks_in_cycle_ = 0U;

    sync_all_nation_upkeep();

    for (std::size_t ni = 0; ni < world_->nations.size(); ++ni) {
        const std::uint8_t nid = static_cast<std::uint8_t>(ni);
        const economy::NationalEconomy* ne = econ_->nation_economy(nid);
        if (ne == nullptr) continue;

        bool has_shortage = false;
        for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
            if (ne->military_upkeep[r] > 0 && ne->resources[r].stock <= 0) {
                has_shortage = true;
                break;
            }
        }
        if (has_shortage) {
            ++diagnostics_.upkeep_shortages;
        }

        for (Army& a : armies_) {
            if (!a.is_alive() || a.owner_nation != nid) continue;
            a.isolated = (a.domain == UnitDomain::Naval && a.location_province == world::kNoProvince)
                             ? false
                             : is_province_isolated(a.location_province, nid);

            const bool is_embarked_at_sea =
                (a.domain == UnitDomain::Naval) &&
                (a.location_province == world::kNoProvince || a.has_naval_hold_pos) &&
                (a.is_carrying_troops() || a.is_auto_transport);

            if (has_shortage) {
                a.supply_pct = clamp_i32(a.supply_pct - 20, 20, 100);
                a.morale = clamp_i32(a.morale - config_.shortage_morale_penalty, 0, 100);
                if (config_.shortage_policy == UpkeepShortagePolicy::MoraleAndHpAttrition) {
                    std::array<std::int32_t, kUnitTypeCount> losses = {};
                    const std::int32_t attr_dmg = std::max<std::int32_t>(
                        1, (a.total_hp() * config_.shortage_hp_attrition_pct) / 100);
                    apply_damage_to_army(a, attr_dmg, losses);
                } else if (config_.shortage_policy == UpkeepShortagePolicy::ReduceEfficiency &&
                           a.active_battle_id == kInvalidMilitaryId) {
                    a.state = OperationalState::LowSupply;
                }
            } else {
                const std::int32_t sup_eff = ne->ic.supply_efficiency_pct;
                if (sup_eff < 70) {
                    a.supply_pct = clamp_i32(a.supply_pct - (70 - sup_eff) / 5, 25, 100);
                } else {
                    a.supply_pct = clamp_i32(a.supply_pct + std::max<std::int32_t>(3, (15 * sup_eff) / 100), 0, 100);
                }
                if (a.state == OperationalState::LowSupply && sup_eff >= 70) {
                    a.state = OperationalState::Active;
                }
                // Rodeo real: sin ruta a la capital la unidad no se recupera y pierde moral/suministro.
                if (a.isolated) {
                    a.supply_pct = clamp_i32(a.supply_pct - config_.isolated_daily_supply_penalty, 0, 100);
                    a.morale = clamp_i32(a.morale - config_.isolated_daily_morale_penalty, 0, 100);
                } else if (a.active_battle_id == kInvalidMilitaryId && !is_embarked_at_sea) {
                    // Moral, organización y curación de HP se aplican ahora cada hora
                    // (run_air_ops_tick_now); aquí solo se conserva el fallback si no hubo ticks.
                    if (!hourly_recovery_applied) {
                        a.morale = clamp_i32(a.morale + config_.morale_recovery_per_day, 0, 100);
                        a.organization = clamp_i32(a.organization + config_.org_recovery_per_day, 0, 100);
                    }
                    if (a.state == OperationalState::OutOfCombat) {
                        a.state = OperationalState::Active;
                    }
                }
            }

            // Supremacy 1914: los transportes/tropas embarcadas en el mar pierden moral diariamente.
            if (is_embarked_at_sea && config_.sea_morale_loss_per_day > 0) {
                const std::int32_t floor_m = config_.sea_morale_min_floor;
                if (a.morale > floor_m) {
                    a.morale = std::max(floor_m, a.morale - config_.sea_morale_loss_per_day);
                }
                for (EmbarkedForce& ef : a.embarked_forces) {
                    if (ef.morale > floor_m) {
                        ef.morale = std::max(floor_m, ef.morale - config_.sea_morale_loss_per_day);
                    }
                }
            }
        }
    }

    sync_all_nation_upkeep();
    schedule_upkeep_cycle(now);
}

// ============================================================================
// Consultas y utilidades
// ============================================================================

const Army* MilitarySystem::find_army(std::uint32_t army_id) const noexcept {
    for (const Army& a : armies_) {
        if (a.id == army_id) return &a;
    }
    return nullptr;
}

Army* MilitarySystem::find_army_mut(std::uint32_t army_id) noexcept {
    for (Army& a : armies_) {
        if (a.id == army_id) return &a;
    }
    return nullptr;
}

std::vector<std::uint32_t> MilitarySystem::armies_in_province(std::uint16_t province_id) const noexcept {
    std::vector<std::uint32_t> out;
    for (const Army& a : armies_) {
        if (a.is_alive() && a.location_province == province_id) {
            out.push_back(a.id);
        }
    }
    return out;
}

std::vector<std::uint32_t> MilitarySystem::armies_of_nation(std::uint8_t nation_id) const noexcept {
    std::vector<std::uint32_t> out;
    for (const Army& a : armies_) {
        if (a.is_alive() && a.owner_nation == nation_id) {
            out.push_back(a.id);
        }
    }
    return out;
}

bool MilitarySystem::has_capital_supply_route(std::uint16_t province_id, std::uint8_t nation_id) const noexcept {
    if (world_ == nullptr || nation_id >= world_->nations.size() ||
        province_id >= world_->provinces.size()) {
        return false;
    }
    const std::size_t n = world_->provinces.size();
    const std::uint16_t cap = world_->nations[nation_id].anchor_province_id;
    const bool cap_held = cap < n && world_->provinces[cap].nation_id == nation_id;

    auto traversable = [&](std::uint16_t pid) noexcept -> bool {
        if (pid >= n) return false;
        return can_nation_transit(nation_id, world_->provinces[pid].nation_id) &&
               !are_nations_hostile(nation_id, world_->provinces[pid].nation_id);
    };

    // Puertos navegables transitables para enlaces marítimos entre costas (islas y colonias).
    std::vector<std::uint16_t> sea_ports;
    if (naval_graph_.primary_port_for_province(province_id) != kInvalidNavalNode ||
        world_->provinces[province_id].is_coastal) {
        for (std::uint16_t pid = 0; pid < n; ++pid) {
            if (world_->provinces[pid].is_coastal &&
                naval_graph_.primary_port_for_province(pid) != kInvalidNavalNode &&
                traversable(pid)) {
                sea_ports.push_back(pid);
            }
        }
    }

    // La provincia de origen puede estar en territorio hostil (incursión), pero debe poder
    // alcanzar una provincia propia/transitable adyacente o un puerto propio por mar.
    if (!traversable(province_id) && sea_ports.empty()) {
        return false;
    }

    std::vector<std::uint8_t> visited(n, 0U);
    std::queue<std::uint16_t> q;
    visited[province_id] = 1U;
    q.push(province_id);
    while (!q.empty()) {
        const std::uint16_t u = q.front();
        q.pop();
        const world::Province& pu = world_->provinces[u];
        const bool own = pu.nation_id == nation_id;
        if (own && (cap_held ? (u == cap) : true)) {
            return true; // Ruta terrestre/marítima efectiva hasta el gobierno legítimo
        }
        if (u != province_id && !traversable(u)) {
            continue;
        }
        for (const world::ProvinceNeighbor& nb : pu.neighbors) {
            const std::uint16_t v = nb.province_id;
            if (v < n && visited[v] == 0U && traversable(v)) {
                visited[v] = 1U;
                q.push(v);
            }
        }
        if (pu.is_coastal && naval_graph_.primary_port_for_province(u) != kInvalidNavalNode) {
            for (const std::uint16_t vp : sea_ports) {
                if (visited[vp] == 0U) {
                    visited[vp] = 1U;
                    q.push(vp);
                }
            }
        }
    }
    return false;
}

bool MilitarySystem::is_province_isolated(std::uint16_t province_id, std::uint8_t nation_id) const noexcept {
    // Rodeo real: un solo vecino amigo NO basta si ese vecino está a su vez cercado.
    // Se exige conectividad continua por tierra o mar hasta la capital (o resto del país).
    return !has_capital_supply_route(province_id, nation_id);
}

void MilitarySystem::record_battle_report(const BattleReport& report) noexcept {
    battle_log_[battle_log_head_] = report;
    battle_log_head_ = (battle_log_head_ + 1U) % kBattleLogCapacity;
    if (battle_log_count_ < kBattleLogCapacity) {
        ++battle_log_count_;
    }
}

const BattleReport* MilitarySystem::recent_battle(std::size_t reverse_index) const noexcept {
    if (reverse_index >= battle_log_count_) {
        return nullptr;
    }
    const std::size_t idx = (battle_log_head_ + kBattleLogCapacity - 1U - reverse_index) % kBattleLogCapacity;
    return &battle_log_[idx];
}

void MilitarySystem::record_territory_change(const TerritoryChangeRecord& rec) noexcept {
    territory_log_[territory_log_head_] = rec;
    territory_log_head_ = (territory_log_head_ + 1U) % kTerritoryHistoryCapacity;
    if (territory_log_count_ < kTerritoryHistoryCapacity) {
        ++territory_log_count_;
    }
}

const TerritoryChangeRecord* MilitarySystem::recent_territory_change(std::size_t reverse_index) const noexcept {
    if (reverse_index >= territory_log_count_) {
        return nullptr;
    }
    const std::size_t idx = (territory_log_head_ + kTerritoryHistoryCapacity - 1U - reverse_index) % kTerritoryHistoryCapacity;
    return &territory_log_[idx];
}

// ============================================================================
// Transporte y desembarco anfibio
// ============================================================================

bool MilitarySystem::is_army_embarked(std::uint32_t army_id) const noexcept {
    if (army_id == kInvalidMilitaryId) {
        return false;
    }
    for (const Army& a : armies_) {
        if (!a.is_alive()) continue;
        for (const EmbarkedForce& ef : a.embarked_forces) {
            if (ef.army_id == army_id && ef.total_quantity() > 0) {
                return true;
            }
        }
    }
    return false;
}

std::uint32_t MilitarySystem::find_available_transport_in_province(
    std::uint8_t nation_id,
    std::uint16_t province_id) const noexcept {
    for (const Army& a : armies_) {
        if (!a.is_alive() || a.domain != UnitDomain::Naval ||
            a.owner_nation != nation_id || a.location_province != province_id) {
            continue;
        }
        if (a.active_battle_id != kInvalidMilitaryId ||
            a.amphibious_state == AmphibiousState::Landing ||
            a.amphibious_state == AmphibiousState::PreparingLanding) {
            continue;
        }
        if (a.transport_capacity_total(config_) > a.cargo_used(config_)) {
            return a.id;
        }
    }
    return kInvalidMilitaryId;
}

const AmphibiousOperation* MilitarySystem::find_amphibious_op_for_army(
    std::uint32_t army_id) const noexcept {
    for (const AmphibiousOperation& op : amphibious_ops_) {
        if (op.land_army_id == army_id || op.transport_army_id == army_id) {
            return &op;
        }
    }
    return nullptr;
}

core::Error MilitarySystem::order_embark(
    std::uint32_t land_army_id,
    std::uint32_t transport_army_id,
    UnitType type,
    std::int32_t quantity,
    std::uint32_t* out_op_id) noexcept {
    if (world_ == nullptr || sim_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    Army* land = find_army_mut(land_army_id);
    Army* fleet = find_army_mut(transport_army_id);
    if (land == nullptr || !land->is_alive() ||
        (land->domain != UnitDomain::Land && !is_observation_balloon_only(*land))) {
        ++diagnostics_.embark_rejected;
        return core::Error::make(core::ErrorCode::InvalidArgument, "Ejército terrestre no válido para embarque");
    }
    if (fleet == nullptr || !fleet->is_alive() || fleet->domain != UnitDomain::Naval) {
        ++diagnostics_.embark_rejected;
        return core::Error::make(core::ErrorCode::InvalidArgument, "Flota de transporte no válida");
    }
    if (land->owner_nation != fleet->owner_nation) {
        ++diagnostics_.embark_rejected;
        return core::Error::make(core::ErrorCode::InvalidState, "Solo se pueden embarcar tropas en flotas propias");
    }
    if (land->location_province != fleet->location_province) {
        ++diagnostics_.embark_rejected;
        return core::Error::make(core::ErrorCode::InvalidState, "Tropas y transporte deben estar en la misma costa");
    }
    const std::uint16_t pid = land->location_province;
    if (pid >= world_->provinces.size() || !world_->provinces[pid].is_coastal) {
        ++diagnostics_.embark_rejected;
        return core::Error::make(core::ErrorCode::InvalidState, "El embarque requiere una provincia costera");
    }
    if (!valid_docked_port(naval_graph_, *fleet, pid)) {
        ++diagnostics_.embark_rejected;
        return core::Error::make(core::ErrorCode::InvalidState, "La flota debe estar atracada en un puerto válido");
    }
    if (land->active_battle_id != kInvalidMilitaryId || fleet->active_battle_id != kInvalidMilitaryId) {
        ++diagnostics_.embark_rejected;
        return core::Error::make(core::ErrorCode::InvalidState, "No se puede embarcar durante un combate");
    }
    if (land->amphibious_state == AmphibiousState::PreparingEmbark) {
        ++diagnostics_.embark_rejected;
        return core::Error::make(core::ErrorCode::InvalidState, "El ejército ya está preparando embarque");
    }
    if (fleet->amphibious_state == AmphibiousState::Landing ||
        fleet->amphibious_state == AmphibiousState::PreparingLanding) {
        ++diagnostics_.embark_rejected;
        return core::Error::make(core::ErrorCode::InvalidState, "La flota está realizando un desembarco");
    }
    const std::int32_t total_cap = fleet->transport_capacity_total(config_);
    if (total_cap <= 0) {
        ++diagnostics_.embark_rejected;
        return core::Error::make(core::ErrorCode::InvalidState, "La flota no dispone de buques de transporte");
    }
    const std::int32_t free_cap = total_cap - fleet->cargo_used(config_);
    std::int32_t req_weight = 0;

    if (quantity < 0) {
        ++diagnostics_.embark_rejected;
        return core::Error::make(core::ErrorCode::InvalidArgument, "Cantidad de embarque inválida");
    } else if (quantity == 0) {
        for (const UnitGroup& g : land->units) {
            if (g.quantity <= 0 || g.hp_total <= 0) continue;
            if (g.type == UnitType::RailroadGun) {
                ++diagnostics_.embark_rejected;
                return core::Error::make(core::ErrorCode::InvalidState,
                                         "El cañón ferroviario no puede embarcarse en transportes marítimos");
            }
            const std::int32_t w = unit_def(config_, g.type).cargo_weight;
            if (w <= 0) {
                ++diagnostics_.embark_rejected;
                return core::Error::make(core::ErrorCode::InvalidState, "La unidad no es compatible con embarque");
            }
            req_weight += g.quantity * w;
        }
    } else {
        const std::int32_t w = unit_def(config_, type).cargo_weight;
        if (w <= 0) {
            ++diagnostics_.embark_rejected;
            return core::Error::make(core::ErrorCode::InvalidState, "La unidad no es compatible con embarque");
        }
        bool found = false;
        for (const UnitGroup& g : land->units) {
            if (g.type == type && g.quantity >= quantity) {
                found = true;
                break;
            }
        }
        if (!found) {
            ++diagnostics_.embark_rejected;
            return core::Error::make(core::ErrorCode::InvalidArgument, "Cantidad superior a la disponible en tierra");
        }
        req_weight = quantity * w;
    }

    if (req_weight <= 0 || req_weight > free_cap) {
        ++diagnostics_.embark_rejected;
        set_status_message("Capacidad insuficiente (%d/%d libre).", free_cap, total_cap);
        return core::Error::make(core::ErrorCode::InvalidState,
                                 "Capacidad de transporte insuficiente para embarcar");
    }

    cancel_move_order(land->id);
    AmphibiousOperation op = {};
    op.op_id = next_amph_op_id_++;
    op.is_disembark = false;
    op.transport_army_id = fleet->id;
    op.land_army_id = land->id;
    op.province_id = pid;
    op.unit_type = type;
    op.requested_quantity = quantity;
    op.hostile_landing = false;
    op.state = AmphibiousState::PreparingEmbark;
    op.start_time = sim_->current_time();
    op.token = static_cast<std::int64_t>(op.op_id);

    land->amphibious_state = AmphibiousState::PreparingEmbark;
    land->linked_transport_id = fleet->id;

    if (out_op_id != nullptr) {
        *out_op_id = op.op_id;
    }

    std::int64_t embark_dur = config_.embark_time_seconds;
    if (embark_dur > 0 && pid < infra_.size() && infra_[pid].has_harbor &&
        (harbor_active_fn_ == nullptr || harbor_active_fn_(harbor_active_ctx_, pid))) {
        embark_dur = std::max<std::int64_t>(60, (embark_dur * config_.harbor_amphibious_time_pct) / 100);
    }

    if (embark_dur <= 0) {
        op.eta_time = op.start_time;
        execute_embark_transfer(op, op.start_time);
        return core::Error::ok();
    }

    op.eta_time = op.start_time + embark_dur;
    op.event_id = sim_->schedule_in(
        embark_dur,
        kMilitaryEmbarkCompleteEvent,
        kMilitarySubsystemId,
        22,
        static_cast<std::uint64_t>(op.op_id),
        op.token,
        "Embarque anfibio completado");
    amphibious_ops_.push_back(op);
    set_status_message("Preparando embarque de %s en %s.", land->name.c_str(), fleet->name.c_str());
    return core::Error::ok();
}

void MilitarySystem::execute_embark_transfer(
    const AmphibiousOperation& op,
    simulation::WorldTime /*now*/) noexcept {
    Army* land = find_army_mut(op.land_army_id);
    Army* fleet = find_army_mut(op.transport_army_id);
    if (land == nullptr || !land->is_alive() || fleet == nullptr || !fleet->is_alive() ||
        land->location_province != op.province_id || fleet->location_province != op.province_id ||
        land->active_battle_id != kInvalidMilitaryId || fleet->active_battle_id != kInvalidMilitaryId) {
        if (land != nullptr && land->amphibious_state == AmphibiousState::PreparingEmbark) {
            land->amphibious_state = AmphibiousState::Interrupted;
            land->linked_transport_id = kInvalidMilitaryId;
        }
        ++diagnostics_.amphibious_interrupted;
        set_status_message("Embarque interrumpido por cambio de situación.");
        return;
    }

    std::int32_t req_weight = 0;
    std::vector<UnitGroup> moved_groups;
    if (op.requested_quantity == 0) {
        for (const UnitGroup& g : land->units) {
            if (g.quantity <= 0 || g.hp_total <= 0) continue;
            req_weight += g.quantity * unit_def(config_, g.type).cargo_weight;
        }
        if (req_weight > (fleet->transport_capacity_total(config_) - fleet->cargo_used(config_))) {
            land->amphibious_state = AmphibiousState::Interrupted;
            land->linked_transport_id = kInvalidMilitaryId;
            ++diagnostics_.amphibious_interrupted;
            set_status_message("Embarque interrumpido: capacidad insuficiente.");
            return;
        }
        moved_groups = land->units;
        land->units.clear();
    } else {
        std::size_t idx = land->units.size();
        for (std::size_t i = 0; i < land->units.size(); ++i) {
            if (land->units[i].type == op.unit_type && land->units[i].quantity >= op.requested_quantity) {
                idx = i;
                break;
            }
        }
        if (idx >= land->units.size()) {
            land->amphibious_state = AmphibiousState::Interrupted;
            land->linked_transport_id = kInvalidMilitaryId;
            ++diagnostics_.amphibious_interrupted;
            return;
        }
        req_weight = op.requested_quantity * unit_def(config_, op.unit_type).cargo_weight;
        if (req_weight > (fleet->transport_capacity_total(config_) - fleet->cargo_used(config_))) {
            land->amphibious_state = AmphibiousState::Interrupted;
            land->linked_transport_id = kInvalidMilitaryId;
            ++diagnostics_.amphibious_interrupted;
            return;
        }
        UnitGroup& sg = land->units[idx];
        const std::int32_t orig_qty = sg.quantity;
        const std::int32_t orig_hp = sg.hp_total;
        const std::int32_t moved_hp = (op.requested_quantity == orig_qty)
                                          ? orig_hp
                                          : std::max<std::int32_t>(1, (orig_hp * op.requested_quantity) / orig_qty);
        UnitGroup mg = {};
        mg.unit_id = (op.requested_quantity == orig_qty) ? sg.unit_id : next_unit_id_++;
        mg.owner_nation = sg.owner_nation;
        mg.type = sg.type;
        mg.quantity = op.requested_quantity;
        mg.hp_total = moved_hp;
        mg.experience = sg.experience;
        mg.state = OperationalState::Active;
        moved_groups.push_back(mg);

        sg.quantity -= op.requested_quantity;
        sg.hp_total = std::max<std::int32_t>(0, orig_hp - moved_hp);
        cleanup_destroyed_units(*land);
    }

    // Integrar en la carga del transporte evitando duplicación por army_id.
    EmbarkedForce* target_ef = nullptr;
    for (EmbarkedForce& ef : fleet->embarked_forces) {
        if (ef.army_id == land->id) {
            target_ef = &ef;
            break;
        }
    }
    if (target_ef == nullptr) {
        EmbarkedForce ef = {};
        ef.army_id = land->id;
        ef.name = land->name;
        ef.owner_nation = land->owner_nation;
        ef.morale = land->morale;
        ef.organization = land->organization;
        ef.experience = land->experience;
        ef.supply_pct = land->supply_pct;
        ef.amphibious_state = AmphibiousState::Embarked;
        ef.units = std::move(moved_groups);
        fleet->embarked_forces.push_back(std::move(ef));
    } else {
        const std::int32_t dq = target_ef->total_quantity();
        std::int32_t sq = 0;
        for (const UnitGroup& mg : moved_groups) sq += mg.quantity;
        const std::int32_t tq = std::max<std::int32_t>(1, dq + sq);
        target_ef->morale = (target_ef->morale * dq + land->morale * sq) / tq;
        target_ef->organization = (target_ef->organization * dq + land->organization * sq) / tq;
        target_ef->experience = (target_ef->experience * dq + land->experience * sq) / tq;
        target_ef->supply_pct = (target_ef->supply_pct * dq + land->supply_pct * sq) / tq;
        target_ef->amphibious_state = AmphibiousState::Embarked;
        for (const UnitGroup& mg : moved_groups) {
            bool merged = false;
            for (UnitGroup& dg : target_ef->units) {
                if (dg.type == mg.type) {
                    const std::int32_t gsum = std::max<std::int32_t>(1, dg.quantity + mg.quantity);
                    dg.experience = (dg.experience * dg.quantity + mg.experience * mg.quantity) / gsum;
                    dg.quantity += mg.quantity;
                    dg.hp_total += mg.hp_total;
                    merged = true;
                    break;
                }
            }
            if (!merged) target_ef->units.push_back(mg);
        }
    }

    if (land->units.empty()) {
        land->state = OperationalState::Destroyed; // Retirada de tierra; existe exclusivamente embarcada
        land->amphibious_state = AmphibiousState::Embarked;
        land->linked_transport_id = fleet->id;
        land->has_road_hold_pos = false;
        land->road_edge_u = world::kNoProvince;
        land->road_edge_v = world::kNoProvince;
        land->has_road_goal_pos = false;
        land->road_goal_province = world::kNoProvince;
        land->road_goal_edge_u = world::kNoProvince;
        land->road_goal_edge_v = world::kNoProvince;
        land->has_border_cross = false;
        land->sub_nodes.clear();
        land->sub_node_index = 0;
    } else {
        land->amphibious_state = AmphibiousState::None;
        land->linked_transport_id = kInvalidMilitaryId;
    }

    ++diagnostics_.embark_completed;
    sync_all_nation_upkeep();

    if (fleet->is_auto_transport && fleet->auto_embark_to_node != kInvalidNavalNode) {
        const std::uint32_t to_node = fleet->auto_embark_to_node;
        fleet->auto_embark_to_node = kInvalidNavalNode;
        if (fleet->naval_node_id != to_node) {
            const bool keep_dis_pending = fleet->auto_disembark_pending;
            const std::uint16_t keep_dis_prov = fleet->auto_disembark_province;
            const std::uint16_t keep_dis_final = fleet->auto_disembark_final_province;
            const core::Error merr = issue_naval_move_to_node(fleet->id, to_node);
            if (merr.is_ok()) {
                fleet->auto_disembark_pending = keep_dis_pending;
                fleet->auto_disembark_province = keep_dis_prov;
                fleet->auto_disembark_final_province = keep_dis_final;
            }
            return;
        }
        if (fleet->auto_disembark_pending && fleet->auto_disembark_province != world::kNoProvince) {
            const std::uint16_t dp = fleet->auto_disembark_province;
            fleet->auto_disembark_pending = false;
            (void)order_disembark(fleet->id, dp, 0, UnitType::Infantry, 0);
            return;
        }
    }

    set_status_message("Tropas embarcadas en %s (%d/%d cap.).",
                       fleet->name.c_str(),
                       fleet->cargo_used(config_),
                       fleet->transport_capacity_total(config_));
}

void MilitarySystem::clear_auto_embark_pending(Army& army) noexcept {
    army.auto_embark_pending = false;
    army.auto_embark_dest_province = world::kNoProvince;
    army.auto_embark_final_province = world::kNoProvince;
    army.auto_embark_from_node = kInvalidNavalNode;
    army.auto_embark_to_node = kInvalidNavalNode;
}

void MilitarySystem::destroy_empty_auto_transport(Army& fleet) noexcept {
    if (!fleet.is_auto_transport || !fleet.embarked_forces.empty()) {
        return;
    }
    if (fleet.move_event_id != simulation::kInvalidEventId && sim_ != nullptr) {
        sim_->cancel_event(fleet.move_event_id);
        fleet.move_event_id = simulation::kInvalidEventId;
    }
    ++fleet.move_token;
    fleet.naval_route.clear();
    fleet.naval_route_index = 0;
    fleet.units.clear();
    fleet.auto_disembark_pending = false;
    fleet.auto_disembark_province = world::kNoProvince;
    fleet.auto_disembark_final_province = world::kNoProvince;
    fleet.amphibious_state = AmphibiousState::None;
    fleet.state = OperationalState::Destroyed;
}

bool MilitarySystem::plan_auto_sea_crossing(
    const Army& army,
    std::uint16_t dest_pid,
    std::uint16_t& out_embark_pid,
    std::uint32_t& out_embark_node,
    std::uint32_t& out_land_node,
    std::uint16_t& out_disembark_pid,
    std::uint16_t& out_final_land_pid,
    std::vector<std::uint16_t>& out_land_route,
    std::int64_t& out_total_sec) const noexcept {
    out_embark_pid = world::kNoProvince;
    out_embark_node = kInvalidNavalNode;
    out_land_node = kInvalidNavalNode;
    out_disembark_pid = world::kNoProvince;
    out_final_land_pid = world::kNoProvince;
    out_land_route.clear();
    out_total_sec = 0;

    if (world_ == nullptr ||
        (army.domain != UnitDomain::Land && !is_observation_balloon_only(army)) ||
        army.location_province >= world_->provinces.size() ||
        dest_pid >= world_->provinces.size() ||
        !naval_graph_.is_built()) {
        return false;
    }
    // Rechazar unidades incompatibles con embarque (ej. cañón ferroviario).
    for (const UnitGroup& g : army.units) {
        if (g.quantity <= 0 || g.hp_total <= 0) continue;
        if (g.type == UnitType::RailroadGun || unit_def(config_, g.type).cargo_weight <= 0) {
            return false;
        }
    }

    const std::size_t n = world_->provinces.size();
    const std::uint16_t start = army.location_province;

    // 1. Dijkstra terrestre desde origen hacia todas las provincias alcanzables.
    std::vector<std::int64_t> land_sec(n, std::numeric_limits<std::int64_t>::max());
    std::vector<std::uint16_t> parent(n, world::kNoProvince);
    using QN = std::pair<std::int64_t, std::uint16_t>;
    std::priority_queue<QN, std::vector<QN>, std::greater<QN>> pq;
    land_sec[start] = 0;
    pq.push({0, start});
    while (!pq.empty()) {
        const auto [cs, u] = pq.top();
        pq.pop();
        if (cs != land_sec[u]) continue;
        for (const world::ProvinceNeighbor& nb : world_->provinces[u].neighbors) {
            const std::uint16_t v = nb.province_id;
            if (v >= n) continue;
            float d = 0.0f;
            if (!can_step_between_for_army(army, u, v, d)) continue;
            if (!can_nation_transit(army.owner_nation, world_->provinces[v].nation_id)) continue;
            const std::int64_t hop = compute_hop_seconds(army, u, v, d);
            if (cs + hop < land_sec[v]) {
                land_sec[v] = cs + hop;
                parent[v] = u;
                pq.push({land_sec[v], v});
            }
        }
    }

    // 2. Candidatos de costa de destino (el propio destino si es costero, o costas alcanzables desde destino).
    std::vector<std::pair<std::uint16_t, std::int64_t>> dest_coasts;
    if (world_->provinces[dest_pid].is_coastal &&
        !naval_graph_.ports_for_province(dest_pid).empty()) {
        dest_coasts.push_back({dest_pid, 0});
    } else {
        std::vector<std::int64_t> d_sec(n, std::numeric_limits<std::int64_t>::max());
        std::priority_queue<QN, std::vector<QN>, std::greater<QN>> dpq;
        d_sec[dest_pid] = 0;
        dpq.push({0, dest_pid});
        while (!dpq.empty()) {
            const auto [cs, u] = dpq.top();
            dpq.pop();
            if (cs != d_sec[u]) continue;
            if (world_->provinces[u].is_coastal && !naval_graph_.ports_for_province(u).empty()) {
                dest_coasts.push_back({u, cs});
            }
            for (const world::ProvinceNeighbor& nb : world_->provinces[u].neighbors) {
                const std::uint16_t v = nb.province_id;
                if (v >= n) continue;
                float d = 0.0f;
                if (!can_step_between_for_army(army, v, u, d)) continue;
                if (!can_nation_transit(army.owner_nation, world_->provinces[v].nation_id) &&
                    world_->provinces[v].nation_id != world_->provinces[dest_pid].nation_id) {
                    continue;
                }
                const std::int64_t hop = compute_hop_seconds(army, v, u, d);
                if (cs + hop < d_sec[v]) {
                    d_sec[v] = cs + hop;
                    dpq.push({d_sec[v], v});
                }
            }
        }
    }
    if (dest_coasts.empty()) return false;

    const float trp_spd = std::max(0.5f, unit_def(config_, UnitType::Transport).speed_px_per_hour);
    std::int64_t best_total = std::numeric_limits<std::int64_t>::max();
    std::vector<std::uint32_t> sea_path;
    for (std::size_t epi = 0; epi < n; ++epi) {
        if (land_sec[epi] == std::numeric_limits<std::int64_t>::max()) continue;
        const std::uint16_t ep = static_cast<std::uint16_t>(epi);
        if (!world_->provinces[ep].is_coastal || naval_graph_.ports_for_province(ep).empty()) continue;
        // Limitar coste de embarque
        std::int64_t emb_s = config_.embark_time_seconds;
        if (emb_s > 0 && ep < infra_.size() && infra_[ep].has_harbor &&
            (harbor_active_fn_ == nullptr || harbor_active_fn_(harbor_active_ctx_, ep))) {
            emb_s = std::max<std::int64_t>(60, (emb_s * config_.harbor_amphibious_time_pct) / 100);
        }
        for (const auto& [dp, tail_s] : dest_coasts) {
            if (ep == dp) continue;
            float sea_dist = 0.0f;
            if (!naval_graph_.find_path_between_provinces(ep, dp, sea_path, sea_dist) ||
                sea_path.size() < 2U) {
                continue;
            }
            const std::int64_t sea_s = static_cast<std::int64_t>(
                std::llround((static_cast<double>(sea_dist) / static_cast<double>(trp_spd)) * 3600.0));
            std::int64_t dis_s = config_.disembark_time_seconds;
            if (are_nations_hostile(army.owner_nation, world_->provinces[dp].nation_id)) {
                dis_s = (dis_s * (100 + config_.hostile_landing_extra_time_pct)) / 100;
            }
            if (dis_s > 0 && dp < infra_.size() && infra_[dp].has_harbor &&
                (harbor_active_fn_ == nullptr || harbor_active_fn_(harbor_active_ctx_, dp))) {
                dis_s = std::max<std::int64_t>(60, (dis_s * config_.harbor_amphibious_time_pct) / 100);
            }
            const std::int64_t total_s = land_sec[epi] + emb_s + sea_s + dis_s + tail_s;
            if (total_s < best_total) {
                best_total = total_s;
                out_embark_pid = ep;
                out_embark_node = sea_path.front();
                out_land_node = sea_path.back();
                out_disembark_pid = dp;
                out_final_land_pid = (dp == dest_pid) ? world::kNoProvince : dest_pid;
            }
        }
    }

    if (out_embark_pid == world::kNoProvince) return false;
    out_total_sec = best_total;
    if (out_embark_pid != start) {
        std::uint16_t cur = out_embark_pid;
        while (cur != start && cur != world::kNoProvince) {
            out_land_route.push_back(cur);
            cur = parent[cur];
        }
        std::reverse(out_land_route.begin(), out_land_route.end());
    }
    return true;
}

bool MilitarySystem::plan_auto_embark_to_water(
    const Army& army,
    std::uint32_t goal_naval_node,
    std::uint16_t& out_embark_pid,
    std::uint32_t& out_embark_node,
    std::vector<std::uint16_t>& out_land_route,
    std::int64_t& out_total_sec) const noexcept {
    out_embark_pid = world::kNoProvince;
    out_embark_node = kInvalidNavalNode;
    out_land_route.clear();
    out_total_sec = 0;

    if (world_ == nullptr || army.domain != UnitDomain::Land ||
        army.location_province >= world_->provinces.size() ||
        !naval_graph_.is_built() ||
        naval_graph_.node(goal_naval_node) == nullptr) {
        return false;
    }
    for (const UnitGroup& g : army.units) {
        if (g.quantity <= 0 || g.hp_total <= 0) continue;
        if (g.type == UnitType::RailroadGun || unit_def(config_, g.type).cargo_weight <= 0) {
            return false;
        }
    }

    const std::size_t n = world_->provinces.size();
    const std::uint16_t start = army.location_province;
    std::vector<std::int64_t> land_sec(n, std::numeric_limits<std::int64_t>::max());
    std::vector<std::uint16_t> parent(n, world::kNoProvince);
    using QN = std::pair<std::int64_t, std::uint16_t>;
    std::priority_queue<QN, std::vector<QN>, std::greater<QN>> pq;
    land_sec[start] = 0;
    pq.push({0, start});
    while (!pq.empty()) {
        const auto [cs, u] = pq.top();
        pq.pop();
        if (cs != land_sec[u]) continue;
        for (const world::ProvinceNeighbor& nb : world_->provinces[u].neighbors) {
            const std::uint16_t v = nb.province_id;
            if (v >= n) continue;
            float d = 0.0f;
            if (!can_step_between_for_army(army, u, v, d)) continue;
            if (!can_nation_transit(army.owner_nation, world_->provinces[v].nation_id)) continue;
            const std::int64_t hop = compute_hop_seconds(army, u, v, d);
            if (cs + hop < land_sec[v]) {
                land_sec[v] = cs + hop;
                parent[v] = u;
                pq.push({land_sec[v], v});
            }
        }
    }

    const float trp_spd = std::max(0.5f, unit_def(config_, UnitType::Transport).speed_px_per_hour);
    std::int64_t best_total = std::numeric_limits<std::int64_t>::max();
    std::vector<std::uint32_t> sea_path;
    for (std::size_t epi = 0; epi < n; ++epi) {
        if (land_sec[epi] == std::numeric_limits<std::int64_t>::max()) continue;
        const std::uint16_t ep = static_cast<std::uint16_t>(epi);
        if (!world_->provinces[ep].is_coastal) continue;
        const std::uint32_t pn = naval_graph_.primary_port_for_province(ep);
        if (pn == kInvalidNavalNode) continue;
        float sea_dist = 0.0f;
        if (!naval_graph_.find_path_nodes(pn, goal_naval_node, sea_path, sea_dist) ||
            sea_path.empty()) {
            continue;
        }
        std::int64_t emb_s = config_.embark_time_seconds;
        if (emb_s > 0 && ep < infra_.size() && infra_[ep].has_harbor &&
            (harbor_active_fn_ == nullptr || harbor_active_fn_(harbor_active_ctx_, ep))) {
            emb_s = std::max<std::int64_t>(60, (emb_s * config_.harbor_amphibious_time_pct) / 100);
        }
        const std::int64_t sea_s = static_cast<std::int64_t>(
            std::llround((static_cast<double>(sea_dist) / static_cast<double>(trp_spd)) * 3600.0));
        const std::int64_t total_s = land_sec[epi] + emb_s + sea_s;
        if (total_s < best_total) {
            best_total = total_s;
            out_embark_pid = ep;
            out_embark_node = pn;
        }
    }

    if (out_embark_pid == world::kNoProvince) return false;
    out_total_sec = best_total;
    if (out_embark_pid != start) {
        std::uint16_t cur = out_embark_pid;
        while (cur != start && cur != world::kNoProvince) {
            out_land_route.push_back(cur);
            cur = parent[cur];
        }
        std::reverse(out_land_route.begin(), out_land_route.end());
    }
    return true;
}

bool MilitarySystem::plan_naval_auto_disembark(
    const Army& fleet,
    std::uint16_t dest_pid,
    std::uint32_t& out_land_node,
    std::uint16_t& out_disembark_pid,
    std::uint16_t& out_final_land_pid,
    std::vector<std::uint32_t>& out_sea_path,
    std::int64_t& out_total_sec) const noexcept {
    out_land_node = kInvalidNavalNode;
    out_disembark_pid = world::kNoProvince;
    out_final_land_pid = world::kNoProvince;
    out_sea_path.clear();
    out_total_sec = 0;

    if (world_ == nullptr || fleet.domain != UnitDomain::Naval ||
        !fleet.is_carrying_troops() ||
        dest_pid >= world_->provinces.size() ||
        fleet.naval_node_id == kInvalidNavalNode ||
        !naval_graph_.is_built()) {
        return false;
    }

    // Construir ejército terrestre virtual para evaluar tiempos terrestres desde la playa de desembarco.
    Army land_proxy = {};
    land_proxy.domain = UnitDomain::Land;
    land_proxy.owner_nation = fleet.owner_nation;
    land_proxy.morale = 80;
    land_proxy.state = OperationalState::Active;
    for (const EmbarkedForce& ef : fleet.embarked_forces) {
        if (!ef.units.empty()) {
            land_proxy.owner_nation = ef.owner_nation;
            land_proxy.morale = ef.morale;
            land_proxy.units = ef.units;
            break;
        }
    }
    if (land_proxy.units.empty()) {
        UnitGroup ug = {};
        ug.type = UnitType::Infantry;
        ug.quantity = 1;
        ug.hp_total = 100;
        land_proxy.units.push_back(ug);
    }

    const std::size_t n = world_->provinces.size();
    std::vector<std::pair<std::uint16_t, std::int64_t>> dest_coasts;
    if (world_->provinces[dest_pid].is_coastal &&
        !naval_graph_.ports_for_province(dest_pid).empty()) {
        dest_coasts.push_back({dest_pid, 0});
    } else {
        std::vector<std::int64_t> d_sec(n, std::numeric_limits<std::int64_t>::max());
        using QN = std::pair<std::int64_t, std::uint16_t>;
        std::priority_queue<QN, std::vector<QN>, std::greater<QN>> dpq;
        d_sec[dest_pid] = 0;
        dpq.push({0, dest_pid});
        while (!dpq.empty()) {
            const auto [cs, u] = dpq.top();
            dpq.pop();
            if (cs != d_sec[u]) continue;
            if (world_->provinces[u].is_coastal && !naval_graph_.ports_for_province(u).empty()) {
                dest_coasts.push_back({u, cs});
            }
            for (const world::ProvinceNeighbor& nb : world_->provinces[u].neighbors) {
                const std::uint16_t v = nb.province_id;
                if (v >= n) continue;
                float d = 0.0f;
                if (!can_step_between_for_army(land_proxy, v, u, d)) continue;
                if (!can_nation_transit(land_proxy.owner_nation, world_->provinces[v].nation_id) &&
                    world_->provinces[v].nation_id != world_->provinces[dest_pid].nation_id) {
                    continue;
                }
                const std::int64_t hop = compute_hop_seconds(land_proxy, v, u, d);
                if (cs + hop < d_sec[v]) {
                    d_sec[v] = cs + hop;
                    dpq.push({d_sec[v], v});
                }
            }
        }
    }
    if (dest_coasts.empty()) {
        return false;
    }

    std::int64_t best_total = std::numeric_limits<std::int64_t>::max();
    std::vector<std::uint32_t> cand_sea;
    for (const auto& [dp, tail_s] : dest_coasts) {
        std::int64_t sea_s = 0;
        cand_sea.clear();
        std::uint32_t land_node = kInvalidNavalNode;
        if (dp == fleet.location_province && valid_docked_port(naval_graph_, fleet, dp)) {
            land_node = fleet.naval_node_id;
            cand_sea.push_back(land_node);
        } else {
            float sea_dist = 0.0f;
            if (!naval_graph_.find_path_to_province(fleet.naval_node_id, dp, cand_sea, sea_dist) ||
                !naval_graph_.validate_path(cand_sea) || cand_sea.empty()) {
                continue;
            }
            land_node = cand_sea.back();
            sea_s = static_cast<std::int64_t>(
                compute_naval_route_seconds_impl(config_, naval_graph_, *this, fleet, cand_sea, &geo_scale_));
        }

        std::int64_t dis_s = config_.disembark_time_seconds;
        if (are_nations_hostile(fleet.owner_nation, world_->provinces[dp].nation_id) ||
            !can_nation_transit(fleet.owner_nation, world_->provinces[dp].nation_id)) {
            dis_s = (dis_s * (100 + config_.hostile_landing_extra_time_pct)) / 100;
        }
        if (dis_s > 0 && dp < infra_.size() && infra_[dp].has_harbor &&
            (harbor_active_fn_ == nullptr || harbor_active_fn_(harbor_active_ctx_, dp))) {
            dis_s = std::max<std::int64_t>(60, (dis_s * config_.harbor_amphibious_time_pct) / 100);
        }

        const std::int64_t total_s = sea_s + dis_s + tail_s;
        if (total_s < best_total) {
            best_total = total_s;
            out_land_node = land_node;
            out_disembark_pid = dp;
            out_final_land_pid = (dp == dest_pid) ? world::kNoProvince : dest_pid;
            out_sea_path = cand_sea;
        }
    }

    if (out_disembark_pid == world::kNoProvince || out_land_node == kInvalidNavalNode) {
        return false;
    }
    out_total_sec = best_total;
    return true;
}

core::Error MilitarySystem::order_naval_disembark_at_province(
    std::uint32_t army_id,
    std::uint16_t destination_province) noexcept {
    if (world_ == nullptr || sim_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    Army* fleet = find_army_mut(army_id);
    if (fleet == nullptr || !fleet->is_alive() || fleet->domain != UnitDomain::Naval) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Flota naval no válida");
    }
    if (!fleet->is_carrying_troops()) {
        return core::Error::make(core::ErrorCode::InvalidState, "La flota no transporta tropas embarcadas");
    }
    if (destination_province >= world_->provinces.size()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Provincia destino inexistente");
    }
    if (fleet->active_battle_id != kInvalidMilitaryId) {
        return core::Error::make(core::ErrorCode::InvalidState, "Use Retirada para salir de un combate activo");
    }
    if (fleet->amphibious_state == AmphibiousState::Landing ||
        fleet->amphibious_state == AmphibiousState::PreparingLanding) {
        return core::Error::make(core::ErrorCode::InvalidState, "Ya hay un desembarco en curso");
    }

    // Ya atracada en el puerto destino: desembarcar inmediatamente.
    if (destination_province == fleet->location_province &&
        valid_docked_port(naval_graph_, *fleet, destination_province)) {
        fleet->auto_disembark_pending = false;
        fleet->auto_disembark_province = world::kNoProvince;
        fleet->auto_disembark_final_province = world::kNoProvince;
        return order_disembark(army_id, destination_province, 0, UnitType::Infantry, 0);
    }

    std::uint32_t land_node = kInvalidNavalNode;
    std::uint16_t disembark_pid = world::kNoProvince;
    std::uint16_t final_land_pid = world::kNoProvince;
    std::vector<std::uint32_t> sea_path;
    std::int64_t total_sec = 0;
    if (!plan_naval_auto_disembark(*fleet, destination_province, land_node, disembark_pid,
                                   final_land_pid, sea_path, total_sec)) {
        ++diagnostics_.invalid_routes_rejected;
        set_status_message("Desembarco rechazado: sin puerto o ruta marítima hacia %s.",
                           world_->provinces[destination_province].name.c_str());
        return core::Error::make(core::ErrorCode::InvalidState,
                                 "Sin ruta marítima ni costa alcanzable para desembarcar");
    }

    // Ya en el nodo portuario de la costa de desembarco (aunque location_province no estuviera sincronizada).
    if (land_node == fleet->naval_node_id ||
        (disembark_pid == fleet->location_province && valid_docked_port(naval_graph_, *fleet, disembark_pid))) {
        fleet->location_province = disembark_pid;
        fleet->auto_disembark_pending = false;
        fleet->auto_disembark_province = world::kNoProvince;
        fleet->auto_disembark_final_province = final_land_pid;
        return order_disembark(army_id, disembark_pid, 0, UnitType::Infantry, 0);
    }

    const core::Error merr = issue_naval_move_to_node(army_id, land_node);
    if (!merr.is_ok()) {
        return merr;
    }
    fleet->auto_disembark_pending = true;
    fleet->auto_disembark_province = disembark_pid;
    fleet->auto_disembark_final_province = final_land_pid;
    set_status_message("%s navega hacia %s para desembarcar (~%.1f h).",
                       fleet->name.c_str(),
                       world_->provinces[disembark_pid].name.c_str(),
                       static_cast<double>(total_sec) / 3600.0);
    return core::Error::ok();
}

core::Error MilitarySystem::preview_naval_disembark(
    std::uint32_t army_id,
    std::uint16_t destination_province,
    std::vector<std::uint32_t>& out_sea_nodes,
    std::uint16_t& out_disembark_province,
    std::uint16_t& out_final_province,
    std::int64_t& out_total_seconds,
    float& out_distance_px) const noexcept {
    out_sea_nodes.clear();
    out_disembark_province = world::kNoProvince;
    out_final_province = world::kNoProvince;
    out_total_seconds = 0;
    out_distance_px = 0.0f;

    if (world_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    const Army* fleet = find_army(army_id);
    if (fleet == nullptr || !fleet->is_alive() || fleet->domain != UnitDomain::Naval || !fleet->is_carrying_troops()) {
        return core::Error::make(core::ErrorCode::InvalidState, "La flota no transporta tropas embarcadas");
    }
    if (destination_province >= world_->provinces.size()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Provincia destino inexistente");
    }

    std::uint32_t land_node = kInvalidNavalNode;
    if (!plan_naval_auto_disembark(*fleet, destination_province, land_node,
                                   out_disembark_province, out_final_province,
                                   out_sea_nodes, out_total_seconds)) {
        return core::Error::make(core::ErrorCode::InvalidState, "Sin ruta marítima ni costa alcanzable");
    }
    for (std::size_t i = 0; i + 1U < out_sea_nodes.size(); ++i) {
        const NavalNode* a = naval_graph_.node(out_sea_nodes[i]);
        const NavalNode* b = naval_graph_.node(out_sea_nodes[i + 1U]);
        if (a != nullptr && b != nullptr) {
            out_distance_px += std::hypot(b->x - a->x, b->y - a->y);
        }
    }
    if (out_disembark_province < world_->provinces.size()) {
        if (const NavalNode* ln = naval_graph_.node(land_node)) {
            const auto& dp = world_->provinces[out_disembark_province];
            out_distance_px += std::hypot(dp.center_x - ln->x, dp.center_y - ln->y);
        }
        if (out_final_province < world_->provinces.size() && out_final_province != out_disembark_province) {
            const auto& dp = world_->provinces[out_disembark_province];
            const auto& fp = world_->provinces[out_final_province];
            out_distance_px += std::hypot(fp.center_x - dp.center_x, fp.center_y - dp.center_y);
        }
    }
    return core::Error::ok();
}

core::Error MilitarySystem::start_auto_embark(
    Army& land,
    std::uint16_t embark_pid,
    std::uint32_t embark_node,
    std::uint32_t to_naval_node,
    std::uint16_t disembark_pid,
    std::uint16_t final_land_pid) noexcept {
    if (world_ == nullptr || sim_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    std::int32_t req_weight = 0;
    for (const UnitGroup& g : land.units) {
        if (g.quantity <= 0 || g.hp_total <= 0) continue;
        if (g.type == UnitType::RailroadGun) {
            ++diagnostics_.embark_rejected;
            return core::Error::make(core::ErrorCode::InvalidState,
                                     "El cañón ferroviario no puede embarcarse en transportes marítimos");
        }
        const std::int32_t w = unit_def(config_, g.type).cargo_weight;
        if (w <= 0) {
            ++diagnostics_.embark_rejected;
            return core::Error::make(core::ErrorCode::InvalidState, "La unidad no es compatible con embarque");
        }
        req_weight += g.quantity * w;
    }
    if (req_weight <= 0) {
        return core::Error::make(core::ErrorCode::InvalidState, "No hay unidades embarcables");
    }
    const UnitDefinition& trp_def = unit_def(config_, UnitType::Transport);
    const std::int32_t cap_per_trp = std::max<std::int32_t>(1, trp_def.transport_capacity);
    const std::int32_t trp_qty = (req_weight + cap_per_trp - 1) / cap_per_trp;

    const std::uint32_t land_id = land.id;
    const std::uint8_t owner = land.owner_nation;
    const std::string convoy_name = "Convoy de " + land.name;

    std::uint32_t fleet_id = kInvalidMilitaryId;
    const core::Error cerr = create_empty_army(owner, embark_pid, UnitDomain::Naval,
                                               convoy_name.c_str(), fleet_id);
    if (!cerr.is_ok()) {
        return cerr;
    }

    Army* fleet = find_army_mut(fleet_id);
    Army* land_mut = find_army_mut(land_id);
    if (fleet == nullptr || land_mut == nullptr) {
        return core::Error::make(core::ErrorCode::UnknownError, "Error al crear convoy automático");
    }

    if (const NavalNode* en = naval_graph_.node(embark_node)) {
        fleet->naval_node_id = embark_node;
        fleet->nav_x = en->x;
        fleet->nav_y = en->y;
        fleet->hop_start_x = en->x;
        fleet->hop_start_y = en->y;
        fleet->hop_end_x = en->x;
        fleet->hop_end_y = en->y;
    }
    UnitGroup tg = {};
    tg.unit_id = next_unit_id_++;
    tg.owner_nation = owner;
    tg.type = UnitType::Transport;
    tg.quantity = trp_qty;
    tg.hp_total = trp_qty * trp_def.max_hp;
    tg.state = OperationalState::Active;
    fleet->units.push_back(tg);
    fleet->is_auto_transport = true;
    fleet->auto_embark_to_node = to_naval_node;
    fleet->auto_disembark_pending = (disembark_pid != world::kNoProvince);
    fleet->auto_disembark_province = disembark_pid;
    fleet->auto_disembark_final_province = final_land_pid;

    const core::Error oerr = order_embark(land_id, fleet_id, UnitType::Infantry, 0);
    if (!oerr.is_ok()) {
        destroy_empty_auto_transport(*fleet);
        return oerr;
    }
    return core::Error::ok();
}

core::Error MilitarySystem::order_disembark(
    std::uint32_t transport_army_id,
    std::uint16_t target_province,
    std::uint32_t embarked_army_id,
    UnitType type,
    std::int32_t quantity,
    std::uint32_t* out_op_id) noexcept {
    if (world_ == nullptr || sim_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    Army* fleet = find_army_mut(transport_army_id);
    if (fleet == nullptr || !fleet->is_alive() || fleet->domain != UnitDomain::Naval) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Flota no válida para desembarco");
    }
    if (!fleet->is_carrying_troops()) {
        return core::Error::make(core::ErrorCode::InvalidState, "La flota no transporta tropas embarcadas");
    }
    if (fleet->active_battle_id != kInvalidMilitaryId) {
        return core::Error::make(core::ErrorCode::InvalidState, "No se puede iniciar desembarco en combate");
    }
    if (fleet->amphibious_state == AmphibiousState::Landing ||
        fleet->amphibious_state == AmphibiousState::PreparingLanding) {
        return core::Error::make(core::ErrorCode::InvalidState, "Ya hay un desembarco en curso");
    }

    const std::uint16_t dest_pid = (target_province == world::kNoProvince)
                                       ? fleet->location_province
                                       : target_province;
    if (dest_pid >= world_->provinces.size() || !world_->provinces[dest_pid].is_coastal) {
        return core::Error::make(core::ErrorCode::InvalidState, "El desembarco requiere un puerto o costa válida");
    }
    if (!valid_docked_port(naval_graph_, *fleet, dest_pid) || dest_pid != fleet->location_province) {
        return core::Error::make(core::ErrorCode::InvalidState, "La flota debe atracar primero en el puerto destino");
    }

    EmbarkedForce* ef = nullptr;
    for (EmbarkedForce& cand : fleet->embarked_forces) {
        if (cand.total_quantity() <= 0) continue;
        if (embarked_army_id == kInvalidMilitaryId || cand.army_id == embarked_army_id) {
            ef = &cand;
            break;
        }
    }
    if (ef == nullptr) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Fuerza embarcada no encontrada en la flota");
    }

    if (quantity < 0) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Cantidad de desembarco inválida");
    }
    if (quantity > 0) {
        bool ok_qty = false;
        for (const UnitGroup& g : ef->units) {
            if (g.type == type && g.quantity >= quantity) {
                ok_qty = true;
                break;
            }
        }
        if (!ok_qty) {
            return core::Error::make(core::ErrorCode::InvalidArgument, "Cantidad superior a las tropas embarcadas");
        }
    }

    cancel_move_order(fleet->id);
    const bool hostile = !can_nation_transit(fleet->owner_nation, world_->provinces[dest_pid].nation_id) ||
                         are_nations_hostile(fleet->owner_nation, world_->provinces[dest_pid].nation_id);
    std::int64_t duration = config_.disembark_time_seconds;
    if (hostile && duration > 0) {
        duration = (duration * (100 + config_.hostile_landing_extra_time_pct)) / 100;
    }
    if (duration > 0 && dest_pid < infra_.size() && infra_[dest_pid].has_harbor &&
        (harbor_active_fn_ == nullptr || harbor_active_fn_(harbor_active_ctx_, dest_pid))) {
        duration = std::max<std::int64_t>(60, (duration * config_.harbor_amphibious_time_pct) / 100);
    }

    AmphibiousOperation op = {};
    op.op_id = next_amph_op_id_++;
    op.is_disembark = true;
    op.transport_army_id = fleet->id;
    op.land_army_id = ef->army_id;
    op.province_id = dest_pid;
    op.unit_type = type;
    op.requested_quantity = quantity;
    op.hostile_landing = hostile;
    op.state = AmphibiousState::Landing;
    op.start_time = sim_->current_time();
    op.token = static_cast<std::int64_t>(op.op_id);

    fleet->amphibious_state = AmphibiousState::Landing;
    ef->amphibious_state = AmphibiousState::Landing;

    if (out_op_id != nullptr) {
        *out_op_id = op.op_id;
    }

    if (duration <= 0) {
        op.eta_time = op.start_time;
        execute_disembark_transfer(op, op.start_time);
        return core::Error::ok();
    }

    op.eta_time = op.start_time + duration;
    op.event_id = sim_->schedule_in(
        duration,
        kMilitaryDisembarkCompleteEvent,
        kMilitarySubsystemId,
        22,
        static_cast<std::uint64_t>(op.op_id),
        op.token,
        hostile ? "Desembarco anfibio hostil" : "Desembarco anfibio");
    amphibious_ops_.push_back(op);
    set_status_message("%s en %s (ETA ~%.1f h).",
                       hostile ? "Asalto anfibio" : "Desembarco",
                       world_->provinces[dest_pid].name.c_str(),
                       static_cast<double>(duration) / 3600.0);
    return core::Error::ok();
}

void MilitarySystem::execute_disembark_transfer(
    const AmphibiousOperation& op,
    simulation::WorldTime now) noexcept {
    Army* fleet = find_army_mut(op.transport_army_id);
    if (fleet == nullptr || !fleet->is_alive() ||
        fleet->location_province != op.province_id ||
        !world_->provinces[op.province_id].is_coastal ||
        fleet->active_battle_id != kInvalidMilitaryId) {
        if (fleet != nullptr) {
            fleet->amphibious_state = AmphibiousState::Interrupted;
            for (EmbarkedForce& ef : fleet->embarked_forces) {
                if (ef.army_id == op.land_army_id) {
                    ef.amphibious_state = AmphibiousState::Embarked;
                }
            }
        }
        ++diagnostics_.amphibious_interrupted;
        set_status_message("Desembarco interrumpido: la flota no pudo completar la operación.");
        return;
    }

    std::size_t ef_idx = fleet->embarked_forces.size();
    for (std::size_t i = 0; i < fleet->embarked_forces.size(); ++i) {
        if (fleet->embarked_forces[i].army_id == op.land_army_id) {
            ef_idx = i;
            break;
        }
    }
    if (ef_idx >= fleet->embarked_forces.size()) {
        fleet->amphibious_state = AmphibiousState::None;
        ++diagnostics_.amphibious_interrupted;
        return;
    }

    EmbarkedForce& ef = fleet->embarked_forces[ef_idx];
    const std::string saved_name = ef.name;
    const std::uint8_t saved_owner = ef.owner_nation;
    const std::int32_t saved_morale = ef.morale;
    const std::int32_t saved_org = ef.organization;
    const std::int32_t saved_exp = ef.experience;
    const std::int32_t saved_supply = ef.supply_pct;
    const std::uint32_t saved_army_id = ef.army_id;

    std::vector<UnitGroup> landed_groups;
    bool full_unload = false;

    if (op.requested_quantity == 0) {
        landed_groups = std::move(ef.units);
        ef.units.clear();
        full_unload = true;
    } else {
        std::size_t g_idx = ef.units.size();
        for (std::size_t i = 0; i < ef.units.size(); ++i) {
            if (ef.units[i].type == op.unit_type && ef.units[i].quantity >= op.requested_quantity) {
                g_idx = i;
                break;
            }
        }
        if (g_idx >= ef.units.size()) {
            fleet->amphibious_state = AmphibiousState::None;
            ef.amphibious_state = AmphibiousState::Embarked;
            ++diagnostics_.amphibious_interrupted;
            return;
        }
        UnitGroup& sg = ef.units[g_idx];
        const std::int32_t orig_qty = sg.quantity;
        const std::int32_t orig_hp = sg.hp_total;
        const std::int32_t moved_hp = (op.requested_quantity == orig_qty)
                                          ? orig_hp
                                          : std::max<std::int32_t>(1, (orig_hp * op.requested_quantity) / orig_qty);
        UnitGroup lg = {};
        lg.unit_id = (op.requested_quantity == orig_qty) ? sg.unit_id : next_unit_id_++;
        lg.owner_nation = sg.owner_nation;
        lg.type = sg.type;
        lg.quantity = op.requested_quantity;
        lg.hp_total = moved_hp;
        lg.experience = sg.experience;
        lg.state = OperationalState::Active;
        landed_groups.push_back(lg);

        sg.quantity -= op.requested_quantity;
        sg.hp_total = std::max<std::int32_t>(0, orig_hp - moved_hp);
        ef.units.erase(
            std::remove_if(ef.units.begin(), ef.units.end(),
                           [](const UnitGroup& g) { return g.quantity <= 0 || g.hp_total <= 0; }),
            ef.units.end());
        if (ef.units.empty()) {
            full_unload = true;
        }
    }

    if (full_unload) {
        fleet->embarked_forces.erase(fleet->embarked_forces.begin() + static_cast<std::ptrdiff_t>(ef_idx));
    } else {
        ef.amphibious_state = AmphibiousState::Embarked;
    }
    fleet->amphibious_state = AmphibiousState::None;
    const std::uint16_t auto_final_land_pid =
        (fleet->auto_disembark_final_province != world::kNoProvince)
            ? fleet->auto_disembark_final_province
            : world::kNoProvince;
    const std::uint32_t fleet_id = fleet->id;
    const bool destroy_convoy_after = (fleet->is_auto_transport && fleet->embarked_forces.empty());
    if (destroy_convoy_after) {
        destroy_empty_auto_transport(*fleet);
    }

    // Restaurar el ejército terrestre conservando su ID estable si está libre.
    std::uint32_t landed_id = kInvalidMilitaryId;
    Army* orig_land = find_army_mut(saved_army_id);
    if (orig_land != nullptr && orig_land->units.empty() &&
        orig_land->amphibious_state == AmphibiousState::Embarked) {
        orig_land->owner_nation = saved_owner;
        orig_land->location_province = op.province_id;
        orig_land->origin_province = op.province_id;
        orig_land->destination_province = world::kNoProvince;
        orig_land->route.clear();
        orig_land->route_index = 0;
        orig_land->sub_nodes.clear();
        orig_land->sub_node_index = 0;
        orig_land->has_border_cross = false;
        orig_land->has_road_hold_pos = false;
        orig_land->road_edge_u = world::kNoProvince;
        orig_land->road_edge_v = world::kNoProvince;
        orig_land->has_road_goal_pos = false;
        orig_land->road_goal_province = world::kNoProvince;
        orig_land->road_goal_edge_u = world::kNoProvince;
        orig_land->road_goal_edge_v = world::kNoProvince;
        orig_land->morale = saved_morale;
        orig_land->organization = saved_org;
        orig_land->experience = saved_exp;
        orig_land->supply_pct = saved_supply;
        orig_land->isolated = is_province_isolated(op.province_id, saved_owner);
        orig_land->state = OperationalState::Active;
        orig_land->amphibious_state = AmphibiousState::Completed;
        orig_land->linked_transport_id = kInvalidMilitaryId;
        orig_land->units = std::move(landed_groups);
        landed_id = orig_land->id;
    } else {
        bool all_balloon = !landed_groups.empty();
        for (const UnitGroup& lg : landed_groups) {
            if (lg.type != UnitType::ObservationBalloon) {
                all_balloon = false;
                break;
            }
        }
        create_empty_army(saved_owner, op.province_id,
                          all_balloon ? UnitDomain::Air : UnitDomain::Land,
                          full_unload ? saved_name.c_str() : nullptr, landed_id);
        Army* nl = find_army_mut(landed_id);
        if (nl != nullptr) {
            nl->morale = saved_morale;
            nl->organization = saved_org;
            nl->experience = saved_exp;
            nl->supply_pct = saved_supply;
            nl->amphibious_state = AmphibiousState::Completed;
            nl->units = std::move(landed_groups);
        }
    }
    if (destroy_convoy_after && landed_id != kInvalidMilitaryId) {
        if (Army* fleet_after = find_army_mut(fleet_id)) {
            fleet_after->linked_transport_id = landed_id;
        }
    }

    ++diagnostics_.disembark_completed;
    sync_all_nation_upkeep();

    // Resolver llegada a tierra: combate anfibio si hay defensor enemigo u ocupación si está libre.
    Army* landed = find_army_mut(landed_id);
    if (landed != nullptr && landed->is_alive()) {
        trigger_neutral_trespass_if_needed(landed->owner_nation, op.province_id);
        std::uint32_t enemy_land_id = kInvalidMilitaryId;
        const float amph_r2 = config_.road_contact_radius_px * config_.road_contact_radius_px;
        const auto& op_prov = world_->provinces[op.province_id];
        for (const Army& cand : armies_) {
            if (!cand.is_alive() || cand.id == landed->id ||
                !are_nations_hostile(landed->owner_nation, cand.owner_nation) ||
                cand.domain != UnitDomain::Land ||
                cand.state == OperationalState::Retreating) {
                continue;
            }
            const bool cand_in_transit =
                (cand.move_event_id != simulation::kInvalidEventId && cand.move_eta_time > cand.move_start_time);
            bool hit = (!cand_in_transit && !cand.has_road_hold_pos && cand.location_province == op.province_id);
            if (!hit) {
                float cx = 0.0f, cy = 0.0f;
                army_world_position(cand, now, cx, cy);
                const float dx = cx - op_prov.center_x;
                const float dy = cy - op_prov.center_y;
                hit = ((dx * dx + dy * dy) <= amph_r2);
            }
            if (hit) {
                enemy_land_id = cand.id;
                break;
            }
        }
        if (enemy_land_id != kInvalidMilitaryId) {
            start_battle(landed->id, enemy_land_id, op.province_id, now, /*is_amphibious_assault=*/true);
        } else if (are_nations_hostile(landed->owner_nation, world_->provinces[op.province_id].nation_id)) {
            occupy_province(op.province_id, landed->owner_nation, landed->id, kInvalidMilitaryId, now);
            landed->isolated = is_province_isolated(op.province_id, landed->owner_nation);
            if (auto_final_land_pid != world::kNoProvince && auto_final_land_pid != op.province_id) {
                (void)issue_move_order(landed->id, auto_final_land_pid);
            }
        } else {
            if (auto_final_land_pid != world::kNoProvince && auto_final_land_pid != op.province_id) {
                (void)issue_move_order(landed->id, auto_final_land_pid);
            } else {
                set_status_message("Desembarco completado en %s.",
                                   world_->provinces[op.province_id].name.c_str());
            }
        }
    }
}

void MilitarySystem::handle_embark_complete(
    const simulation::SimulationEvent& ev,
    simulation::WorldTime now) {
    const std::uint32_t op_id = static_cast<std::uint32_t>(ev.payload_a);
    const std::int64_t tok = ev.payload_b;
    for (std::size_t i = 0; i < amphibious_ops_.size(); ++i) {
        if (amphibious_ops_[i].op_id == op_id && amphibious_ops_[i].token == tok &&
            !amphibious_ops_[i].is_disembark) {
            const AmphibiousOperation op = amphibious_ops_[i];
            amphibious_ops_.erase(amphibious_ops_.begin() + static_cast<std::ptrdiff_t>(i));
            execute_embark_transfer(op, now);
            return;
        }
    }
}

void MilitarySystem::handle_disembark_complete(
    const simulation::SimulationEvent& ev,
    simulation::WorldTime now) {
    const std::uint32_t op_id = static_cast<std::uint32_t>(ev.payload_a);
    const std::int64_t tok = ev.payload_b;
    for (std::size_t i = 0; i < amphibious_ops_.size(); ++i) {
        if (amphibious_ops_[i].op_id == op_id && amphibious_ops_[i].token == tok &&
            amphibious_ops_[i].is_disembark) {
            const AmphibiousOperation op = amphibious_ops_[i];
            amphibious_ops_.erase(amphibious_ops_.begin() + static_cast<std::ptrdiff_t>(i));
            execute_disembark_transfer(op, now);
            return;
        }
    }
}

bool MilitarySystem::cancel_amphibious_operation(std::uint32_t army_id) noexcept {
    bool cancelled = false;
    for (std::size_t i = amphibious_ops_.size(); i > 0; --i) {
        const std::size_t idx = i - 1U;
        if (amphibious_ops_[idx].land_army_id == army_id ||
            amphibious_ops_[idx].transport_army_id == army_id) {
            const AmphibiousOperation op = amphibious_ops_[idx];
            if (op.event_id != simulation::kInvalidEventId && sim_ != nullptr) {
                sim_->cancel_event(op.event_id);
            }
            if (!op.is_disembark) {
                Army* land = find_army_mut(op.land_army_id);
                if (land != nullptr && land->amphibious_state == AmphibiousState::PreparingEmbark) {
                    land->amphibious_state = AmphibiousState::Interrupted;
                    land->linked_transport_id = kInvalidMilitaryId;
                }
                Army* fleet = find_army_mut(op.transport_army_id);
                if (fleet != nullptr && fleet->is_auto_transport && fleet->embarked_forces.empty()) {
                    destroy_empty_auto_transport(*fleet);
                }
            } else {
                Army* fleet = find_army_mut(op.transport_army_id);
                if (fleet != nullptr) {
                    fleet->amphibious_state = AmphibiousState::Interrupted;
                    for (EmbarkedForce& ef : fleet->embarked_forces) {
                        if (ef.army_id == op.land_army_id) {
                            ef.amphibious_state = AmphibiousState::Embarked;
                        }
                    }
                }
            }
            amphibious_ops_.erase(amphibious_ops_.begin() + static_cast<std::ptrdiff_t>(idx));
            ++diagnostics_.amphibious_interrupted;
            cancelled = true;
        }
    }
    if (cancelled) {
        set_status_message("Operación anfibia cancelada; las unidades siguen disponibles.");
    }
    return cancelled;
}

void MilitarySystem::cancel_ops_for_fleet(std::uint32_t fleet_id) noexcept {
    cancel_amphibious_operation(fleet_id);
}

void MilitarySystem::apply_damage_to_embarked_cargo(Army& fleet, std::int32_t hull_damage) noexcept {
    if (hull_damage <= 0 || fleet.embarked_forces.empty() || config_.embark_damage_spill_pct <= 0) {
        return;
    }
    const std::int32_t spill = (hull_damage * config_.embark_damage_spill_pct) / 100;
    if (spill <= 0) {
        return;
    }
    std::int32_t total_cargo_hp = 0;
    for (const EmbarkedForce& ef : fleet.embarked_forces) total_cargo_hp += ef.total_hp();
    if (total_cargo_hp <= 0) return;

    for (EmbarkedForce& ef : fleet.embarked_forces) {
        std::int32_t ef_dmg = std::max<std::int32_t>(
            1, static_cast<std::int32_t>((static_cast<std::int64_t>(spill) * ef.total_hp()) / total_cargo_hp));
        for (UnitGroup& g : ef.units) {
            if (ef_dmg <= 0 || g.quantity <= 0 || g.hp_total <= 0) continue;
            const std::int32_t applied = std::min(g.hp_total, ef_dmg);
            g.hp_total -= applied;
            ef_dmg -= applied;
            const std::int32_t max_hp = std::max<std::int32_t>(1, unit_def(config_, g.type).max_hp);
            const std::int32_t alive_qty = (g.hp_total <= 0) ? 0 : (g.hp_total + max_hp - 1) / max_hp;
            const std::int32_t lost = std::max<std::int32_t>(0, g.quantity - alive_qty);
            if (lost > 0) {
                g.quantity = alive_qty;
                diagnostics_.total_units_destroyed += static_cast<std::uint64_t>(lost);
                diagnostics_.embarked_losses_from_sinking += static_cast<std::uint64_t>(lost);
            }
        }
        ef.units.erase(
            std::remove_if(ef.units.begin(), ef.units.end(),
                           [](const UnitGroup& g) { return g.quantity <= 0 || g.hp_total <= 0; }),
            ef.units.end());
        ef.morale = clamp_i32(ef.morale - 3, 0, 100);
    }
    fleet.embarked_forces.erase(
        std::remove_if(fleet.embarked_forces.begin(), fleet.embarked_forces.end(),
                       [](const EmbarkedForce& ef) { return ef.units.empty(); }),
        fleet.embarked_forces.end());
}

std::int32_t MilitarySystem::apply_sinking_casualties(
    Army& fleet,
    std::int32_t loss_pct,
    std::uint16_t survivor_pid) noexcept {
    if (fleet.embarked_forces.empty()) {
        return 0;
    }
    const std::int32_t clamped_loss_pct = clamp_i32(loss_pct, 0, 100);
    const bool valid_coast = (world_ != nullptr && survivor_pid < world_->provinces.size() &&
                              world_->provinces[survivor_pid].is_coastal);
    std::int32_t total_lost = 0;

    for (EmbarkedForce& ef : fleet.embarked_forces) {
        std::vector<UnitGroup> survivors;
        for (UnitGroup& g : ef.units) {
            if (g.quantity <= 0 || g.hp_total <= 0) continue;
            std::int32_t lost = (g.quantity * clamped_loss_pct + 50) / 100;
            lost = clamp_i32(lost, 0, g.quantity);
            const std::int32_t surv = g.quantity - lost;
            if (valid_coast && surv > 0) {
                UnitGroup sg = g;
                sg.quantity = surv;
                sg.hp_total = std::max<std::int32_t>(1, (g.hp_total * surv) / g.quantity);
                survivors.push_back(sg);
                total_lost += lost;
                diagnostics_.total_units_destroyed += static_cast<std::uint64_t>(lost);
                diagnostics_.embarked_losses_from_sinking += static_cast<std::uint64_t>(lost);
            } else {
                total_lost += g.quantity;
                diagnostics_.total_units_destroyed += static_cast<std::uint64_t>(g.quantity);
                diagnostics_.embarked_losses_from_sinking += static_cast<std::uint64_t>(g.quantity);
            }
        }
        if (!survivors.empty()) {
            std::uint32_t sid = kInvalidMilitaryId;
            create_empty_army(ef.owner_nation, survivor_pid, UnitDomain::Land, ef.name.c_str(), sid);
            Army* sa = find_army_mut(sid);
            if (sa != nullptr) {
                sa->morale = clamp_i32(ef.morale - config_.sinking_morale_penalty, 10, 100);
                sa->organization = clamp_i32(ef.organization - 25, 10, 100);
                sa->experience = ef.experience;
                sa->supply_pct = ef.supply_pct;
                sa->amphibious_state = AmphibiousState::Interrupted;
                sa->units = std::move(survivors);
            }
        }
    }

    fleet.embarked_forces.clear();
    sync_all_nation_upkeep();
    return total_lost;
}

std::vector<MilitaryTransportSnapshot> MilitarySystem::capture_transport_snapshots() const {
    std::vector<MilitaryTransportSnapshot> out;
    for (const Army& a : armies_) {
        if (a.domain == UnitDomain::Naval && a.is_alive() &&
            (!a.embarked_forces.empty() || a.amphibious_state != AmphibiousState::None)) {
            MilitaryTransportSnapshot snap = {};
            snap.fleet_army_id = a.id;
            snap.embarked_forces = a.embarked_forces;
            snap.fleet_state = a.amphibious_state;
            out.push_back(std::move(snap));
        }
    }
    return out;
}

bool MilitarySystem::restore_transport_snapshots(
    const std::vector<MilitaryTransportSnapshot>& snapshots) noexcept {
    bool all_ok = true;
    for (const MilitaryTransportSnapshot& snap : snapshots) {
        Army* fleet = find_army_mut(snap.fleet_army_id);
        if (fleet == nullptr || !fleet->is_alive() || fleet->domain != UnitDomain::Naval) {
            all_ok = false;
            continue;
        }
        std::int32_t needed = 0;
        for (const EmbarkedForce& ef : snap.embarked_forces) {
            needed += ef.cargo_weight_used(config_);
        }
        if (needed > fleet->transport_capacity_total(config_)) {
            all_ok = false;
            continue;
        }
        fleet->embarked_forces = snap.embarked_forces;
        fleet->amphibious_state = snap.fleet_state;
    }
    sync_all_nation_upkeep();
    diagnostics_.military_checksum = compute_checksum();
    return all_ok;
}

std::uint64_t MilitarySystem::compute_checksum() const noexcept {
    std::uint64_t h = 14695981039346656037ULL;
    h = fnv1a_mix(h, naval_graph_.compute_checksum());
    h = fnv1a_mix(h, armies_.size());
    for (const Army& a : armies_) {
        h = fnv1a_mix(h, a.id);
        h = fnv1a_mix(h, a.owner_nation);
        h = fnv1a_mix(h, a.location_province);
        if (a.domain == UnitDomain::Naval) {
            h = fnv1a_mix(h, a.naval_node_id);
            h = fnv1a_mix(h, static_cast<std::uint64_t>(static_cast<std::int64_t>(std::lround(a.nav_x * 10.0f))));
            h = fnv1a_mix(h, static_cast<std::uint64_t>(static_cast<std::int64_t>(std::lround(a.nav_y * 10.0f))));
        }
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.state));
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.forced_march ? 1U : 0U));
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.amphibious_state));
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.posture));
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.attack_move ? 1U : 0U));
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.garrison_mode ? 1U : 0U));
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.garrison_province));
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.garrison_entrench_hours));
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.in_supply_range ? 1U : 0U));
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.air_mission));
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.air_mission_province));
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.home_airbase_province));
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.air_autonomy_pct));
        h = fnv1a_mix(h, a.waypoints.size());
        for (const std::uint16_t wp : a.waypoints) h = fnv1a_mix(h, wp);
        h = fnv1a_mix(h, a.naval_waypoints.size());
        for (const std::uint32_t wp : a.naval_waypoints) h = fnv1a_mix(h, wp);
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.has_road_hold_pos ? 1U : 0U));
        if (a.has_road_hold_pos) {
            h = fnv1a_mix(h, static_cast<std::uint64_t>(static_cast<std::int64_t>(std::lround(a.road_hold_x * 10.0f))));
            h = fnv1a_mix(h, static_cast<std::uint64_t>(static_cast<std::int64_t>(std::lround(a.road_hold_y * 10.0f))));
        }
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.has_road_goal_pos ? 1U : 0U));
        if (a.has_road_goal_pos) {
            h = fnv1a_mix(h, static_cast<std::uint64_t>(static_cast<std::int64_t>(std::lround(a.road_goal_x * 10.0f))));
            h = fnv1a_mix(h, static_cast<std::uint64_t>(static_cast<std::int64_t>(std::lround(a.road_goal_y * 10.0f))));
            h = fnv1a_mix(h, a.road_goal_province);
        }
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.is_auto_transport ? 1U : 0U));
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.auto_embark_pending ? 1U : 0U));
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.auto_disembark_pending ? 1U : 0U));
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.delay_until_time));
        h = fnv1a_mix(h, a.delayed_destination_province);
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.bombard_active ? 1U : 0U));
        h = fnv1a_mix(h, a.bombard_target_province);
        h = fnv1a_mix(h, a.bombard_target_army_id);
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.bombard_rounds_fired));
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.bombard_next_fire_time));
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.morale));
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.organization));
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.experience));
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.total_losses));
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.awaiting_spoil_decision ? 1U : 0U));
        h = fnv1a_mix(h, static_cast<std::uint64_t>(a.general_id));
        h = fnv1a_mix(h, a.units.size());
        for (const UnitGroup& g : a.units) {
            h = fnv1a_mix(h, static_cast<std::uint64_t>(g.type));
            h = fnv1a_mix(h, static_cast<std::uint64_t>(g.quantity));
            h = fnv1a_mix(h, static_cast<std::uint64_t>(g.hp_total));
            h = fnv1a_mix(h, static_cast<std::uint64_t>(g.experience));
        }
        h = fnv1a_mix(h, a.embarked_forces.size());
        for (const EmbarkedForce& ef : a.embarked_forces) {
            h = fnv1a_mix(h, ef.army_id);
            h = fnv1a_mix(h, ef.owner_nation);
            h = fnv1a_mix(h, static_cast<std::uint64_t>(ef.morale));
            h = fnv1a_mix(h, static_cast<std::uint64_t>(ef.organization));
            h = fnv1a_mix(h, static_cast<std::uint64_t>(ef.experience));
            h = fnv1a_mix(h, static_cast<std::uint64_t>(ef.amphibious_state));
            for (const UnitGroup& g : ef.units) {
                h = fnv1a_mix(h, static_cast<std::uint64_t>(g.type));
                h = fnv1a_mix(h, static_cast<std::uint64_t>(g.quantity));
                h = fnv1a_mix(h, static_cast<std::uint64_t>(g.hp_total));
                h = fnv1a_mix(h, static_cast<std::uint64_t>(g.experience));
            }
        }
    }
    h = fnv1a_mix(h, generals_.size());
    for (const GeneralState& gs : generals_) {
        h = fnv1a_mix(h, gs.general_id);
        h = fnv1a_mix(h, gs.owner_nation);
        h = fnv1a_mix(h, static_cast<std::uint64_t>(gs.status));
        h = fnv1a_mix(h, static_cast<std::uint64_t>(gs.level));
        h = fnv1a_mix(h, static_cast<std::uint64_t>(gs.xp));
        h = fnv1a_mix(h, gs.attached_army_id);
        h = fnv1a_mix(h, gs.deploy_province_id);
        h = fnv1a_mix(h, static_cast<std::uint64_t>(gs.ready_at_time));
    }
    h = fnv1a_mix(h, player_nation_id_);
    h = fnv1a_mix(h, conflict_defeats_.size());
    for (const ConflictDefeatRecord& dr : conflict_defeats_) {
        h = fnv1a_mix(h, dr.defeat_id);
        h = fnv1a_mix(h, dr.defeated_nation);
        h = fnv1a_mix(h, dr.victor_nation);
        h = fnv1a_mix(h, static_cast<std::uint64_t>(dr.spoils_resolved ? 1U : 0U));
        h = fnv1a_mix(h, dr.spoils.size());
        for (const ConflictSpoilItem& sp : dr.spoils) {
            h = fnv1a_mix(h, sp.item_id);
            h = fnv1a_mix(h, static_cast<std::uint64_t>(sp.unit_type));
            h = fnv1a_mix(h, static_cast<std::uint64_t>(sp.keep ? 1U : 0U));
            h = fnv1a_mix(h, static_cast<std::uint64_t>(sp.resolved ? 1U : 0U));
        }
    }
    for (const ProvinceInfrastructure& pi : infra_) {
        h = fnv1a_mix(h, (pi.has_railroad ? 1ULL : 0ULL) | (pi.has_harbor ? 2ULL : 0ULL) |
                         (pi.railroad_building ? 4ULL : 0ULL) | (pi.harbor_building ? 8ULL : 0ULL));
    }
    h = fnv1a_mix(h, diagnostics_.occupations_completed);
    h = fnv1a_mix(h, diagnostics_.battles_finished);
    h = fnv1a_mix(h, diagnostics_.total_units_destroyed);
    h = fnv1a_mix(h, diagnostics_.embark_completed);
    h = fnv1a_mix(h, diagnostics_.disembark_completed);
    h = fnv1a_mix(h, diagnostics_.embarked_losses_from_sinking);
    h = fnv1a_mix(h, diagnostics_.forced_marches_activated);
    h = fnv1a_mix(h, diagnostics_.railroads_built);
    h = fnv1a_mix(h, diagnostics_.harbors_built);
    h = fnv1a_mix(h, diagnostics_.neutral_trespass_wars);
    h = fnv1a_mix(h, diagnostics_.air_interceptions);
    h = fnv1a_mix(h, diagnostics_.air_patrol_sweeps);
    h = fnv1a_mix(h, diagnostics_.air_rtb_triggered);
    h = fnv1a_mix(h, diagnostics_.waypoints_chained);
    h = fnv1a_mix(h, diagnostics_.attack_moves_engaged);
    h = fnv1a_mix(h, diagnostics_.units_reorganized);
    h = fnv1a_mix(h, diagnostics_.garrison_assignments);
    h = fnv1a_mix(h, diagnostics_.recon_reports_generated);
    h = fnv1a_mix(h, diagnostics_.delays_scheduled);
    h = fnv1a_mix(h, diagnostics_.synchronizations_ordered);
    h = fnv1a_mix(h, diagnostics_.persistent_bombard_ticks);
    return h;
}

namespace {

void write_unit_group(persistence::BinaryWriter& w, const UnitGroup& g) {
    w.write_u32(g.unit_id);
    w.write_u8(g.owner_nation);
    w.write_u8(static_cast<std::uint8_t>(g.type));
    w.write_i32(g.quantity);
    w.write_i32(g.hp_total);
    w.write_i32(g.experience);
    w.write_u8(static_cast<std::uint8_t>(g.state));
}

bool read_unit_group(persistence::BinaryReader& r, UnitGroup& g) noexcept {
    std::uint8_t type_u8 = 0, st_u8 = 0;
    if (!r.read_u32(g.unit_id) || !r.read_u8(g.owner_nation) || !r.read_u8(type_u8) ||
        !r.read_i32(g.quantity) || !r.read_i32(g.hp_total) || !r.read_i32(g.experience) ||
        !r.read_u8(st_u8)) {
        return false;
    }
    g.type = (type_u8 < kUnitTypeCount) ? static_cast<UnitType>(type_u8) : UnitType::Infantry;
    g.state = (st_u8 <= static_cast<std::uint8_t>(OperationalState::Destroyed))
        ? static_cast<OperationalState>(st_u8) : OperationalState::Active;
    return true;
}

} // namespace

bool MilitarySystem::export_binary(std::vector<std::uint8_t>& out) const noexcept {
    try {
        out.clear();
        persistence::BinaryWriter w(out);
        w.write_u32(9U); // schema MIL1 v9

        w.write_u32(static_cast<std::uint32_t>(terrain_profile_.size()));
        for (const ProvinceTerrainInfo& ti : terrain_profile_) {
            w.write_u16(ti.province_id);
            w.write_u8(static_cast<std::uint8_t>(ti.primary_terrain));
            w.write_u8(ti.flags);
            w.write_bool(ti.has_verified_relief);
            w.write_bool(ti.has_verified_forest);
            w.write_bool(ti.has_verified_urban);
        }

        w.write_u32(static_cast<std::uint32_t>(infra_.size()));
        for (const ProvinceInfrastructure& pi : infra_) {
            w.write_u16(pi.province_id);
            w.write_bool(pi.has_railroad);
            w.write_bool(pi.railroad_building);
            w.write_i64(pi.railroad_complete_time);
            w.write_u64(pi.railroad_event_id);
            w.write_i64(pi.railroad_token);
            w.write_bool(pi.has_harbor);
            w.write_bool(pi.harbor_building);
            w.write_i64(pi.harbor_complete_time);
            w.write_u64(pi.harbor_event_id);
            w.write_i64(pi.harbor_token);
        }

        w.write_u32(static_cast<std::uint32_t>(armies_.size()));
        for (const Army& a : armies_) {
            w.write_u32(a.id);
            w.write_str(a.name);
            w.write_u8(a.owner_nation);
            w.write_u8(static_cast<std::uint8_t>(a.domain));
            w.write_u16(a.location_province);
            w.write_u16(a.origin_province);
            w.write_u16(a.destination_province);
            w.write_u32(static_cast<std::uint32_t>(a.route.size()));
            for (const std::uint16_t pid : a.route) w.write_u16(pid);
            w.write_u32(static_cast<std::uint32_t>(a.route_index));

            w.write_u32(a.naval_node_id);
            w.write_f32(a.nav_x);
            w.write_f32(a.nav_y);
            w.write_u32(static_cast<std::uint32_t>(a.naval_route.size()));
            for (const std::uint32_t nid : a.naval_route) w.write_u32(nid);
            w.write_u32(static_cast<std::uint32_t>(a.naval_route_index));
            w.write_f32(a.hop_start_x);
            w.write_f32(a.hop_start_y);
            w.write_f32(a.hop_end_x);
            w.write_f32(a.hop_end_y);

            w.write_i64(a.move_start_time);
            w.write_i64(a.move_eta_time);
            w.write_i64(a.move_token);
            w.write_u64(a.move_event_id);

            w.write_i32(a.morale);
            w.write_i32(a.organization);
            w.write_i32(a.experience);
            w.write_i32(a.supply_pct);
            w.write_bool(a.isolated);
            w.write_bool(a.forced_march);
            w.write_i64(a.forced_march_token);
            w.write_u64(a.forced_march_event_id);
            w.write_u8(static_cast<std::uint8_t>(a.state));
            w.write_u8(static_cast<std::uint8_t>(a.amphibious_state));
            w.write_u32(a.active_battle_id);
            w.write_u32(a.linked_transport_id);
            w.write_i32(a.total_losses);

            // Campos MIL1 v2 (posturas, guarnición, waypoints y operaciones aéreas)
            w.write_bool(a.in_supply_range);
            w.write_u8(static_cast<std::uint8_t>(a.posture));
            w.write_bool(a.attack_move);
            w.write_bool(a.garrison_mode);
            w.write_u16(a.garrison_province);
            w.write_i32(a.garrison_entrench_hours);
            w.write_u32(static_cast<std::uint32_t>(a.waypoints.size()));
            for (const std::uint16_t wp : a.waypoints) w.write_u16(wp);
            w.write_u32(static_cast<std::uint32_t>(a.naval_waypoints.size()));
            for (const std::uint32_t wp : a.naval_waypoints) w.write_u32(wp);
            w.write_u8(static_cast<std::uint8_t>(a.air_mission));
            w.write_u16(a.air_mission_province);
            w.write_u16(a.home_airbase_province);
            w.write_i32(a.air_autonomy_pct);
            w.write_i32(a.patrol_radius_px);

            // Campos MIL1 v3 (red de sub-nodos, Delay y bombardeo horario continuo)
            w.write_u32(static_cast<std::uint32_t>(a.sub_nodes.size()));
            for (const auto& sn : a.sub_nodes) {
                w.write_f32(sn.x);
                w.write_f32(sn.y);
                w.write_u16(sn.province_id);
                w.write_bool(sn.is_border_cross);
            }
            w.write_u32(static_cast<std::uint32_t>(a.sub_node_index));
            w.write_i64(a.delay_until_time);
            w.write_u16(a.delayed_destination_province);
            w.write_bool(a.delayed_attack_move);
            w.write_i64(a.delay_token);
            w.write_u64(a.delay_event_id);
            w.write_bool(a.bombard_active);
            w.write_u16(a.bombard_target_province);
            w.write_i64(a.bombard_token);
            w.write_u64(a.bombard_event_id);
            w.write_i32(a.bombard_rounds_fired);

            // Campos MIL1 v4 (cruce fronterizo, retención en carretera, contacto y objetivo de bombardeo)
            w.write_bool(a.has_border_cross);
            w.write_f32(a.border_cross_x);
            w.write_f32(a.border_cross_y);
            w.write_i64(a.hop_border_time);
            w.write_i64(a.border_token);
            w.write_u64(a.border_event_id);
            w.write_bool(a.has_road_hold_pos);
            w.write_f32(a.road_hold_x);
            w.write_f32(a.road_hold_y);
            w.write_i64(a.contact_token);
            w.write_u64(a.contact_event_id);
            w.write_u32(a.contact_target_army_id);
            w.write_u32(a.bombard_target_army_id);
            w.write_f32(a.bombard_target_x);
            w.write_f32(a.bombard_target_y);
            w.write_i64(a.bombard_next_fire_time);

            // Campos MIL1 v5 (destino libre en carretera y embarque/desembarco automático)
            w.write_bool(a.has_road_goal_pos);
            w.write_f32(a.road_goal_x);
            w.write_f32(a.road_goal_y);
            w.write_u16(a.road_goal_province);
            w.write_bool(a.is_auto_transport);
            w.write_bool(a.auto_embark_pending);
            w.write_u16(a.auto_embark_dest_province);
            w.write_u16(a.auto_embark_final_province);
            w.write_u32(a.auto_embark_from_node);
            w.write_u32(a.auto_embark_to_node);
            w.write_bool(a.auto_disembark_pending);
            w.write_u16(a.auto_disembark_province);
            w.write_u16(a.auto_disembark_final_province);

            // Campos MIL1 v6 (tramo exacto u <-> v de retención y destino en carretera)
            w.write_u16(a.road_edge_u);
            w.write_u16(a.road_edge_v);
            w.write_u16(a.road_goal_edge_u);
            w.write_u16(a.road_goal_edge_v);

            // Campos MIL1 v7 (posición y destino continuos en tramos navales)
            w.write_bool(a.has_naval_hold_pos);
            w.write_u32(a.naval_edge_u);
            w.write_u32(a.naval_edge_v);
            w.write_bool(a.has_naval_goal_pos);
            w.write_f32(a.naval_goal_x);
            w.write_f32(a.naval_goal_y);
            w.write_u32(a.naval_goal_edge_u);
            w.write_u32(a.naval_goal_edge_v);

            // Campos MIL1 v8 (estado de botín pendiente) y v9 (general asignado)
            w.write_bool(a.awaiting_spoil_decision);
            w.write_u16(a.general_id);

            w.write_u32(static_cast<std::uint32_t>(a.units.size()));
            for (const UnitGroup& g : a.units) write_unit_group(w, g);

            w.write_u32(static_cast<std::uint32_t>(a.embarked_forces.size()));
            for (const EmbarkedForce& ef : a.embarked_forces) {
                w.write_u32(ef.army_id);
                w.write_str(ef.name);
                w.write_u8(ef.owner_nation);
                w.write_i32(ef.morale);
                w.write_i32(ef.organization);
                w.write_i32(ef.experience);
                w.write_i32(ef.supply_pct);
                w.write_u8(static_cast<std::uint8_t>(ef.amphibious_state));
                w.write_u32(static_cast<std::uint32_t>(ef.units.size()));
                for (const UnitGroup& g : ef.units) write_unit_group(w, g);
            }
        }

        w.write_u32(static_cast<std::uint32_t>(production_orders_.size()));
        for (const ProductionOrder& po : production_orders_) {
            w.write_u32(po.order_id);
            w.write_u8(po.nation_id);
            w.write_u16(po.province_id);
            w.write_u8(static_cast<std::uint8_t>(po.unit_type));
            w.write_i32(po.quantity);
            w.write_i64(po.start_time);
            w.write_i64(po.completion_time);
            w.write_u64(po.event_id);
            for (std::size_t r = 0; r < economy::kResourceCount; ++r) w.write_i64(po.paid_cost[r]);
        }

        w.write_u32(static_cast<std::uint32_t>(active_battles_.size()));
        for (const ActiveBattle& ab : active_battles_) {
            w.write_u32(ab.battle_id);
            w.write_u16(ab.province_id);
            w.write_u32(ab.attacker_army_id);
            w.write_u32(ab.defender_army_id);
            w.write_u8(ab.attacker_nation);
            w.write_u8(ab.defender_nation);
            w.write_u8(static_cast<std::uint8_t>(ab.domain));
            w.write_u8(static_cast<std::uint8_t>(ab.terrain));
            w.write_i32(ab.defender_bonus_pct);
            w.write_i32(ab.rounds);
            w.write_i64(ab.round_token);
            w.write_i64(ab.start_time);
            w.write_i32(ab.attacker_morale_start);
            w.write_i32(ab.defender_morale_start);
            for (std::size_t u = 0; u < kUnitTypeCount; ++u) w.write_i32(ab.attacker_losses[u]);
            for (std::size_t u = 0; u < kUnitTypeCount; ++u) w.write_i32(ab.defender_losses[u]);
            w.write_bool(ab.is_amphibious_assault);
            w.write_bool(ab.target_is_landing);
            w.write_u64(ab.next_event_id);
            w.write_bool(ab.is_road_skirmish);
            w.write_f32(ab.battle_x);
            w.write_f32(ab.battle_y);
        }

        w.write_u32(static_cast<std::uint32_t>(amphibious_ops_.size()));
        for (const AmphibiousOperation& op : amphibious_ops_) {
            w.write_u32(op.op_id);
            w.write_bool(op.is_disembark);
            w.write_u32(op.transport_army_id);
            w.write_u32(op.land_army_id);
            w.write_u16(op.province_id);
            w.write_u8(static_cast<std::uint8_t>(op.unit_type));
            w.write_i32(op.requested_quantity);
            w.write_bool(op.hostile_landing);
            w.write_u8(static_cast<std::uint8_t>(op.state));
            w.write_i64(op.start_time);
            w.write_i64(op.eta_time);
            w.write_i64(op.token);
            w.write_u64(op.event_id);
        }

        w.write_u32(static_cast<std::uint32_t>(battle_log_head_));
        w.write_u32(static_cast<std::uint32_t>(battle_log_count_));
        for (std::size_t i = 0; i < kBattleLogCapacity; ++i) {
            const BattleReport& br = battle_log_[i];
            w.write_u32(br.battle_id);
            w.write_u16(br.province_id);
            w.write_u16(br.target_province_id);
            w.write_u8(static_cast<std::uint8_t>(br.domain));
            w.write_bool(br.is_ranged_strike);
            w.write_u8(br.attacker_nation);
            w.write_u8(br.defender_nation);
            w.write_u32(br.attacker_army_id);
            w.write_u32(br.defender_army_id);
            w.write_i64(br.start_time);
            w.write_i64(br.end_time);
            w.write_i32(br.rounds);
            w.write_u8(static_cast<std::uint8_t>(br.terrain));
            w.write_i32(br.defender_bonus_pct);
            w.write_i32(br.attacker_morale_start);
            w.write_i32(br.defender_morale_start);
            for (std::size_t u = 0; u < kUnitTypeCount; ++u) w.write_i32(br.attacker_losses[u]);
            for (std::size_t u = 0; u < kUnitTypeCount; ++u) w.write_i32(br.defender_losses[u]);
            w.write_i32(br.attacker_total_lost);
            w.write_i32(br.defender_total_lost);
            w.write_u8(static_cast<std::uint8_t>(br.outcome));
            w.write_bool(br.province_captured);
            w.write_bool(br.is_amphibious_assault);
            w.write_i32(br.embarked_casualties);
            w.write_f32(br.impact_x);
            w.write_f32(br.impact_y);
        }

        w.write_u32(static_cast<std::uint32_t>(territory_log_head_));
        w.write_u32(static_cast<std::uint32_t>(territory_log_count_));
        for (std::size_t i = 0; i < kTerritoryHistoryCapacity; ++i) {
            const TerritoryChangeRecord& tc = territory_log_[i];
            w.write_u32(tc.change_id);
            w.write_i64(tc.world_time);
            w.write_u16(tc.province_id);
            w.write_u8(tc.previous_owner);
            w.write_u8(tc.new_owner);
            w.write_u32(tc.army_id);
            w.write_u32(tc.battle_id);
        }

        w.write_u32(next_army_id_);
        w.write_u32(next_unit_id_);
        w.write_u32(next_order_id_);
        w.write_u32(next_battle_id_);
        w.write_u32(next_change_id_);
        w.write_u32(next_amph_op_id_);
        w.write_u64(next_upkeep_cycle_);
        w.write_u64(last_upkeep_cycle_);
        w.write_fixed_cstr(last_message_, sizeof(last_message_));

        w.write_u64(diagnostics_.total_units_created);
        w.write_u64(diagnostics_.total_units_destroyed);
        w.write_u64(diagnostics_.armies_created);
        w.write_u64(diagnostics_.armies_merged);
        w.write_u64(diagnostics_.armies_split);
        w.write_u64(diagnostics_.moves_ordered);
        w.write_u64(diagnostics_.moves_completed);
        w.write_u64(diagnostics_.moves_cancelled);
        w.write_u64(diagnostics_.invalid_routes_rejected);
        w.write_u64(diagnostics_.battles_started);
        w.write_u64(diagnostics_.battles_finished);
        w.write_u64(diagnostics_.ranged_strikes);
        w.write_u64(diagnostics_.retreats_triggered);
        w.write_u64(diagnostics_.occupations_completed);
        w.write_u64(diagnostics_.upkeep_cycles);
        w.write_u64(diagnostics_.upkeep_shortages);
        w.write_u64(diagnostics_.insufficient_funds_rejections);
        w.write_u64(diagnostics_.embark_completed);
        w.write_u64(diagnostics_.embark_rejected);
        w.write_u64(diagnostics_.disembark_completed);
        w.write_u64(diagnostics_.amphibious_interrupted);
        w.write_u64(diagnostics_.embarked_losses_from_sinking);
        w.write_u64(diagnostics_.forced_marches_activated);
        w.write_u64(diagnostics_.forced_march_ticks);
        w.write_u64(diagnostics_.neutral_trespass_wars);
        w.write_u64(diagnostics_.railroads_built);
        w.write_u64(diagnostics_.harbors_built);
        w.write_u64(diagnostics_.air_interceptions);
        w.write_u64(diagnostics_.air_patrol_sweeps);
        w.write_u64(diagnostics_.air_rtb_triggered);
        w.write_u64(diagnostics_.waypoints_chained);
        w.write_u64(diagnostics_.attack_moves_engaged);
        w.write_u64(diagnostics_.units_reorganized);
        w.write_u64(diagnostics_.garrison_assignments);
        w.write_u64(diagnostics_.recon_reports_generated);
        w.write_u64(diagnostics_.delays_scheduled);
        w.write_u64(diagnostics_.synchronizations_ordered);
        w.write_u64(diagnostics_.persistent_bombard_ticks);
        w.write_u64(diagnostics_.last_event_us);
        w.write_u64(diagnostics_.military_checksum);

        // Bloque MIL1 v8 (derrotas totales y botín naval/aéreo)
        w.write_u8(player_nation_id_);
        w.write_u32(next_defeat_id_);
        w.write_u32(next_spoil_item_id_);
        w.write_u32(static_cast<std::uint32_t>(conflict_defeats_.size()));
        for (const ConflictDefeatRecord& dr : conflict_defeats_) {
            w.write_u32(dr.defeat_id);
            w.write_i64(dr.world_time);
            w.write_u8(dr.defeated_nation);
            w.write_u8(dr.victor_nation);
            w.write_u16(dr.last_province_id);
            w.write_i32(dr.disbanded_land_units);
            w.write_i32(dr.disbanded_land_armies);
            w.write_i32(dr.cancelled_production_orders);
            w.write_bool(dr.spoils_resolved);
            w.write_u32(static_cast<std::uint32_t>(dr.spoils.size()));
            for (const ConflictSpoilItem& sp : dr.spoils) {
                w.write_u32(sp.item_id);
                w.write_u32(sp.source_army_id);
                w.write_u8(static_cast<std::uint8_t>(sp.domain));
                w.write_u8(static_cast<std::uint8_t>(sp.unit_type));
                w.write_i32(sp.hp);
                w.write_i32(sp.experience);
                w.write_u16(sp.location_province);
                w.write_u32(sp.naval_node_id);
                w.write_f32(sp.nav_x);
                w.write_f32(sp.nav_y);
                w.write_bool(sp.keep);
                w.write_bool(sp.resolved);
                w.write_fixed_cstr(sp.unit_label, sizeof(sp.unit_label));
            }
        }
        w.write_i32(hourly_morale_rem_);
        w.write_i32(hourly_org_rem_);
        w.write_u32(hourly_morale_ticks_in_cycle_);

        // Bloque MIL1 v9 (generales históricos por nación)
        w.write_i64(next_general_token_);
        w.write_u32(static_cast<std::uint32_t>(generals_.size()));
        for (const GeneralState& gs : generals_) {
            w.write_u16(gs.general_id);
            w.write_u8(gs.owner_nation);
            w.write_u8(static_cast<std::uint8_t>(gs.status));
            w.write_i32(gs.level);
            w.write_i32(gs.xp);
            w.write_u32(gs.attached_army_id);
            w.write_u16(gs.deploy_province_id);
            w.write_i64(gs.ready_at_time);
            w.write_i64(gs.timer_token);
            w.write_u64(gs.timer_event_id);
            w.write_i32(gs.battles_fought);
            w.write_i32(gs.battles_won);
        }
        return true;
    } catch (...) {
        return false;
    }
}

bool MilitarySystem::import_binary(const std::uint8_t* data, std::size_t size) noexcept {
    if (data == nullptr || size == 0U) return false;
    try {
        persistence::BinaryReader r(data, size);
        std::uint32_t schema = 0;
        if (!r.read_u32(schema) || schema == 0U || schema > 9U) return false;
        const std::size_t saved_units = (schema >= 2U) ? kUnitTypeCount : 11U;

        std::uint32_t tcount = 0;
        if (!r.read_u32(tcount) || tcount > 10000U) return false;
        std::vector<ProvinceTerrainInfo> terrain(tcount);
        for (std::uint32_t i = 0; i < tcount; ++i) {
            ProvinceTerrainInfo& ti = terrain[i];
            std::uint8_t tt = 0;
            if (!r.read_u16(ti.province_id) || !r.read_u8(tt) || !r.read_u8(ti.flags) ||
                !r.read_bool(ti.has_verified_relief) || !r.read_bool(ti.has_verified_forest) ||
                !r.read_bool(ti.has_verified_urban)) {
                return false;
            }
            ti.primary_terrain = (tt < kTerrainTypeCount) ? static_cast<TerrainType>(tt) : TerrainType::Plains;
        }

        std::uint32_t icount = 0;
        if (!r.read_u32(icount) || icount > 10000U) return false;
        std::vector<ProvinceInfrastructure> infra(icount);
        for (std::uint32_t i = 0; i < icount; ++i) {
            ProvinceInfrastructure& pi = infra[i];
            if (!r.read_u16(pi.province_id) || !r.read_bool(pi.has_railroad) ||
                !r.read_bool(pi.railroad_building) || !r.read_i64(pi.railroad_complete_time) ||
                !r.read_u64(pi.railroad_event_id) || !r.read_i64(pi.railroad_token) ||
                !r.read_bool(pi.has_harbor) || !r.read_bool(pi.harbor_building) ||
                !r.read_i64(pi.harbor_complete_time) || !r.read_u64(pi.harbor_event_id) ||
                !r.read_i64(pi.harbor_token)) {
                return false;
            }
        }

        std::uint32_t acount = 0;
        if (!r.read_u32(acount) || acount > 20000U) return false;
        std::vector<Army> armies(acount);
        for (std::uint32_t i = 0; i < acount; ++i) {
            Army& a = armies[i];
            std::uint8_t dom_u8 = 0, st_u8 = 0, amp_u8 = 0;
            if (!r.read_u32(a.id) || !r.read_str(a.name, 256U) || !r.read_u8(a.owner_nation) ||
                !r.read_u8(dom_u8) || !r.read_u16(a.location_province) ||
                !r.read_u16(a.origin_province) || !r.read_u16(a.destination_province)) {
                return false;
            }
            a.domain = (dom_u8 <= static_cast<std::uint8_t>(UnitDomain::Air))
                ? static_cast<UnitDomain>(dom_u8) : UnitDomain::Land;

            std::uint32_t rlen = 0, ridx = 0;
            if (!r.read_u32(rlen) || rlen > 4096U) return false;
            a.route.resize(rlen);
            for (std::uint32_t k = 0; k < rlen; ++k) { if (!r.read_u16(a.route[k])) return false; }
            if (!r.read_u32(ridx)) return false;
            a.route_index = (rlen > 0U && ridx <= rlen) ? ridx : 0U;

            std::uint32_t nrlen = 0, nridx = 0;
            if (!r.read_u32(a.naval_node_id) || !r.read_f32(a.nav_x) || !r.read_f32(a.nav_y) ||
                !r.read_u32(nrlen) || nrlen > 8192U) {
                return false;
            }
            a.naval_route.resize(nrlen);
            for (std::uint32_t k = 0; k < nrlen; ++k) { if (!r.read_u32(a.naval_route[k])) return false; }
            if (!r.read_u32(nridx) || !r.read_f32(a.hop_start_x) || !r.read_f32(a.hop_start_y) ||
                !r.read_f32(a.hop_end_x) || !r.read_f32(a.hop_end_y)) {
                return false;
            }
            a.naval_route_index = (nrlen > 0U && nridx <= nrlen) ? nridx : 0U;

            if (!r.read_i64(a.move_start_time) || !r.read_i64(a.move_eta_time) ||
                !r.read_i64(a.move_token) || !r.read_u64(a.move_event_id) ||
                !r.read_i32(a.morale) || !r.read_i32(a.organization) || !r.read_i32(a.experience) ||
                !r.read_i32(a.supply_pct) || !r.read_bool(a.isolated) || !r.read_bool(a.forced_march) ||
                !r.read_i64(a.forced_march_token) || !r.read_u64(a.forced_march_event_id) ||
                !r.read_u8(st_u8) || !r.read_u8(amp_u8) || !r.read_u32(a.active_battle_id) ||
                !r.read_u32(a.linked_transport_id) || !r.read_i32(a.total_losses)) {
                return false;
            }
            a.state = (st_u8 <= static_cast<std::uint8_t>(OperationalState::Destroyed))
                ? static_cast<OperationalState>(st_u8) : OperationalState::Active;
            a.amphibious_state = (amp_u8 <= static_cast<std::uint8_t>(AmphibiousState::Completed))
                ? static_cast<AmphibiousState>(amp_u8) : AmphibiousState::None;

            if (schema >= 2U) {
                std::uint8_t pos_u8 = 1, airm_u8 = 0;
                std::uint32_t wplen = 0, nwplen = 0;
                if (!r.read_bool(a.in_supply_range) || !r.read_u8(pos_u8) || !r.read_bool(a.attack_move) ||
                    !r.read_bool(a.garrison_mode) || !r.read_u16(a.garrison_province) ||
                    !r.read_i32(a.garrison_entrench_hours) || !r.read_u32(wplen) || wplen > 64U) {
                    return false;
                }
                a.posture = (pos_u8 <= static_cast<std::uint8_t>(CombatPosture::Offensive))
                    ? static_cast<CombatPosture>(pos_u8) : CombatPosture::Defensive;
                a.waypoints.resize(wplen);
                for (std::uint32_t k = 0; k < wplen; ++k) { if (!r.read_u16(a.waypoints[k])) return false; }
                if (!r.read_u32(nwplen) || nwplen > 64U) return false;
                a.naval_waypoints.resize(nwplen);
                for (std::uint32_t k = 0; k < nwplen; ++k) { if (!r.read_u32(a.naval_waypoints[k])) return false; }
                if (!r.read_u8(airm_u8) || !r.read_u16(a.air_mission_province) ||
                    !r.read_u16(a.home_airbase_province) || !r.read_i32(a.air_autonomy_pct) ||
                    !r.read_i32(a.patrol_radius_px)) {
                    return false;
                }
                a.air_mission = (airm_u8 <= static_cast<std::uint8_t>(AirMission::Intercept))
                    ? static_cast<AirMission>(airm_u8) : AirMission::None;
                a.air_autonomy_pct = clamp_i32(a.air_autonomy_pct, 0, 100);
            } else {
                a.in_supply_range = !a.isolated;
                a.posture = CombatPosture::Defensive;
                a.air_autonomy_pct = 100;
                a.home_airbase_province = (a.domain == UnitDomain::Air) ? a.location_province : world::kNoProvince;
            }
            if (schema >= 3U) {
                std::uint32_t snlen = 0, snidx = 0;
                if (!r.read_u32(snlen) || snlen > 64U) return false;
                a.sub_nodes.resize(snlen);
                for (std::uint32_t k = 0; k < snlen; ++k) {
                    if (!r.read_f32(a.sub_nodes[k].x) || !r.read_f32(a.sub_nodes[k].y) ||
                        !r.read_u16(a.sub_nodes[k].province_id) || !r.read_bool(a.sub_nodes[k].is_border_cross)) {
                        return false;
                    }
                }
                if (!r.read_u32(snidx) || !r.read_i64(a.delay_until_time) ||
                    !r.read_u16(a.delayed_destination_province) || !r.read_bool(a.delayed_attack_move) ||
                    !r.read_i64(a.delay_token) || !r.read_u64(a.delay_event_id) ||
                    !r.read_bool(a.bombard_active) || !r.read_u16(a.bombard_target_province) ||
                    !r.read_i64(a.bombard_token) || !r.read_u64(a.bombard_event_id) ||
                    !r.read_i32(a.bombard_rounds_fired)) {
                    return false;
                }
                a.sub_node_index = (snlen > 0U && snidx <= snlen) ? snidx : 0U;
            }
            if (schema >= 4U) {
                if (!r.read_bool(a.has_border_cross) || !r.read_f32(a.border_cross_x) ||
                    !r.read_f32(a.border_cross_y) || !r.read_i64(a.hop_border_time) ||
                    !r.read_i64(a.border_token) || !r.read_u64(a.border_event_id) ||
                    !r.read_bool(a.has_road_hold_pos) || !r.read_f32(a.road_hold_x) ||
                    !r.read_f32(a.road_hold_y) || !r.read_i64(a.contact_token) ||
                    !r.read_u64(a.contact_event_id) || !r.read_u32(a.contact_target_army_id) ||
                    !r.read_u32(a.bombard_target_army_id) || !r.read_f32(a.bombard_target_x) ||
                    !r.read_f32(a.bombard_target_y) || !r.read_i64(a.bombard_next_fire_time)) {
                    return false;
                }
            }

            if (schema >= 5U) {
                if (!r.read_bool(a.has_road_goal_pos) || !r.read_f32(a.road_goal_x) ||
                    !r.read_f32(a.road_goal_y) || !r.read_u16(a.road_goal_province) ||
                    !r.read_bool(a.is_auto_transport) || !r.read_bool(a.auto_embark_pending) ||
                    !r.read_u16(a.auto_embark_dest_province) || !r.read_u16(a.auto_embark_final_province) ||
                    !r.read_u32(a.auto_embark_from_node) || !r.read_u32(a.auto_embark_to_node) ||
                    !r.read_bool(a.auto_disembark_pending) || !r.read_u16(a.auto_disembark_province) ||
                    !r.read_u16(a.auto_disembark_final_province)) {
                    return false;
                }
            }
            if (schema >= 6U) {
                if (!r.read_u16(a.road_edge_u) || !r.read_u16(a.road_edge_v) ||
                    !r.read_u16(a.road_goal_edge_u) || !r.read_u16(a.road_goal_edge_v)) {
                    return false;
                }
            } else if (a.has_road_hold_pos) {
                infer_road_edge_for_point(a, a.road_hold_x, a.road_hold_y, a.road_edge_u, a.road_edge_v);
            }
            if (schema >= 7U) {
                if (!r.read_bool(a.has_naval_hold_pos) || !r.read_u32(a.naval_edge_u) ||
                    !r.read_u32(a.naval_edge_v) || !r.read_bool(a.has_naval_goal_pos) ||
                    !r.read_f32(a.naval_goal_x) || !r.read_f32(a.naval_goal_y) ||
                    !r.read_u32(a.naval_goal_edge_u) || !r.read_u32(a.naval_goal_edge_v)) {
                    return false;
                }
            }
            if (schema >= 8U) {
                if (!r.read_bool(a.awaiting_spoil_decision)) {
                    return false;
                }
            }
            if (schema >= 9U) {
                if (!r.read_u16(a.general_id)) {
                    return false;
                }
            }

            std::uint32_t ulen = 0;
            if (!r.read_u32(ulen) || ulen > 256U) return false;
            a.units.resize(ulen);
            for (std::uint32_t k = 0; k < ulen; ++k) {
                if (!read_unit_group(r, a.units[k])) return false;
            }

            std::uint32_t eflen = 0;
            if (!r.read_u32(eflen) || eflen > 256U) return false;
            a.embarked_forces.resize(eflen);
            for (std::uint32_t k = 0; k < eflen; ++k) {
                EmbarkedForce& ef = a.embarked_forces[k];
                std::uint8_t ef_amp = 0;
                std::uint32_t efulen = 0;
                if (!r.read_u32(ef.army_id) || !r.read_str(ef.name, 256U) ||
                    !r.read_u8(ef.owner_nation) || !r.read_i32(ef.morale) ||
                    !r.read_i32(ef.organization) || !r.read_i32(ef.experience) ||
                    !r.read_i32(ef.supply_pct) || !r.read_u8(ef_amp) ||
                    !r.read_u32(efulen) || efulen > 256U) {
                    return false;
                }
                ef.amphibious_state = (ef_amp <= static_cast<std::uint8_t>(AmphibiousState::Completed))
                    ? static_cast<AmphibiousState>(ef_amp) : AmphibiousState::Embarked;
                ef.units.resize(efulen);
                for (std::uint32_t j = 0; j < efulen; ++j) {
                    if (!read_unit_group(r, ef.units[j])) return false;
                }
            }
        }

        std::uint32_t pocount = 0;
        if (!r.read_u32(pocount) || pocount > 10000U) return false;
        std::vector<ProductionOrder> porders(pocount);
        for (std::uint32_t i = 0; i < pocount; ++i) {
            ProductionOrder& po = porders[i];
            std::uint8_t ut = 0;
            if (!r.read_u32(po.order_id) || !r.read_u8(po.nation_id) || !r.read_u16(po.province_id) ||
                !r.read_u8(ut) || !r.read_i32(po.quantity) || !r.read_i64(po.start_time) ||
                !r.read_i64(po.completion_time) || !r.read_u64(po.event_id)) {
                return false;
            }
            po.unit_type = (ut < kUnitTypeCount) ? static_cast<UnitType>(ut) : UnitType::Infantry;
            for (std::size_t ri = 0; ri < economy::kResourceCount; ++ri) {
                if (!r.read_i64(po.paid_cost[ri])) return false;
            }
        }

        std::uint32_t abcount = 0;
        if (!r.read_u32(abcount) || abcount > 5000U) return false;
        std::vector<ActiveBattle> abattles(abcount);
        for (std::uint32_t i = 0; i < abcount; ++i) {
            ActiveBattle& ab = abattles[i];
            std::uint8_t dom_u8 = 0, ter_u8 = 0;
            if (!r.read_u32(ab.battle_id) || !r.read_u16(ab.province_id) ||
                !r.read_u32(ab.attacker_army_id) || !r.read_u32(ab.defender_army_id) ||
                !r.read_u8(ab.attacker_nation) || !r.read_u8(ab.defender_nation) ||
                !r.read_u8(dom_u8) || !r.read_u8(ter_u8) || !r.read_i32(ab.defender_bonus_pct) ||
                !r.read_i32(ab.rounds) || !r.read_i64(ab.round_token) || !r.read_i64(ab.start_time) ||
                !r.read_i32(ab.attacker_morale_start) || !r.read_i32(ab.defender_morale_start)) {
                return false;
            }
            ab.domain = (dom_u8 <= static_cast<std::uint8_t>(UnitDomain::Air))
                ? static_cast<UnitDomain>(dom_u8) : UnitDomain::Land;
            ab.terrain = (ter_u8 < kTerrainTypeCount) ? static_cast<TerrainType>(ter_u8) : TerrainType::Plains;
            for (std::size_t u = 0; u < saved_units; ++u) { if (!r.read_i32(ab.attacker_losses[u])) return false; }
            for (std::size_t u = 0; u < saved_units; ++u) { if (!r.read_i32(ab.defender_losses[u])) return false; }
            if (!r.read_bool(ab.is_amphibious_assault) || !r.read_bool(ab.target_is_landing) ||
                !r.read_u64(ab.next_event_id)) {
                return false;
            }
            if (schema >= 4U) {
                if (!r.read_bool(ab.is_road_skirmish) || !r.read_f32(ab.battle_x) || !r.read_f32(ab.battle_y)) {
                    return false;
                }
            }
        }

        std::uint32_t opcount = 0;
        if (!r.read_u32(opcount) || opcount > 5000U) return false;
        std::vector<AmphibiousOperation> ops(opcount);
        for (std::uint32_t i = 0; i < opcount; ++i) {
            AmphibiousOperation& op = ops[i];
            std::uint8_t ut = 0, st = 0;
            if (!r.read_u32(op.op_id) || !r.read_bool(op.is_disembark) ||
                !r.read_u32(op.transport_army_id) || !r.read_u32(op.land_army_id) ||
                !r.read_u16(op.province_id) || !r.read_u8(ut) || !r.read_i32(op.requested_quantity) ||
                !r.read_bool(op.hostile_landing) || !r.read_u8(st) || !r.read_i64(op.start_time) ||
                !r.read_i64(op.eta_time) || !r.read_i64(op.token) || !r.read_u64(op.event_id)) {
                return false;
            }
            op.unit_type = (ut < kUnitTypeCount) ? static_cast<UnitType>(ut) : UnitType::Infantry;
            op.state = (st <= static_cast<std::uint8_t>(AmphibiousState::Completed))
                ? static_cast<AmphibiousState>(st) : AmphibiousState::None;
        }

        std::uint32_t blh = 0, blc = 0;
        if (!r.read_u32(blh) || !r.read_u32(blc) ||
            blh >= kBattleLogCapacity || blc > kBattleLogCapacity) {
            return false;
        }
        std::array<BattleReport, kBattleLogCapacity> blog = {};
        for (std::size_t i = 0; i < kBattleLogCapacity; ++i) {
            BattleReport& br = blog[i];
            std::uint8_t dom_u8 = 0, ter_u8 = 0, out_u8 = 0;
            if (!r.read_u32(br.battle_id) || !r.read_u16(br.province_id) ||
                !r.read_u16(br.target_province_id) || !r.read_u8(dom_u8) ||
                !r.read_bool(br.is_ranged_strike) || !r.read_u8(br.attacker_nation) ||
                !r.read_u8(br.defender_nation) || !r.read_u32(br.attacker_army_id) ||
                !r.read_u32(br.defender_army_id) || !r.read_i64(br.start_time) ||
                !r.read_i64(br.end_time) || !r.read_i32(br.rounds) || !r.read_u8(ter_u8) ||
                !r.read_i32(br.defender_bonus_pct) || !r.read_i32(br.attacker_morale_start) ||
                !r.read_i32(br.defender_morale_start)) {
                return false;
            }
            for (std::size_t u = 0; u < saved_units; ++u) { if (!r.read_i32(br.attacker_losses[u])) return false; }
            for (std::size_t u = 0; u < saved_units; ++u) { if (!r.read_i32(br.defender_losses[u])) return false; }
            if (!r.read_i32(br.attacker_total_lost) || !r.read_i32(br.defender_total_lost) ||
                !r.read_u8(out_u8) || !r.read_bool(br.province_captured) ||
                !r.read_bool(br.is_amphibious_assault) || !r.read_i32(br.embarked_casualties)) {
                return false;
            }
            if (schema >= 4U) {
                if (!r.read_f32(br.impact_x) || !r.read_f32(br.impact_y)) {
                    return false;
                }
            }
            br.domain = (dom_u8 <= static_cast<std::uint8_t>(UnitDomain::Air))
                ? static_cast<UnitDomain>(dom_u8) : UnitDomain::Land;
            br.terrain = (ter_u8 < kTerrainTypeCount) ? static_cast<TerrainType>(ter_u8) : TerrainType::Plains;
            br.outcome = (out_u8 <= static_cast<std::uint8_t>(BattleOutcome::MutualExhaustion))
                ? static_cast<BattleOutcome>(out_u8) : BattleOutcome::Ongoing;
        }

        std::uint32_t tlh = 0, tlc = 0;
        if (!r.read_u32(tlh) || !r.read_u32(tlc) ||
            tlh >= kTerritoryHistoryCapacity || tlc > kTerritoryHistoryCapacity) {
            return false;
        }
        std::array<TerritoryChangeRecord, kTerritoryHistoryCapacity> tlog = {};
        for (std::size_t i = 0; i < kTerritoryHistoryCapacity; ++i) {
            TerritoryChangeRecord& tc = tlog[i];
            if (!r.read_u32(tc.change_id) || !r.read_i64(tc.world_time) ||
                !r.read_u16(tc.province_id) || !r.read_u8(tc.previous_owner) ||
                !r.read_u8(tc.new_owner) || !r.read_u32(tc.army_id) || !r.read_u32(tc.battle_id)) {
                return false;
            }
        }

        std::uint32_t n_aid = 1, n_uid = 1, n_oid = 1, n_bid = 1, n_cid = 1, n_opid = 1;
        std::uint64_t n_up = 1, l_up = 0;
        char lmsg[128] = {};
        if (!r.read_u32(n_aid) || !r.read_u32(n_uid) || !r.read_u32(n_oid) ||
            !r.read_u32(n_bid) || !r.read_u32(n_cid) || !r.read_u32(n_opid) ||
            !r.read_u64(n_up) || !r.read_u64(l_up) || !r.read_fixed_cstr(lmsg, sizeof(lmsg))) {
            return false;
        }

        MilitaryDiagnostics diag = {};
        if (!r.read_u64(diag.total_units_created) || !r.read_u64(diag.total_units_destroyed) ||
            !r.read_u64(diag.armies_created) || !r.read_u64(diag.armies_merged) ||
            !r.read_u64(diag.armies_split) || !r.read_u64(diag.moves_ordered) ||
            !r.read_u64(diag.moves_completed) || !r.read_u64(diag.moves_cancelled) ||
            !r.read_u64(diag.invalid_routes_rejected) || !r.read_u64(diag.battles_started) ||
            !r.read_u64(diag.battles_finished) || !r.read_u64(diag.ranged_strikes) ||
            !r.read_u64(diag.retreats_triggered) || !r.read_u64(diag.occupations_completed) ||
            !r.read_u64(diag.upkeep_cycles) || !r.read_u64(diag.upkeep_shortages) ||
            !r.read_u64(diag.insufficient_funds_rejections) || !r.read_u64(diag.embark_completed) ||
            !r.read_u64(diag.embark_rejected) || !r.read_u64(diag.disembark_completed) ||
            !r.read_u64(diag.amphibious_interrupted) || !r.read_u64(diag.embarked_losses_from_sinking) ||
            !r.read_u64(diag.forced_marches_activated) || !r.read_u64(diag.forced_march_ticks) ||
            !r.read_u64(diag.neutral_trespass_wars) || !r.read_u64(diag.railroads_built) ||
            !r.read_u64(diag.harbors_built)) {
            return false;
        }
        if (schema >= 2U) {
            if (!r.read_u64(diag.air_interceptions) || !r.read_u64(diag.air_patrol_sweeps) ||
                !r.read_u64(diag.air_rtb_triggered) || !r.read_u64(diag.waypoints_chained) ||
                !r.read_u64(diag.attack_moves_engaged) || !r.read_u64(diag.units_reorganized) ||
                !r.read_u64(diag.garrison_assignments) || !r.read_u64(diag.recon_reports_generated)) {
                return false;
            }
        }
        if (schema >= 3U) {
            if (!r.read_u64(diag.delays_scheduled) ||
                !r.read_u64(diag.synchronizations_ordered) ||
                !r.read_u64(diag.persistent_bombard_ticks)) {
                return false;
            }
        }
        if (!r.read_u64(diag.last_event_us) || !r.read_u64(diag.military_checksum)) {
            return false;
        }

        std::uint8_t loaded_player = world::kNoNation;
        std::uint32_t n_defeat_id = 1U;
        std::uint32_t n_spoil_id = 1U;
        std::vector<ConflictDefeatRecord> defeats;
        if (schema >= 8U) {
            std::uint32_t dcount = 0U;
            if (!r.read_u8(loaded_player) || !r.read_u32(n_defeat_id) ||
                !r.read_u32(n_spoil_id) || !r.read_u32(dcount) || dcount > 2048U) {
                return false;
            }
            defeats.resize(dcount);
            for (std::uint32_t i = 0; i < dcount; ++i) {
                ConflictDefeatRecord& dr = defeats[i];
                std::uint32_t spcount = 0U;
                if (!r.read_u32(dr.defeat_id) || !r.read_i64(dr.world_time) ||
                    !r.read_u8(dr.defeated_nation) || !r.read_u8(dr.victor_nation) ||
                    !r.read_u16(dr.last_province_id) || !r.read_i32(dr.disbanded_land_units) ||
                    !r.read_i32(dr.disbanded_land_armies) || !r.read_i32(dr.cancelled_production_orders) ||
                    !r.read_bool(dr.spoils_resolved) || !r.read_u32(spcount) || spcount > 8192U) {
                    return false;
                }
                dr.spoils.resize(spcount);
                for (std::uint32_t j = 0; j < spcount; ++j) {
                    ConflictSpoilItem& sp = dr.spoils[j];
                    std::uint8_t dom_b = 0U, ut_b = 0U;
                    if (!r.read_u32(sp.item_id) || !r.read_u32(sp.source_army_id) ||
                        !r.read_u8(dom_b) || !r.read_u8(ut_b) || !r.read_i32(sp.hp) ||
                        !r.read_i32(sp.experience) || !r.read_u16(sp.location_province) ||
                        !r.read_u32(sp.naval_node_id) || !r.read_f32(sp.nav_x) ||
                        !r.read_f32(sp.nav_y) || !r.read_bool(sp.keep) ||
                        !r.read_bool(sp.resolved) ||
                        !r.read_fixed_cstr(sp.unit_label, sizeof(sp.unit_label))) {
                        return false;
                    }
                    sp.domain = (dom_b <= static_cast<std::uint8_t>(UnitDomain::Air))
                        ? static_cast<UnitDomain>(dom_b) : UnitDomain::Naval;
                    sp.unit_type = (ut_b < kUnitTypeCount)
                        ? static_cast<UnitType>(ut_b) : UnitType::Cruiser;
                }
            }
        }

        std::int32_t h_mrem = 0;
        std::int32_t h_orem = 0;
        std::uint32_t h_mticks = 0U;
        if (r.remaining() >= 12U) {
            if (!r.read_i32(h_mrem) || !r.read_i32(h_orem) || !r.read_u32(h_mticks)) {
                return false;
            }
        }

        std::int64_t n_gtok = 1LL;
        std::vector<GeneralState> loaded_gens;
        bool has_loaded_gens = false;
        if (schema >= 9U && r.remaining() >= 12U) {
            std::uint32_t gcount = 0U;
            if (!r.read_i64(n_gtok) || !r.read_u32(gcount) || gcount > 4096U) {
                return false;
            }
            loaded_gens.resize(gcount);
            for (std::uint32_t i = 0; i < gcount; ++i) {
                GeneralState& gs = loaded_gens[i];
                std::uint8_t st_b = 0U;
                if (!r.read_u16(gs.general_id) || !r.read_u8(gs.owner_nation) || !r.read_u8(st_b) ||
                    !r.read_i32(gs.level) || !r.read_i32(gs.xp) || !r.read_u32(gs.attached_army_id) ||
                    !r.read_u16(gs.deploy_province_id) || !r.read_i64(gs.ready_at_time) ||
                    !r.read_i64(gs.timer_token) || !r.read_u64(gs.timer_event_id) ||
                    !r.read_i32(gs.battles_fought) || !r.read_i32(gs.battles_won)) {
                    return false;
                }
                gs.status = (st_b <= static_cast<std::uint8_t>(GeneralStatus::Recovering))
                    ? static_cast<GeneralStatus>(st_b) : GeneralStatus::Ready;
                gs.level = clamp_i32(gs.level, 1, kMaxGeneralLevel);
            }
            has_loaded_gens = true;
        }

        terrain_profile_ = std::move(terrain);
        infra_ = std::move(infra);
        armies_ = std::move(armies);
        production_orders_ = std::move(porders);
        active_battles_ = std::move(abattles);
        amphibious_ops_ = std::move(ops);
        battle_log_ = blog;
        battle_log_head_ = blh;
        battle_log_count_ = blc;
        territory_log_ = tlog;
        territory_log_head_ = tlh;
        territory_log_count_ = tlc;
        next_army_id_ = n_aid;
        next_unit_id_ = n_uid;
        next_order_id_ = n_oid;
        next_battle_id_ = n_bid;
        next_change_id_ = n_cid;
        next_amph_op_id_ = n_opid;
        next_upkeep_cycle_ = n_up;
        last_upkeep_cycle_ = l_up;
        hourly_morale_rem_ = h_mrem;
        hourly_org_rem_ = h_orem;
        hourly_morale_ticks_in_cycle_ = h_mticks;
        player_nation_id_ = (schema >= 8U) ? loaded_player : world::kNoNation;
        next_defeat_id_ = n_defeat_id;
        next_spoil_item_id_ = n_spoil_id;
        conflict_defeats_ = std::move(defeats);
        if (has_loaded_gens) {
            next_general_token_ = n_gtok;
            generals_ = std::move(loaded_gens);
        } else {
            init_nation_generals((sim_ != nullptr) ? sim_->current_time() : 0);
        }
        std::memcpy(last_message_, lmsg, sizeof(last_message_));
        diagnostics_ = diag;
        recompute_map_metrics();
        diagnostics_.military_checksum = compute_checksum();
        map_dirty_ = true;
        return true;
    } catch (...) {
        return false;
    }
}

// ============================================================================
// Sistema de Generales históricos por nación
// ============================================================================

void MilitarySystem::init_nation_generals(simulation::WorldTime now) {
    generals_.clear();
    next_general_token_ = 1LL;
    if (world_ == nullptr) return;
    const std::int32_t day = static_cast<std::int32_t>(std::max<std::int64_t>(0, now) / 86400LL) + 1;
    for (std::size_t ni = 0; ni < world_->nations.size(); ++ni) {
        const std::uint8_t nid = static_cast<std::uint8_t>(ni);
        const auto cat = generals_catalog_for_nation(world_->nations[ni].name.c_str(), nid);
        for (const GeneralSpec* spec : cat) {
            if (spec == nullptr) continue;
            GeneralState st = {};
            st.general_id = spec->id;
            st.owner_nation = nid;
            st.status = (day >= spec->unlock_day) ? GeneralStatus::Ready : GeneralStatus::Locked;
            st.level = 1;
            generals_.push_back(st);
        }
    }
}

GeneralState* MilitarySystem::find_general_state_mut(
    std::uint8_t nation_id,
    std::uint16_t general_id) noexcept {
    for (GeneralState& gs : generals_) {
        if (gs.owner_nation == nation_id && gs.general_id == general_id) {
            return &gs;
        }
    }
    return nullptr;
}

const GeneralState* MilitarySystem::find_general_state(
    std::uint8_t nation_id,
    std::uint16_t general_id) const noexcept {
    for (const GeneralState& gs : generals_) {
        if (gs.owner_nation == nation_id && gs.general_id == general_id) {
            return &gs;
        }
    }
    return nullptr;
}

std::vector<const GeneralState*> MilitarySystem::generals_for_nation(std::uint8_t nation_id) const noexcept {
    std::vector<const GeneralState*> out;
    for (const GeneralState& gs : generals_) {
        if (gs.owner_nation == nation_id) {
            out.push_back(&gs);
        }
    }
    return out;
}

std::int32_t MilitarySystem::active_general_count(std::uint8_t nation_id) const noexcept {
    std::int32_t cnt = 0;
    for (const GeneralState& gs : generals_) {
        if (gs.owner_nation == nation_id &&
            (gs.status == GeneralStatus::Mobilizing ||
             gs.status == GeneralStatus::Deployed ||
             gs.status == GeneralStatus::Recovering)) {
            ++cnt;
        }
    }
    return cnt;
}

std::int32_t MilitarySystem::ready_general_count(std::uint8_t nation_id) const noexcept {
    std::int32_t cnt = 0;
    for (const GeneralState& gs : generals_) {
        if (gs.owner_nation == nation_id && gs.status == GeneralStatus::Ready) {
            ++cnt;
        }
    }
    return cnt;
}

void MilitarySystem::update_general_unlocks(std::int32_t campaign_day) noexcept {
    for (GeneralState& gs : generals_) {
        if (gs.status != GeneralStatus::Locked) continue;
        const GeneralSpec* spec = find_general_spec(gs.general_id);
        if (spec != nullptr && campaign_day >= spec->unlock_day) {
            gs.status = GeneralStatus::Ready;
        }
    }
}

std::int32_t MilitarySystem::army_general_skill_pct(
    const Army& army,
    GeneralSkillType skill) const noexcept {
    if (army.general_id == kInvalidGeneralId) return 0;
    const GeneralState* gs = find_general_state(army.owner_nation, army.general_id);
    const GeneralSpec* spec = find_general_spec(army.general_id);
    if (gs == nullptr || spec == nullptr || gs->status != GeneralStatus::Deployed) {
        return 0;
    }
    std::int32_t total = 0;
    for (const GeneralSkill& sk : spec->skills) {
        if (sk.type == skill) {
            total += evaluate_general_skill_value(sk, gs->level);
        }
    }
    return total;
}

bool MilitarySystem::can_deploy_general(
    std::uint8_t nation_id,
    std::uint16_t general_id,
    std::uint16_t province_id,
    const char** out_reason_es) const noexcept {
    auto fail = [&](const char* msg) -> bool {
        if (out_reason_es != nullptr) *out_reason_es = msg;
        return false;
    };
    if (world_ == nullptr || nation_id >= world_->nations.size() || province_id >= world_->provinces.size()) {
        return fail("Provincia o nación inválida");
    }
    const GeneralSpec* spec = find_general_spec(general_id);
    const GeneralState* gs = find_general_state(nation_id, general_id);
    if (spec == nullptr || gs == nullptr) {
        return fail("General no pertenece al alto mando de esta nación");
    }
    if (gs->status == GeneralStatus::Locked) return fail("Aún bloqueado por día de campaña");
    if (gs->status == GeneralStatus::Mobilizing) return fail("El general ya está movilizándose");
    if (gs->status == GeneralStatus::Deployed) return fail("Ya está al mando de un regimiento");
    if (gs->status == GeneralStatus::Recovering) return fail("En recuperación tras derrota (12 h)");
    if (active_general_count(nation_id) >= kMaxActiveGeneralsPerNation) {
        return fail("Límite de 5 generales activos alcanzado");
    }
    if (world_->provinces[province_id].nation_id != nation_id) {
        return fail("Solo puedes desplegar en provincias propias");
    }
    const std::int32_t morale = (province_morale_fn_ != nullptr)
        ? province_morale_fn_(province_morale_ctx_, province_id)
        : 80;
    if (morale < kGeneralDeployMinMorale) {
        return fail("La moral provincial es inferior al 65%");
    }
    if (spec->specialty == GeneralSpecialty::Naval) {
        if (!world_->provinces[province_id].is_coastal ||
            naval_graph_.primary_port_for_province(province_id) == kInvalidNavalNode) {
            return fail("Un almirante requiere una provincia costera con puerto");
        }
        bool has_free_fleet = false;
        for (const Army& a : armies_) {
            if (a.is_alive() && a.owner_nation == nation_id && a.domain == UnitDomain::Naval &&
                a.location_province == province_id && a.general_id == kInvalidGeneralId &&
                a.active_battle_id == kInvalidMilitaryId) {
                has_free_fleet = true;
                break;
            }
        }
        if (!has_free_fleet) {
            return fail("Requiere una flota amiga libre atracada en el puerto");
        }
    }
    if (out_reason_es != nullptr) *out_reason_es = "";
    return true;
}

core::Error MilitarySystem::deploy_general(
    std::uint8_t nation_id,
    std::uint16_t general_id,
    std::uint16_t province_id,
    std::uint32_t* out_army_id) noexcept {
    if (out_army_id != nullptr) *out_army_id = kInvalidMilitaryId;
    if (world_ == nullptr || sim_ == nullptr) {
        return core::Error::make(core::ErrorCode::NotInitialized, "Sistema militar no inicializado");
    }
    const char* reason = "";
    if (!can_deploy_general(nation_id, general_id, province_id, &reason)) {
        return core::Error::make(core::ErrorCode::InvalidState, reason[0] ? reason : "Despliegue no permitido");
    }
    GeneralState* gs = find_general_state_mut(nation_id, general_id);
    const GeneralSpec* spec = find_general_spec(general_id);
    if (gs == nullptr || spec == nullptr) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "General no encontrado");
    }
    if (gs->timer_event_id != simulation::kInvalidEventId) {
        sim_->cancel_event(gs->timer_event_id);
        gs->timer_event_id = simulation::kInvalidEventId;
    }

    const simulation::WorldTime now = sim_->current_time();
    gs->status = GeneralStatus::Mobilizing;
    gs->deploy_province_id = province_id;
    gs->attached_army_id = kInvalidMilitaryId;
    gs->ready_at_time = now + kGeneralMobilizeSeconds;
    gs->timer_token = ++next_general_token_;
    const std::uint64_t pack =
        (static_cast<std::uint64_t>(nation_id) << 16U) | static_cast<std::uint64_t>(general_id);
    gs->timer_event_id = sim_->schedule_in(
        kGeneralMobilizeSeconds,
        kMilitaryGeneralReadyEvent,
        kMilitarySubsystemId,
        24,
        pack,
        gs->timer_token,
        "Movilización de general");

    set_status_message("%s se moviliza hacia %s (2 h).",
                       spec->name, world_->provinces[province_id].name.c_str());
    return core::Error::ok();
}

void MilitarySystem::handle_general_ready(
    const simulation::SimulationEvent& ev,
    simulation::WorldTime now) {
    const std::uint8_t nid = static_cast<std::uint8_t>((ev.payload_a >> 16U) & 0xFFU);
    const std::uint16_t gid = static_cast<std::uint16_t>(ev.payload_a & 0xFFFFU);
    GeneralState* gs = find_general_state_mut(nid, gid);
    const GeneralSpec* spec = find_general_spec(gid);
    if (gs == nullptr || spec == nullptr || gs->status != GeneralStatus::Mobilizing ||
        gs->timer_token != ev.payload_b) {
        return;
    }
    gs->timer_event_id = simulation::kInvalidEventId;
    gs->ready_at_time = 0;

    std::uint16_t pid = gs->deploy_province_id;
    if (pid >= world_->provinces.size() || world_->provinces[pid].nation_id != nid) {
        pid = world::kNoProvince;
        if (nid < world_->nations.size() && !world_->nations[nid].provinces.empty()) {
            pid = world_->nations[nid].provinces.front();
        }
    }
    if (pid == world::kNoProvince) {
        gs->status = GeneralStatus::Ready;
        gs->deploy_province_id = world::kNoProvince;
        return;
    }

    auto find_best_army_in = [&](std::uint16_t target_pid, UnitDomain dom) -> Army* {
        Army* best = nullptr;
        std::int32_t best_qty = -1;
        for (Army& a : armies_) {
            if (!a.is_alive() || a.owner_nation != nid || a.domain != dom ||
                a.location_province != target_pid || a.general_id != kInvalidGeneralId ||
                a.active_battle_id != kInvalidMilitaryId) {
                continue;
            }
            const std::int32_t q = a.total_quantity();
            if (q > best_qty) {
                best_qty = q;
                best = &a;
            }
        }
        return best;
    };

    Army* target_army = nullptr;
    if (spec->specialty == GeneralSpecialty::Naval) {
        target_army = find_best_army_in(pid, UnitDomain::Naval);
        if (target_army == nullptr) {
            for (Army& a : armies_) {
                if (a.is_alive() && a.owner_nation == nid && a.domain == UnitDomain::Naval &&
                    a.general_id == kInvalidGeneralId && a.active_battle_id == kInvalidMilitaryId) {
                    target_army = &a;
                    pid = a.location_province;
                    break;
                }
            }
        }
        if (target_army == nullptr) {
            gs->status = GeneralStatus::Ready;
            gs->deploy_province_id = world::kNoProvince;
            set_status_message("%s regresó al cuartel: no había flota libre disponible.", spec->name);
            return;
        }
    } else {
        if (spec->specialty == GeneralSpecialty::Air) {
            target_army = find_best_army_in(pid, UnitDomain::Air);
        }
        if (target_army == nullptr) {
            target_army = find_best_army_in(pid, UnitDomain::Land);
        }
        if (target_army == nullptr) {
            std::uint32_t created_id = kInvalidMilitaryId;
            char cname[64];
            std::snprintf(cname, sizeof(cname), "C.G. %s", spec->name);
            if (spawn_units_direct(nid, pid, UnitType::Infantry, 1, &created_id, cname).is_ok()) {
                target_army = find_army_mut(created_id);
            }
        }
    }

    if (target_army == nullptr) {
        gs->status = GeneralStatus::Ready;
        gs->deploy_province_id = world::kNoProvince;
        return;
    }

    target_army->general_id = gid;
    gs->status = GeneralStatus::Deployed;
    gs->attached_army_id = target_army->id;
    gs->deploy_province_id = target_army->location_province;
    rescale_active_hop(*target_army, now);
    set_status_message("%s asumió el mando en %s.",
                       spec->name,
                       (target_army->location_province < world_->provinces.size())
                           ? world_->provinces[target_army->location_province].name.c_str()
                           : "el frente");
}

void MilitarySystem::handle_general_recover(
    const simulation::SimulationEvent& ev,
    simulation::WorldTime now) {
    (void)now;
    const std::uint8_t nid = static_cast<std::uint8_t>((ev.payload_a >> 16U) & 0xFFU);
    const std::uint16_t gid = static_cast<std::uint16_t>(ev.payload_a & 0xFFFFU);
    GeneralState* gs = find_general_state_mut(nid, gid);
    const GeneralSpec* spec = find_general_spec(gid);
    if (gs == nullptr || gs->status != GeneralStatus::Recovering || gs->timer_token != ev.payload_b) {
        return;
    }
    gs->status = GeneralStatus::Ready;
    gs->attached_army_id = kInvalidMilitaryId;
    gs->deploy_province_id = world::kNoProvince;
    gs->ready_at_time = 0;
    gs->timer_event_id = simulation::kInvalidEventId;
    if (spec != nullptr) {
        set_status_message("%s recuperado y listo en el cuartel general.", spec->name);
    }
}

core::Error MilitarySystem::recall_general(
    std::uint8_t nation_id,
    std::uint16_t general_id) noexcept {
    GeneralState* gs = find_general_state_mut(nation_id, general_id);
    const GeneralSpec* spec = find_general_spec(general_id);
    if (gs == nullptr || spec == nullptr) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "General no encontrado");
    }
    if (gs->status == GeneralStatus::Mobilizing) {
        if (sim_ != nullptr && gs->timer_event_id != simulation::kInvalidEventId) {
            sim_->cancel_event(gs->timer_event_id);
        }
        gs->status = GeneralStatus::Ready;
        gs->timer_event_id = simulation::kInvalidEventId;
        gs->ready_at_time = 0;
        gs->deploy_province_id = world::kNoProvince;
        gs->attached_army_id = kInvalidMilitaryId;
        set_status_message("Movilización de %s cancelada.", spec->name);
        return core::Error::ok();
    }
    if (gs->status != GeneralStatus::Deployed) {
        return core::Error::make(core::ErrorCode::InvalidState, "El general no está desplegado actualmente");
    }
    Army* army = find_army_mut(gs->attached_army_id);
    if (army != nullptr) {
        if (army->active_battle_id != kInvalidMilitaryId) {
            return core::Error::make(core::ErrorCode::InvalidState,
                                     "No se puede retirar a un general en pleno combate");
        }
        if (army->general_id == general_id) {
            army->general_id = kInvalidGeneralId;
            if (sim_ != nullptr) {
                rescale_active_hop(*army, sim_->current_time());
            }
        }
    }
    gs->status = GeneralStatus::Ready;
    gs->attached_army_id = kInvalidMilitaryId;
    gs->deploy_province_id = world::kNoProvince;
    gs->ready_at_time = 0;
    gs->timer_event_id = simulation::kInvalidEventId;
    set_status_message("%s regresó al cuartel general.", spec->name);
    return core::Error::ok();
}

void MilitarySystem::handle_general_on_army_lost(
    Army& army,
    simulation::WorldTime now) noexcept {
    if (army.general_id == kInvalidGeneralId) return;
    const std::uint16_t gid = army.general_id;
    army.general_id = kInvalidGeneralId;
    GeneralState* gs = find_general_state_mut(army.owner_nation, gid);
    if (gs == nullptr) return;
    if (sim_ != nullptr && gs->timer_event_id != simulation::kInvalidEventId) {
        sim_->cancel_event(gs->timer_event_id);
    }
    gs->status = GeneralStatus::Recovering;
    gs->attached_army_id = kInvalidMilitaryId;
    gs->deploy_province_id = world::kNoProvince;
    gs->ready_at_time = now + kGeneralRecoverySeconds;
    gs->timer_event_id = simulation::kInvalidEventId;
    if (sim_ != nullptr) {
        gs->timer_token = ++next_general_token_;
        const std::uint64_t pack =
            (static_cast<std::uint64_t>(army.owner_nation) << 16U) | static_cast<std::uint64_t>(gid);
        gs->timer_event_id = sim_->schedule_in(
            kGeneralRecoverySeconds,
            kMilitaryGeneralRecoverEvent,
            kMilitarySubsystemId,
            24,
            pack,
            gs->timer_token,
            "Recuperación de general");
    }
}

void MilitarySystem::award_general_xp(
    std::uint32_t army_id,
    std::int32_t xp_gain,
    bool battle_won) noexcept {
    const Army* army = find_army(army_id);
    if (army == nullptr || army->general_id == kInvalidGeneralId || xp_gain <= 0) return;
    GeneralState* gs = find_general_state_mut(army->owner_nation, army->general_id);
    if (gs == nullptr || gs->status != GeneralStatus::Deployed) return;
    ++gs->battles_fought;
    if (battle_won) ++gs->battles_won;
    if (gs->level >= kMaxGeneralLevel) return;
    gs->xp += xp_gain;
    while (gs->level < kMaxGeneralLevel) {
        const std::int32_t req = general_xp_threshold_for_next_level(gs->level);
        if (req <= 0 || gs->xp < req) break;
        ++gs->level;
    }
}

} // namespace engine::military
