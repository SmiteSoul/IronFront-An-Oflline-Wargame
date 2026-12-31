#include "engine/economy/economy_system.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>

#include "engine/logging/logger.hpp"
#include "engine/persistence/binary_codec.hpp"
#include "engine/platform/platform.hpp"
#include "engine/simulation/simulation_state.hpp"

namespace engine::economy {

namespace {

std::uint64_t mix_geo_hash(std::uint64_t seed, std::uint32_t a, std::uint32_t b, std::uint32_t c) noexcept {
    std::uint64_t h = seed ^ 0x9E3779B97F4A7C15ULL;
    h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(a));
    h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(b));
    h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(c));
    h ^= (h >> 30U);
    h *= 0xBF58476D1CE4E5B9ULL;
    h ^= (h >> 27U);
    return h;
}

ResourceSubtype default_subtype_for(ResourceId rid) noexcept {
    switch (rid) {
        case ResourceId::Grain: return ResourceSubtype::Grain;
        case ResourceId::Fish:  return ResourceSubtype::Fish;
        case ResourceId::Wood:  return ResourceSubtype::Timber;
        case ResourceId::Iron:  return ResourceSubtype::IronOre;
        case ResourceId::Coal:  return ResourceSubtype::Coal;
        case ResourceId::Oil:   return ResourceSubtype::Oil;
        case ResourceId::Gas:   return ResourceSubtype::Gas;
        case ResourceId::Money: return ResourceSubtype::Commerce;
        default:                return ResourceSubtype::General;
    }
}

std::int32_t clamp_days_depletion(std::int64_t stock, std::int64_t net_flow) noexcept {
    if (net_flow >= 0) {
        return -1;
    }
    if (stock <= 0) {
        return 0;
    }
    const std::int64_t burn = -net_flow;
    const std::int64_t days = stock / burn;
    if (days > 9999) {
        return 9999;
    }
    return static_cast<std::int32_t>(days);
}

std::int64_t clamp_forecast_stock(std::int64_t stock, std::int64_t net_flow, std::int64_t days, std::int64_t max_cap) noexcept {
    const std::int64_t max_delta = (net_flow >= 0)
        ? (max_cap / std::max<std::int64_t>(1, days))
        : -(max_cap / std::max<std::int64_t>(1, days));
    const std::int64_t clamped_flow = (net_flow >= 0)
        ? std::min(net_flow, max_delta)
        : std::max(net_flow, max_delta);
    const std::int64_t delta = clamped_flow * days;
    if (delta >= 0) {
        return (stock > max_cap - delta) ? max_cap : (stock + delta);
    }
    const std::int64_t loss = -delta;
    return (loss >= stock) ? 0 : (stock - loss);
}

} // namespace

void EconomySystem::reset() noexcept {
    nations_.clear();
    provinces_.clear();
    seen_event_ids_.fill(simulation::kInvalidEventId);
    seen_head_ = 0;
    seen_count_ = 0;
    last_applied_cycle_ = 0;
    next_cycle_number_ = 1;
    next_tx_id_ = 1;
    tx_log_.fill(EconomicTransaction{});
    tx_head_ = 0;
    tx_count_ = 0;
    shortage_log_.fill(ShortageWarning{});
    shortage_head_ = 0;
    shortage_count_ = 0;
    diagnostics_ = EconomyDiagnostics{};
    hourly_accum_.clear();
    next_hour_number_ = 1;
    last_applied_hour_ = 0;
    sim_ = nullptr;
}

ResourceId EconomySystem::assign_primary_resource(
    const world::WorldMap& world,
    const world::Province& province,
    std::uint64_t mean_area) const noexcept {
    const std::uint32_t lat_pct =
        (world.height > 0)
            ? static_cast<std::uint32_t>((province.center_y * 100.0f) / static_cast<float>(world.height))
            : 50U;
    const std::uint64_t roll =
        mix_geo_hash(world.params.seed, province.id, province.is_coastal ? 1U : 0U, lat_pct) % 100ULL;

    if (province.is_coastal) {
        if (roll < 26ULL) return ResourceId::Fish;
        if (roll < 36ULL) return ResourceId::Grain;
        if (roll < 58ULL) return ResourceId::Wood;
        if (roll < 74ULL) return ResourceId::Money;
        if (roll < 84ULL) return ResourceId::Coal;
        if (roll < 90ULL) return ResourceId::Iron;
        if (roll < 95ULL) return ResourceId::Gas;
        return ResourceId::Oil;
    }

    const bool large_area = (mean_area > 0ULL) && (static_cast<std::uint64_t>(province.area_pixels) >= mean_area);
    if (lat_pct >= 58U && roll < 34ULL) {
        return ResourceId::Grain;
    }
    if (large_area && roll < 28ULL) {
        return ResourceId::Coal;
    }
    if (roll < 26ULL) return ResourceId::Grain;
    if (roll < 44ULL) return ResourceId::Iron;
    if (roll < 62ULL) return ResourceId::Coal;
    if (roll < 74ULL) return ResourceId::Wood;
    if (roll < 84ULL) return ResourceId::Gas;
    if (roll < 92ULL) return ResourceId::Oil;
    return ResourceId::Money;
}

core::Error EconomySystem::initialize(
    const world::WorldMap& world,
    simulation::SimulationManager& sim,
    const EconomyConfig& config) {
    reset();
    config_ = config;
    if (config_.cycle_interval_seconds <= 0) {
        config_.cycle_interval_seconds = simulation::kSecondsPerDay;
    }
    if (config_.max_stock_cap <= 0) {
        config_.max_stock_cap = 1000000000000LL;
    }
    if (config_.min_reserve_days < 1) {
        config_.min_reserve_days = 1;
    }

    if (world.nations.empty() || world.provinces.empty()) {
        ++diagnostics_.validation_errors;
        return core::Error::make(
            core::ErrorCode::InvalidArgument,
            localization::tr(localization::StringId::ErrEconomyInvalidWorld));
    }

    sim_ = &sim;
    sim_->scheduler().unregister_subsystem(kEconomySubsystemId);
    sim_->scheduler().register_subsystem(this);

    std::uint64_t total_area = 0;
    for (const world::Province& p : world.provinces) {
        total_area += static_cast<std::uint64_t>(p.area_pixels);
    }
    const std::uint64_t mean_area = total_area / static_cast<std::uint64_t>(world.provinces.size());
    const std::uint64_t large_threshold = (mean_area * 115ULL) / 100ULL;

    nations_.resize(world.nations.size());
    hourly_accum_.assign(world.nations.size(), HourlyAccum{});
    for (std::size_t i = 0; i < world.nations.size(); ++i) {
        NationalEconomy& nat = nations_[i];
        nat.nation_id = world.nations[i].id;
        nat.province_count = 0;
        nat.sliders = ConsumptionSliders{};
        nat.ic_sliders = IcAllocationSliders{};
        nat.ic = IndustrialCapacityState{};
        nat.ic.supplies_stock = std::max<std::int64_t>(0, config_.initial_supplies_stock);
        nat.reserve_policy = ReservePolicyDays{
            config_.min_reserve_days,
            config_.desired_reserve_days,
            config_.max_reserve_days};
        nat.has_custom_reserve_policy = false;
        nat.crisis = CrisisMeasuresState{};
        for (std::size_t r = 0; r < kResourceCount; ++r) {
            nat.resources[r].stock = std::clamp<std::int64_t>(
                config_.initial_stock[r], 0, config_.max_stock_cap);
        }
    }

    provinces_.resize(world.provinces.size());
    for (std::size_t i = 0; i < world.provinces.size(); ++i) {
        const world::Province& wp = world.provinces[i];
        ProvinceEconomy& pe = provinces_[i];
        pe.province_id = wp.id;
        pe.nation_id = wp.nation_id;
        pe.primary_resource = assign_primary_resource(world, wp, mean_area);
        pe.primary_subtype = default_subtype_for(pe.primary_resource);

        const auto r_idx = static_cast<std::size_t>(pe.primary_resource);
        pe.base_production = std::max<std::int64_t>(0, config_.base_production_by_resource[r_idx]);

        std::int32_t mod_pct = wp.is_coastal ? config_.coastal_modifier_pct : config_.inland_modifier_pct;
        if (static_cast<std::uint64_t>(wp.area_pixels) >= large_threshold) {
            mod_pct += config_.large_area_bonus_pct;
        }
        pe.modifier_pct = std::max<std::int32_t>(0, mod_pct);
        pe.effective_production = (pe.base_production * static_cast<std::int64_t>(pe.modifier_pct)) / 100LL;

        pe.tax_income = config_.base_tax_per_province + (wp.is_coastal ? config_.coastal_tax_bonus : 0);
        if (pe.primary_resource == ResourceId::Money) {
            pe.tax_income += pe.effective_production;
        }

        if (pe.nation_id < nations_.size()) {
            ++nations_[pe.nation_id].province_count;
        }
    }

    recalculate_national_aggregates();
    schedule_next_cycle(sim_->current_time());
    if (hourly_flows_active()) {
        schedule_next_hourly(sim_->current_time());
    }
    diagnostics_.economy_checksum = compute_checksum();

    ENGINE_LOG_INFO(
        "econ",
        "Sistema económico inicializado | naciones=%zu | provincias=%zu | recursos=%zu | ciclo=%llds",
        nations_.size(),
        provinces_.size(),
        kResourceCount,
        static_cast<long long>(config_.cycle_interval_seconds));
    return core::Error::ok();
}

core::Error EconomySystem::initialize_with_provinces(
    const world::WorldMap& world,
    simulation::SimulationManager& sim,
    const EconomyConfig& config,
    const std::vector<ProvinceEconomy>& province_overrides) {
    reset();
    config_ = config;
    if (config_.cycle_interval_seconds <= 0) {
        config_.cycle_interval_seconds = simulation::kSecondsPerDay;
    }
    if (config_.max_stock_cap <= 0) {
        config_.max_stock_cap = 1000000000000LL;
    }
    if (config_.min_reserve_days < 1) {
        config_.min_reserve_days = 1;
    }

    if (world.nations.empty() || world.provinces.empty() ||
        province_overrides.size() != world.provinces.size()) {
        ++diagnostics_.validation_errors;
        return core::Error::make(
            core::ErrorCode::InvalidArgument,
            localization::tr(localization::StringId::ErrEconomyInvalidWorld));
    }

    sim_ = &sim;
    sim_->scheduler().unregister_subsystem(kEconomySubsystemId);
    sim_->scheduler().register_subsystem(this);

    nations_.resize(world.nations.size());
    hourly_accum_.assign(world.nations.size(), HourlyAccum{});
    for (std::size_t i = 0; i < world.nations.size(); ++i) {
        NationalEconomy& nat = nations_[i];
        nat.nation_id = world.nations[i].id;
        nat.province_count = 0;
        nat.sliders = ConsumptionSliders{};
        nat.ic_sliders = IcAllocationSliders{};
        nat.ic = IndustrialCapacityState{};
        nat.ic.supplies_stock = std::max<std::int64_t>(0, config_.initial_supplies_stock);
        nat.reserve_policy = ReservePolicyDays{
            config_.min_reserve_days,
            config_.desired_reserve_days,
            config_.max_reserve_days};
        nat.has_custom_reserve_policy = false;
        nat.crisis = CrisisMeasuresState{};
        for (std::size_t r = 0; r < kResourceCount; ++r) {
            nat.resources[r].stock = std::clamp<std::int64_t>(
                config_.initial_stock[r], 0, config_.max_stock_cap);
        }
    }

    provinces_ = province_overrides;
    for (ProvinceEconomy& pe : provinces_) {
        pe.base_production = std::max<std::int64_t>(0, pe.base_production);
        pe.modifier_pct = std::max<std::int32_t>(0, pe.modifier_pct);
        pe.effective_production = std::max<std::int64_t>(
            0, (pe.base_production * static_cast<std::int64_t>(pe.modifier_pct)) / 100LL);
        if (pe.has_secondary_resource) {
            pe.secondary_resource = pe.primary_resource;
            pe.secondary_subtype = pe.primary_subtype;
            pe.secondary_base_production = pe.base_production;
            pe.secondary_production = pe.effective_production;
        } else {
            pe.secondary_resource = pe.primary_resource;
            pe.secondary_subtype = pe.primary_subtype;
            pe.secondary_base_production = 0;
            pe.secondary_production = 0;
        }
        pe.tax_income = std::max<std::int64_t>(0, pe.tax_income);
        if (pe.nation_id < nations_.size()) {
            ++nations_[pe.nation_id].province_count;
        }
    }

    recalculate_national_aggregates();
    schedule_next_cycle(sim_->current_time());
    if (hourly_flows_active()) {
        schedule_next_hourly(sim_->current_time());
    }
    diagnostics_.economy_checksum = compute_checksum();

    ENGINE_LOG_INFO(
        "econ",
        "Economía real inicializada | naciones=%zu | regiones=%zu | recursos=%zu | ciclo=%llds",
        nations_.size(),
        provinces_.size(),
        kResourceCount,
        static_cast<long long>(config_.cycle_interval_seconds));
    return core::Error::ok();
}

void EconomySystem::normalize_ic_sliders(IcAllocationSliders& s) const noexcept {
    std::int32_t sum = 0;
    for (std::size_t c = 0; c < kIcCategoryCount; ++c) {
        s.share_pct[c] = std::clamp<std::int32_t>(s.share_pct[c], 0, 100);
        sum += s.share_pct[c];
    }
    if (sum == 100) {
        return;
    }
    if (sum == 0) {
        s.share_pct = {30, 25, 25, 10, 10};
        return;
    }
    std::int32_t diff = 100 - sum;
    if (diff > 0) {
        for (std::size_t c = 0; c < kIcCategoryCount && diff > 0; ++c) {
            if (!s.locked[c]) {
                const std::int32_t add = std::min<std::int32_t>(diff, 100 - s.share_pct[c]);
                s.share_pct[c] += add;
                diff -= add;
            }
        }
        if (diff > 0) {
            for (std::size_t c = 0; c < kIcCategoryCount && diff > 0; ++c) {
                const std::int32_t add = std::min<std::int32_t>(diff, 100 - s.share_pct[c]);
                s.share_pct[c] += add;
                diff -= add;
            }
        }
    } else {
        std::int32_t excess = -diff;
        for (std::size_t i = 0; i < kIcCategoryCount && excess > 0; ++i) {
            const std::size_t c = kIcCategoryCount - 1U - i;
            if (!s.locked[c] && s.share_pct[c] > 0) {
                const std::int32_t sub = std::min<std::int32_t>(excess, s.share_pct[c]);
                s.share_pct[c] -= sub;
                excess -= sub;
            }
        }
        if (excess > 0) {
            for (std::size_t i = 0; i < kIcCategoryCount && excess > 0; ++i) {
                const std::size_t c = kIcCategoryCount - 1U - i;
                if (s.share_pct[c] > 0) {
                    const std::int32_t sub = std::min<std::int32_t>(excess, s.share_pct[c]);
                    s.share_pct[c] -= sub;
                    excess -= sub;
                }
            }
        }
    }
}

void EconomySystem::auto_distribute_ic(NationalEconomy& nat) noexcept {
    IcAllocationSliders& s = nat.ic_sliders;
    normalize_ic_sliders(s);

    std::int32_t locked_sum = 0;
    std::size_t unlocked_count = 0;
    for (std::size_t c = 0; c < kIcCategoryCount; ++c) {
        if (s.locked[c]) {
            locked_sum += s.share_pct[c];
        } else {
            ++unlocked_count;
        }
    }
    if (unlocked_count == 0U) {
        return;
    }
    const std::int32_t remaining = std::max<std::int32_t>(0, 100 - locked_sum);
    if (remaining == 0) {
        for (std::size_t c = 0; c < kIcCategoryCount; ++c) {
            if (!s.locked[c]) {
                s.share_pct[c] = 0;
            }
        }
        return;
    }

    const std::size_t c_cg   = static_cast<std::size_t>(IcCategory::ConsumerGoods);
    const std::size_t c_prod = static_cast<std::size_t>(IcCategory::Production);
    const std::size_t c_sup  = static_cast<std::size_t>(IcCategory::Supplies);
    const std::size_t c_rein = static_cast<std::size_t>(IcCategory::Reinforcements);
    const std::size_t c_upgr = static_cast<std::size_t>(IcCategory::Upgrades);

    std::array<std::int64_t, kIcCategoryCount> weight = {};
    const std::int32_t eff = std::max<std::int32_t>(1, nat.ic.effective_ic);
    for (std::size_t c = 0; c < kIcCategoryCount; ++c) {
        if (s.locked[c]) {
            continue;
        }
        weight[c] = static_cast<std::int64_t>(std::max<std::int32_t>(0, nat.ic.needed_ic[c])) * 100LL;
    }

    // Prioridad de Bienes de consumo (reduce disenso y sostiene ingresos reales en crisis).
    if (!s.locked[c_cg]) {
        if (nat.crisis.stage >= CrisisStage::SuspendOptionalExpenses || nat.crisis.debt_balance > 0) {
            weight[c_cg] = std::max<std::int64_t>(weight[c_cg], static_cast<std::int64_t>(eff) * 55LL);
            if (nat.crisis.stage >= CrisisStage::FiscalRecoveryProtocol) {
                weight[c_cg] = std::max<std::int64_t>(weight[c_cg], static_cast<std::int64_t>(eff) * 80LL);
            }
        } else if (s.prioritize_consumer_goods || nat.ic.dissent_pct >= 5) {
            weight[c_cg] = (weight[c_cg] * 125LL) / 100LL;
        }
    }
    if (!s.locked[c_rein] && s.prioritize_reinforcements && nat.ic.damaged_army_hp_missing > 0) {
        weight[c_rein] = (weight[c_rein] * 160LL) / 100LL;
    }
    if (nat.crisis.reduces_military_spending) {
        if (!s.locked[c_rein]) weight[c_rein] /= 2LL;
        if (!s.locked[c_upgr]) weight[c_upgr] /= 2LL;
    }
    if (nat.crisis.throttles_low_priority_constructions && !s.locked[c_prod]) {
        weight[c_prod] = (weight[c_prod] * std::max<std::int32_t>(35, nat.crisis.construction_speed_cap_pct)) / 100LL;
    }

    // Si hay margen de CI sobrante, volcar excedente a Bienes de consumo (caja) y Suministros (reserva).
    std::int64_t w_sum = 0;
    for (std::size_t c = 0; c < kIcCategoryCount; ++c) {
        w_sum += weight[c];
    }
    if (w_sum <= 0) {
        if (!s.locked[c_cg]) weight[c_cg] = 50;
        if (!s.locked[c_sup]) weight[c_sup] = 30;
        if (!s.locked[c_prod]) weight[c_prod] = 20;
        w_sum = 0;
        for (std::size_t c = 0; c < kIcCategoryCount; ++c) {
            w_sum += weight[c];
        }
        if (w_sum <= 0) {
            for (std::size_t c = 0; c < kIcCategoryCount; ++c) {
                if (!s.locked[c]) {
                    weight[c] = 1;
                    ++w_sum;
                }
            }
        }
    } else if (nat.ic.effective_ic > 0) {
        std::int32_t total_needed = 0;
        for (std::size_t c = 0; c < kIcCategoryCount; ++c) {
            total_needed += nat.ic.needed_ic[c];
        }
        if (total_needed < nat.ic.effective_ic) {
            const std::int64_t slack = static_cast<std::int64_t>(nat.ic.effective_ic - total_needed) * 100LL;
            if (!s.locked[c_cg]) {
                weight[c_cg] += (slack * 65LL) / 100LL;
            }
            if (!s.locked[c_sup]) {
                weight[c_sup] += (slack * 25LL) / 100LL;
            }
            if (!s.locked[c_prod]) {
                weight[c_prod] += (slack * 10LL) / 100LL;
            }
            w_sum = 0;
            for (std::size_t c = 0; c < kIcCategoryCount; ++c) {
                w_sum += weight[c];
            }
        }
    }

    // Asignación entera exacta por resto mayor para conservar remaining al 100%.
    std::int32_t assigned = 0;
    std::array<std::int64_t, kIcCategoryCount> remainders = {};
    for (std::size_t c = 0; c < kIcCategoryCount; ++c) {
        if (s.locked[c]) {
            continue;
        }
        const std::int64_t num = weight[c] * static_cast<std::int64_t>(remaining);
        const std::int32_t floor_val = static_cast<std::int32_t>(num / w_sum);
        remainders[c] = num % w_sum;
        s.share_pct[c] = floor_val;
        assigned += floor_val;
    }
    std::int32_t left = remaining - assigned;
    while (left > 0) {
        std::size_t best_c = kIcCategoryCount;
        std::int64_t best_rem = -1;
        for (std::size_t c = 0; c < kIcCategoryCount; ++c) {
            if (!s.locked[c] && remainders[c] > best_rem) {
                best_rem = remainders[c];
                best_c = c;
            }
        }
        if (best_c >= kIcCategoryCount) {
            break;
        }
        ++s.share_pct[best_c];
        remainders[best_c] = -1;
        --left;
    }
}

void EconomySystem::update_nation_penalties_and_forecast(NationalEconomy& nat) noexcept {
    // 1. Corrupción por sobreexpansión + factor externo (+ recargo legado solo si no hay deuda de emergencia).
    std::int32_t corr_pct = 0;
    if (nat.province_count > config_.overexpansion_free_provinces) {
        const std::int32_t extra_provs =
            static_cast<std::int32_t>(nat.province_count - config_.overexpansion_free_provinces);
        corr_pct += extra_provs * std::max<std::int32_t>(0, config_.corruption_per_extra_province_pct);
    }
    corr_pct += std::max<std::int32_t>(0, nat.extra_corruption_pct);
    if (!config_.enable_emergency_debt && nat.money_deficit_streak >= 2U) {
        corr_pct += std::max<std::int32_t>(0, config_.corruption_deficit_surcharge_pct);
    }
    corr_pct = std::clamp<std::int32_t>(corr_pct, 0, std::max<std::int32_t>(0, config_.corruption_max_pct));

    // 2. Penalizaciones por escasez prolongada (1 día de gracia antes de penalizar, espiral suavizada).
    std::int32_t prod_pen = 0;
    std::int32_t morale_pen = 0;
    std::int32_t combat_pen = 0;
    for (std::size_t r = 0; r < kResourceCount; ++r) {
        const std::uint32_t streak = nat.resources[r].consecutive_shortages;
        if (streak <= 1U) continue; // Día 1 de gracia sin castigo en espiral
        const auto rid = static_cast<ResourceId>(r);
        const std::int32_t s_i32 = static_cast<std::int32_t>(std::min<std::uint32_t>(streak - 1U, 10U));

        if (is_food_resource(rid)) {
            prod_pen += s_i32 * config_.shortage_prod_penalty_per_cycle_pct;
            morale_pen -= std::min<std::int32_t>(3, (s_i32 + 1) / 2 + 1);
            combat_pen += s_i32 * config_.shortage_combat_penalty_per_cycle_pct;
        } else if (is_energy_resource(rid)) {
            prod_pen += s_i32 * config_.shortage_prod_penalty_per_cycle_pct;
            morale_pen -= std::min<std::int32_t>(2, (s_i32 + 1) / 2);
            if (rid == ResourceId::Oil || rid == ResourceId::Gas) {
                combat_pen += (s_i32 * config_.shortage_combat_penalty_per_cycle_pct) / 2;
            }
        } else if (rid == ResourceId::Money) {
            prod_pen += s_i32 * config_.shortage_prod_penalty_per_cycle_pct;
            morale_pen -= std::min<std::int32_t>(3, (s_i32 + 1) / 2 + 1);
            combat_pen += s_i32 * config_.shortage_combat_penalty_per_cycle_pct;
        } else {
            // Madera / Hierro: impacto leve en producción, sin castigo directo a moral.
            prod_pen += (s_i32 * config_.shortage_prod_penalty_per_cycle_pct) / 2;
        }
    }
    nat.shortage_prod_penalty_pct = std::clamp<std::int32_t>(
        prod_pen, 0, std::max<std::int32_t>(0, config_.shortage_prod_penalty_max_pct));
    nat.shortage_morale_penalty_day = std::clamp<std::int32_t>(morale_pen, -8, 0);
    nat.shortage_combat_penalty_pct = std::clamp<std::int32_t>(
        combat_pen, 0, std::max<std::int32_t>(0, config_.shortage_combat_penalty_max_pct));

    // 3. Efecto real de corrupción, impuestos y racionamiento.
    nat.corruption_prod_penalty_pct = (config_.corruption_prod_penalty_divisor > 0)
        ? std::clamp<std::int32_t>(corr_pct / config_.corruption_prod_penalty_divisor, 0, 25)
        : 0;

    if (nat.sliders.rationing_pct < 100) {
        const std::int32_t cut = 100 - nat.sliders.rationing_pct; // 1..50
        nat.rationing_prod_penalty_pct = std::clamp<std::int32_t>((cut * 2) / 5, 0, 20);
        nat.rationing_morale_delta_day = -std::clamp<std::int32_t>((cut + 12) / 13, 1, 4);
    } else {
        nat.rationing_prod_penalty_pct = 0;
        nat.rationing_morale_delta_day = 0;
    }

    if (nat.sliders.tax_rate_pct > 100) {
        nat.tax_morale_delta_day = -std::clamp<std::int32_t>((nat.sliders.tax_rate_pct - 100 + 14) / 15, 1, 4);
    } else if (nat.sliders.tax_rate_pct < 100) {
        nat.tax_morale_delta_day = std::clamp<std::int32_t>((100 - nat.sliders.tax_rate_pct) / 25, 0, 2);
    } else {
        nat.tax_morale_delta_day = 0;
    }

    nat.total_prod_efficiency_pct = std::clamp<std::int32_t>(
        100 - nat.shortage_prod_penalty_pct - nat.corruption_prod_penalty_pct - nat.rationing_prod_penalty_pct,
        40,
        100);

    nat.budget.corruption_pct = corr_pct;
}

void EconomySystem::recalculate_national_aggregates() noexcept {
    for (NationalEconomy& nat : nations_) {
        nat.province_count = 0;
        nat.income = 0;
        nat.expenses = 0;
        nat.balance = 0;
        nat.budget.tax_revenue = 0;
        nat.budget.commerce_revenue = 0;
        nat.budget.consumer_goods_revenue = 0;
        nat.budget.gross_income = 0;
        nat.budget.corruption_loss = 0;
        nat.budget.net_income = 0;
        nat.budget.admin_expense = 0;
        nat.budget.military_expense = 0;
        nat.budget.building_expense = 0;
        nat.budget.debt_interest_expense = 0;
        nat.budget.total_recurring_expenses = 0;
        nat.budget.obligations_committed = 0;
        nat.budget.daily_balance = 0;
        nat.budget.total_cycle_outflow = 0;
        for (std::size_t r = 0; r < kResourceCount; ++r) {
            nat.resources[r].production = 0;
            nat.resources[r].gross_production = 0;
            nat.resources[r].consumption = 0;
            nat.resources[r].base_consumption = 0;
            nat.resources[r].net_variation = 0;
        }
    }

    // 1. Sumar producción bruta e ingresos fiscales/comerciales provinciales.
    for (const ProvinceEconomy& pe : provinces_) {
        if (pe.nation_id >= nations_.size()) {
            continue;
        }
        NationalEconomy& nat = nations_[pe.nation_id];
        ++nat.province_count;

        const std::int64_t scaled_tax =
            (pe.tax_income * static_cast<std::int64_t>(std::max<std::int32_t>(0, pe.tax_modifier_pct))) / 100LL;
        nat.budget.tax_revenue += scaled_tax;

        if (pe.primary_resource != ResourceId::Money) {
            const auto r_idx = static_cast<std::size_t>(pe.primary_resource);
            if (r_idx < kResourceCount) {
                nat.resources[r_idx].gross_production += pe.effective_production;
            }
        }
        if (pe.has_secondary_resource && pe.secondary_production > 0) {
            if (pe.secondary_resource != ResourceId::Money) {
                const auto s_idx = static_cast<std::size_t>(pe.secondary_resource);
                if (s_idx < kResourceCount) {
                    nat.resources[s_idx].gross_production += pe.secondary_production;
                }
            } else {
                nat.budget.commerce_revenue += pe.secondary_production;
            }
        }
    }

    // 2. Aplicar sliders reales, corrupción, penalizaciones de escasez y calcular previsiones.
    const std::size_t idx_grain = static_cast<std::size_t>(ResourceId::Grain);
    const std::size_t idx_fish  = static_cast<std::size_t>(ResourceId::Fish);
    const std::size_t idx_wood  = static_cast<std::size_t>(ResourceId::Wood);
    const std::size_t idx_iron  = static_cast<std::size_t>(ResourceId::Iron);
    const std::size_t idx_coal  = static_cast<std::size_t>(ResourceId::Coal);
    const std::size_t idx_oil   = static_cast<std::size_t>(ResourceId::Oil);
    const std::size_t idx_gas   = static_cast<std::size_t>(ResourceId::Gas);
    const std::size_t idx_money = static_cast<std::size_t>(ResourceId::Money);

    for (NationalEconomy& nat : nations_) {
        // Normalizar sliders con límites estrictos.
        nat.sliders.grain_share_pct = std::clamp<std::int32_t>(nat.sliders.grain_share_pct, 0, 100);
        nat.sliders.coal_share_pct = std::clamp<std::int32_t>(nat.sliders.coal_share_pct, 0, 100);
        nat.sliders.oil_share_pct = std::clamp<std::int32_t>(
            nat.sliders.oil_share_pct, 0, 100 - nat.sliders.coal_share_pct);
        nat.sliders.tax_rate_pct = std::clamp<std::int32_t>(nat.sliders.tax_rate_pct, 50, 150);
        nat.sliders.rationing_pct = std::clamp<std::int32_t>(nat.sliders.rationing_pct, 50, 125);

        update_nation_penalties_and_forecast(nat);

        const auto provs = static_cast<std::int64_t>(nat.province_count);
        const std::int64_t eff_pct = static_cast<std::int64_t>(nat.total_prod_efficiency_pct);
        const std::int64_t ration_pct = static_cast<std::int64_t>(nat.sliders.rationing_pct);

        // Pool alimentario civil: conservación estricta (grain_base + fish_base == food_pool).
        const std::int64_t raw_food_pool =
            (config_.base_consumption_per_province[idx_grain] + config_.base_consumption_per_province[idx_fish]) * provs;
        const std::int64_t food_pool = (raw_food_pool * ration_pct) / 100LL;
        const std::int64_t grain_base = (food_pool * static_cast<std::int64_t>(nat.sliders.grain_share_pct)) / 100LL;
        const std::int64_t fish_base = food_pool - grain_base;

        // Pool energético civil: conservación estricta (coal + oil + gas == energy_pool).
        const std::int64_t raw_energy_pool =
            (config_.base_consumption_per_province[idx_coal] +
             config_.base_consumption_per_province[idx_oil] +
             config_.base_consumption_per_province[idx_gas]) * provs;
        const std::int64_t energy_pool = (raw_energy_pool * ration_pct) / 100LL;
        const std::int64_t coal_base = (energy_pool * static_cast<std::int64_t>(nat.sliders.coal_share_pct)) / 100LL;
        const std::int64_t oil_base = (energy_pool * static_cast<std::int64_t>(nat.sliders.oil_share_pct)) / 100LL;
        const std::int64_t gas_base = energy_pool - coal_base - oil_base;

        nat.resources[idx_grain].base_consumption = grain_base;
        nat.resources[idx_fish].base_consumption = fish_base;
        nat.resources[idx_wood].base_consumption = config_.base_consumption_per_province[idx_wood] * provs;
        nat.resources[idx_iron].base_consumption = config_.base_consumption_per_province[idx_iron] * provs;
        nat.resources[idx_coal].base_consumption = coal_base;
        nat.resources[idx_oil].base_consumption = oil_base;
        nat.resources[idx_gas].base_consumption = gas_base;
        nat.resources[idx_money].base_consumption = 0;

        for (std::size_t r = 0; r < kResourceCount; ++r) {
            if (r == idx_money) continue;
            ResourceLedger& lg = nat.resources[r];
            lg.production = (lg.gross_production * eff_pct) / 100LL;
            const std::int64_t mil_cons = std::max<std::int64_t>(0, nat.military_upkeep[r]);
            const std::int64_t bld_cons = std::max<std::int64_t>(0, nat.building_upkeep[r]);
            lg.consumption = lg.base_consumption + mil_cons + bld_cons;
        }

        // --- Capacidad Industrial (CI) estilo Darkest Hour ---
        IndustrialCapacityState& ic = nat.ic;
        ic.factory_levels = std::max<std::int32_t>(0, ic.factory_levels);
        ic.base_ic = std::max<std::int32_t>(
            0,
            static_cast<std::int32_t>(nat.province_count) * std::max<std::int32_t>(0, config_.base_ic_per_province) +
                ic.factory_levels * std::max<std::int32_t>(0, config_.ic_per_factory_level));
        ic.raw_input_demand.fill(0);
        ic.raw_input_used.fill(0);
        ic.raw_material_throttle_pct = 100;
        ic.limiting_resource = ResourceId::Coal;

        if (config_.ic_consume_raw_materials && ic.base_ic > 0) {
            ic.raw_input_demand[idx_coal] = (static_cast<std::int64_t>(ic.base_ic) * std::max<std::int32_t>(0, config_.ic_coal_per_10)) / 10LL;
            ic.raw_input_demand[idx_iron] = (static_cast<std::int64_t>(ic.base_ic) * std::max<std::int32_t>(0, config_.ic_iron_per_10)) / 10LL;
            ic.raw_input_demand[idx_wood] = (static_cast<std::int64_t>(ic.base_ic) * std::max<std::int32_t>(0, config_.ic_wood_per_10)) / 10LL;
            ic.raw_input_demand[idx_oil]  = (static_cast<std::int64_t>(ic.base_ic) * std::max<std::int32_t>(0, config_.ic_oil_per_10)) / 10LL;
            ic.raw_input_demand[idx_gas]  = (static_cast<std::int64_t>(ic.base_ic) * std::max<std::int32_t>(0, config_.ic_gas_per_10)) / 10LL;

            std::int32_t min_ratio = 100;
            std::int32_t sum_ratio = 0;
            int count_ratio = 0;
            const std::array<std::size_t, 5> raw_ids = {idx_coal, idx_iron, idx_wood, idx_oil, idx_gas};
            for (const std::size_t rr : raw_ids) {
                const std::int64_t req = ic.raw_input_demand[rr];
                if (req <= 0) {
                    continue;
                }
                const ResourceLedger& lg = nat.resources[rr];
                const std::int64_t avail = std::max<std::int64_t>(0, lg.stock + lg.production - lg.consumption);
                const std::int32_t ratio = static_cast<std::int32_t>(
                    std::clamp<std::int64_t>((avail * 100LL) / req, 0, 100));
                sum_ratio += ratio;
                ++count_ratio;
                if (ratio < min_ratio) {
                    min_ratio = ratio;
                    ic.limiting_resource = static_cast<ResourceId>(rr);
                }
            }
            const std::int32_t avg_ratio = (count_ratio > 0) ? (sum_ratio / count_ratio) : 100;
            const std::int32_t blended_throttle = (min_ratio * 65 + avg_ratio * 35) / 100;
            ic.raw_material_throttle_pct = std::max<std::int32_t>(blended_throttle, (min_ratio == 0 ? 0 : 25));
            for (const std::size_t rr : raw_ids) {
                ic.raw_input_used[rr] = (ic.raw_input_demand[rr] * static_cast<std::int64_t>(ic.raw_material_throttle_pct)) / 100LL;
                nat.resources[rr].consumption += ic.raw_input_used[rr];
            }
        }

        for (std::size_t r = 0; r < kResourceCount; ++r) {
            if (r == idx_money) continue;
            ResourceLedger& lg = nat.resources[r];
            lg.net_variation = lg.production - lg.consumption;
        }

        ic.dissent_pct = std::clamp<std::int32_t>(ic.dissent_pct, 0, 100);
        ic.ic_dissent_penalty_pct = std::clamp<std::int32_t>(ic.dissent_pct, 0, 50);
        const std::int32_t ic_other_eff = std::clamp<std::int32_t>(
            100 - ic.ic_dissent_penalty_pct - nat.shortage_prod_penalty_pct -
                nat.corruption_prod_penalty_pct - nat.rationing_prod_penalty_pct,
            25,
            100);
        const std::int32_t ic_after_raw =
            (ic.base_ic * ic.raw_material_throttle_pct) / 100;
        ic.effective_ic = std::max<std::int32_t>(0, (ic_after_raw * ic_other_eff) / 100);

        // Necesidades reales por categoría (acopladas a construcciones, unidades y guerras).
        const std::size_t c_cg   = static_cast<std::size_t>(IcCategory::ConsumerGoods);
        const std::size_t c_prod = static_cast<std::size_t>(IcCategory::Production);
        const std::size_t c_sup  = static_cast<std::size_t>(IcCategory::Supplies);
        const std::size_t c_rein = static_cast<std::size_t>(IcCategory::Reinforcements);
        const std::size_t c_upgr = static_cast<std::size_t>(IcCategory::Upgrades);

        const std::int32_t cg_pct = ic.at_war ? config_.cg_war_demand_pct : config_.cg_peace_demand_pct;
        const std::int32_t dissent_extra_cg = (ic.dissent_pct > 0)
            ? std::min<std::int32_t>(std::max<std::int32_t>(1, ic.effective_ic / 4), (ic.dissent_pct + 3) / 4)
            : 0;
        ic.needed_ic[c_cg] = std::max<std::int32_t>(0, (ic.effective_ic * cg_pct + 99) / 100 + dissent_extra_cg);
        ic.needed_ic[c_prod] = std::max<std::int32_t>(0, ic.active_construction_count * 4 + ic.active_unit_order_count * 3);
        const std::int64_t mil_supply_load = std::max<std::int64_t>(
            0,
            nat.military_upkeep[idx_grain] + nat.military_upkeep[idx_fish] +
                (nat.military_upkeep[idx_money] / 2LL) + nat.military_upkeep[idx_oil]);
        ic.supplies_consumed = mil_supply_load;
        ic.needed_ic[c_sup] = (config_.supplies_per_ic > 0 && mil_supply_load > 0)
            ? static_cast<std::int32_t>((mil_supply_load + config_.supplies_per_ic - 1LL) / config_.supplies_per_ic)
            : 0;
        ic.needed_ic[c_rein] = (ic.damaged_army_hp_missing > 0)
            ? std::max<std::int32_t>(1, (ic.damaged_army_hp_missing + 19) / 20)
            : 0;
        ic.needed_ic[c_upgr] = (ic.upgrade_backlog_units > 0)
            ? std::max<std::int32_t>(1, ic.upgrade_backlog_units * 2)
            : 0;

        if (nat.ic_sliders.auto_manage) {
            auto_distribute_ic(nat);
        } else {
            normalize_ic_sliders(nat.ic_sliders);
        }

        // Asignar CI efectiva exactamente entre las 5 categorías (sum(allocated_ic) == effective_ic).
        ic.allocated_ic.fill(0);
        ic.deficit_ic.fill(0);
        if (ic.effective_ic > 0) {
            std::int32_t alloc_sum = 0;
            std::array<std::int32_t, kIcCategoryCount> rems = {};
            for (std::size_t c = 0; c < kIcCategoryCount; ++c) {
                const std::int32_t num = ic.effective_ic * nat.ic_sliders.share_pct[c];
                ic.allocated_ic[c] = num / 100;
                rems[c] = num % 100;
                alloc_sum += ic.allocated_ic[c];
            }
            std::int32_t rem_ic = ic.effective_ic - alloc_sum;
            while (rem_ic > 0) {
                std::size_t best_c = 0;
                std::int32_t best_r = -1;
                for (std::size_t c = 0; c < kIcCategoryCount; ++c) {
                    if (rems[c] > best_r) {
                        best_r = rems[c];
                        best_c = c;
                    }
                }
                ++ic.allocated_ic[best_c];
                rems[best_c] = -1;
                --rem_ic;
            }
        }
        for (std::size_t c = 0; c < kIcCategoryCount; ++c) {
            ic.deficit_ic[c] = std::max<std::int32_t>(0, ic.needed_ic[c] - ic.allocated_ic[c]);
        }

        // Salidas reales de cada categoría de CI.
        ic.consumer_goods_revenue = config_.cg_generates_money
            ? (static_cast<std::int64_t>(ic.allocated_ic[c_cg]) * std::max<std::int64_t>(0, config_.cg_money_per_ic))
            : 0;
        if (ic.effective_ic > 0 && ic.needed_ic[c_cg] > 0) {
            if (ic.allocated_ic[c_cg] < ic.needed_ic[c_cg]) {
                const std::int32_t gap = ic.needed_ic[c_cg] - ic.allocated_ic[c_cg];
                ic.dissent_delta_day = std::clamp<std::int32_t>(1 + (gap * 4) / ic.needed_ic[c_cg], 1, 5);
            } else if (ic.dissent_pct > 0) {
                const std::int32_t surplus = ic.allocated_ic[c_cg] - ic.needed_ic[c_cg];
                ic.dissent_delta_day = -std::clamp<std::int32_t>(1 + (surplus * 2) / ic.needed_ic[c_cg], 1, 3);
            } else {
                ic.dissent_delta_day = 0;
            }
        } else {
            ic.dissent_delta_day = 0;
        }

        ic.supplies_produced =
            static_cast<std::int64_t>(ic.allocated_ic[c_sup]) * std::max<std::int64_t>(0, config_.supplies_per_ic);
        if (ic.supplies_consumed <= 0 || ic.supplies_stock + ic.supplies_produced >= ic.supplies_consumed) {
            ic.supply_efficiency_pct = 100;
        } else {
            ic.supply_efficiency_pct = static_cast<std::int32_t>(std::clamp<std::int64_t>(
                ((ic.supplies_stock + ic.supplies_produced) * 100LL) / ic.supplies_consumed, 25, 100));
        }

        ic.production_speed_pct = (ic.needed_ic[c_prod] <= 0)
            ? 100
            : std::clamp<std::int32_t>((ic.allocated_ic[c_prod] * 100) / ic.needed_ic[c_prod], 15, 125);
        if (nat.crisis.throttles_low_priority_constructions) {
            ic.production_speed_pct = std::min<std::int32_t>(
                ic.production_speed_pct, std::clamp<std::int32_t>(nat.crisis.construction_speed_cap_pct, 35, 100));
        }

        ic.reinforcement_rate_pct = (ic.needed_ic[c_rein] <= 0)
            ? 100
            : std::clamp<std::int32_t>((ic.allocated_ic[c_rein] * 100) / ic.needed_ic[c_rein], 0, 100);
        if (nat.crisis.reduces_military_spending) {
            ic.reinforcement_rate_pct = std::min<std::int32_t>(
                ic.reinforcement_rate_pct, std::clamp<std::int32_t>(nat.crisis.military_spending_cap_pct, 50, 100));
        }

        // Presupuesto fiscal nacional (incluye ingresos reales de Bienes de consumo e intereses de deuda).
        const std::int64_t adjusted_tax =
            (nat.budget.tax_revenue * static_cast<std::int64_t>(nat.sliders.tax_rate_pct)) / 100LL;
        nat.budget.tax_revenue = adjusted_tax;
        nat.budget.consumer_goods_revenue = ic.consumer_goods_revenue;
        nat.budget.gross_income = adjusted_tax + nat.budget.commerce_revenue + nat.budget.consumer_goods_revenue;
        nat.budget.corruption_loss =
            (nat.budget.gross_income * static_cast<std::int64_t>(nat.budget.corruption_pct)) / 100LL;
        nat.budget.net_income = std::max<std::int64_t>(0, nat.budget.gross_income - nat.budget.corruption_loss);

        nat.crisis.debt_balance = std::max<std::int64_t>(0, nat.crisis.debt_balance);
        nat.crisis.max_debt_limit = config_.enable_emergency_debt
            ? std::max<std::int64_t>(500, nat.budget.gross_income * std::max<std::int32_t>(1, config_.max_debt_income_days))
            : 0;
        nat.crisis.debt_interest_expense = (config_.enable_emergency_debt && nat.crisis.debt_balance > 0)
            ? std::max<std::int64_t>(
                  1,
                  (nat.crisis.debt_balance * static_cast<std::int64_t>(std::max<std::int32_t>(0, config_.debt_daily_interest_pct)) + 99LL) / 100LL)
            : 0;

        nat.budget.admin_expense = config_.base_admin_expense_per_province * provs;
        nat.budget.military_expense = std::max<std::int64_t>(0, nat.military_upkeep[idx_money]);
        nat.budget.building_expense = std::max<std::int64_t>(0, nat.building_upkeep[idx_money]);
        nat.budget.debt_interest_expense = nat.crisis.debt_interest_expense;
        nat.budget.total_recurring_expenses =
            nat.budget.admin_expense + nat.budget.military_expense + nat.budget.building_expense +
            nat.budget.debt_interest_expense;
        nat.budget.obligations_committed =
            nat.crisis.debt_balance + std::max<std::int64_t>(0, ic.committed_construction_money);
        nat.budget.daily_balance = nat.budget.net_income - nat.budget.total_recurring_expenses;
        nat.budget.total_cycle_outflow =
            nat.budget.total_recurring_expenses +
            nat.budget.construction_spent_cycle +
            nat.budget.military_spent_cycle +
            nat.budget.production_spent_cycle +
            nat.budget.trade_spent_cycle;

        nat.income = nat.budget.net_income;
        nat.expenses = nat.budget.total_recurring_expenses;
        nat.balance = nat.budget.daily_balance;

        ResourceLedger& money = nat.resources[idx_money];
        money.gross_production = nat.budget.gross_income;
        money.production = nat.income;
        money.consumption = nat.expenses;
        money.net_variation = nat.balance;

        // Previsiones deterministas con 3 umbrales dinámicos (Crítica, Deseada, Máxima).
        std::int32_t crit_days = nat.has_custom_reserve_policy ? nat.reserve_policy.critical_days : config_.min_reserve_days;
        std::int32_t des_days  = nat.has_custom_reserve_policy ? nat.reserve_policy.desired_days : config_.desired_reserve_days;
        std::int32_t max_days  = nat.has_custom_reserve_policy ? nat.reserve_policy.max_days : config_.max_reserve_days;
        crit_days = std::max<std::int32_t>(1, crit_days);
        des_days  = std::max<std::int32_t>(crit_days + 1, des_days);
        max_days  = std::max<std::int32_t>(des_days + 1, max_days);
        if (ic.at_war && config_.war_reserve_bonus_pct > 0) {
            const std::int32_t mult = 100 + config_.war_reserve_bonus_pct;
            crit_days = std::max<std::int32_t>(crit_days, (crit_days * mult + 99) / 100);
            des_days  = std::max<std::int32_t>(crit_days + 1, (des_days * mult + 99) / 100);
            max_days  = std::max<std::int32_t>(des_days + 1, (max_days * mult + 99) / 100);
        }

        FiscalForecast& fc = nat.forecast;
        fc.daily_balance = nat.balance;
        fc.forecast_7d_balance = nat.balance * 7LL;
        fc.forecast_30d_balance = nat.balance * 30LL;
        fc.low_reserve_count = 0U;
        fc.critical_reserve_count = 0U;
        fc.excess_reserve_count = 0U;

        for (std::size_t r = 0; r < kResourceCount; ++r) {
            const ResourceLedger& lg = nat.resources[r];
            fc.forecast_7d_stock[r] = clamp_forecast_stock(lg.stock, lg.net_variation, 7LL, config_.max_stock_cap);
            fc.forecast_30d_stock[r] = clamp_forecast_stock(lg.stock, lg.net_variation, 30LL, config_.max_stock_cap);
            fc.days_until_depletion[r] = clamp_days_depletion(lg.stock, lg.net_variation);

            std::int64_t ref_demand = lg.consumption;
            if (r == idx_money) {
                ref_demand = nat.budget.total_recurring_expenses +
                    (std::max<std::int64_t>(0, ic.committed_construction_money) / 10LL);
            } else {
                const std::int64_t full_demand =
                    lg.base_consumption + std::max<std::int64_t>(0, nat.military_upkeep[r]) +
                    std::max<std::int64_t>(0, nat.building_upkeep[r]) + ic.raw_input_demand[r];
                ref_demand = std::max<std::int64_t>(ref_demand, full_demand);
            }

            fc.critical_reserve[r] = std::max<std::int64_t>(0, ref_demand * static_cast<std::int64_t>(crit_days));
            fc.desired_reserve[r]  = std::max<std::int64_t>(fc.critical_reserve[r], ref_demand * static_cast<std::int64_t>(des_days));
            fc.max_reserve[r]      = std::max<std::int64_t>(fc.desired_reserve[r], ref_demand * static_cast<std::int64_t>(max_days));
            fc.minimum_reserve_target[r] = fc.critical_reserve[r];

            const bool is_crit = (ref_demand > 0 && lg.stock < fc.critical_reserve[r]);
            fc.below_minimum_reserve[r] = is_crit;
            if (ref_demand <= 0) {
                fc.reserve_status[r] = (lg.stock > 0) ? ReserveStatus::Optimal : ReserveStatus::Low;
            } else if (lg.stock < fc.critical_reserve[r]) {
                fc.reserve_status[r] = ReserveStatus::Critical;
                ++fc.low_reserve_count;
                ++fc.critical_reserve_count;
            } else if (lg.stock < fc.desired_reserve[r]) {
                fc.reserve_status[r] = ReserveStatus::Low;
            } else if (lg.stock > fc.max_reserve[r]) {
                fc.reserve_status[r] = ReserveStatus::Excess;
                ++fc.excess_reserve_count;
            } else {
                fc.reserve_status[r] = ReserveStatus::Optimal;
            }
        }
        fc.forecast_7d_money = fc.forecast_7d_stock[idx_money];
        fc.forecast_30d_money = fc.forecast_30d_stock[idx_money];

        // Evaluación progresiva de etapa de crisis fiscal (0..7).
        CrisisMeasuresState& cr = nat.crisis;
        CrisisStage next_stage = CrisisStage::Normal;
        if (config_.enable_emergency_debt && money.stock == 0 && cr.debt_balance >= cr.max_debt_limit && nat.balance < 0) {
            next_stage = CrisisStage::FiscalRecoveryProtocol;
        } else if (money.stock == 0 && nat.balance < 0 && nat.money_deficit_streak >= 8U) {
            next_stage = CrisisStage::FiscalRecoveryProtocol;
        } else if ((cr.max_debt_limit > 0 && cr.debt_balance >= (cr.max_debt_limit * 70LL) / 100LL) ||
                   (nat.money_deficit_streak >= 8U && nat.balance < 0)) {
            next_stage = CrisisStage::ReduceMilitarySpending;
        } else if ((cr.max_debt_limit > 0 && cr.debt_balance >= (cr.max_debt_limit * 45LL) / 100LL) ||
                   (nat.money_deficit_streak >= 6U && nat.balance < 0)) {
            next_stage = CrisisStage::ReviewHighUpkeepBuildings;
        } else if (cr.debt_balance > 0 || (nat.money_deficit_streak >= 4U && nat.balance < 0)) {
            next_stage = CrisisStage::SuspendOptionalExpenses;
        } else if (nat.money_deficit_streak >= 2U && nat.balance < 0) {
            next_stage = CrisisStage::ThrottleConstruction;
        } else if (nat.balance < 0 && money.stock < fc.desired_reserve[idx_money]) {
            next_stage = CrisisStage::HaltNonEssential;
        } else if (nat.balance < 0 || money.stock < fc.critical_reserve[idx_money]) {
            next_stage = CrisisStage::Caution;
        }
        cr.stage = next_stage;
        cr.blocks_non_essential_investments = (next_stage >= CrisisStage::HaltNonEssential);
        cr.throttles_low_priority_constructions = (next_stage >= CrisisStage::ThrottleConstruction);
        cr.suspends_optional_expenses = (next_stage >= CrisisStage::SuspendOptionalExpenses);
        cr.review_high_upkeep_buildings = (next_stage >= CrisisStage::ReviewHighUpkeepBuildings);
        cr.reduces_military_spending = (next_stage >= CrisisStage::ReduceMilitarySpending);
        cr.blocks_new_commitments = (next_stage >= CrisisStage::FiscalRecoveryProtocol);
        cr.construction_speed_cap_pct =
            (next_stage >= CrisisStage::FiscalRecoveryProtocol) ? 35 :
            (next_stage >= CrisisStage::SuspendOptionalExpenses) ? 55 :
            (next_stage >= CrisisStage::ThrottleConstruction) ? 70 : 100;
        cr.military_spending_cap_pct =
            (next_stage >= CrisisStage::FiscalRecoveryProtocol) ? 50 :
            (next_stage >= CrisisStage::ReduceMilitarySpending) ? 65 : 100;

        std::int32_t risk_score = 0;
        if (nat.balance < 0) risk_score += 25;
        if (fc.days_until_depletion[idx_money] >= 0 && fc.days_until_depletion[idx_money] <= 7) risk_score += 25;
        if (fc.below_minimum_reserve[idx_money]) risk_score += 20;
        if (cr.debt_balance > 0) risk_score += 12;
        risk_score += std::min<std::int32_t>(20, static_cast<std::int32_t>(nat.money_deficit_streak) * 8);
        risk_score += std::min<std::int32_t>(20, static_cast<std::int32_t>(fc.low_reserve_count) * 4);
        if (money.stock == 0 && nat.balance < 0) risk_score = 100;
        fc.insolvency_risk_score = std::clamp<std::int32_t>(risk_score, 0, 100);

        if (money.stock == 0 && nat.balance < 0) {
            fc.insolvency_risk = InsolvencyRisk::Insolvent;
        } else if (fc.insolvency_risk_score >= 60) {
            fc.insolvency_risk = InsolvencyRisk::Critical;
        } else if (fc.insolvency_risk_score >= 25) {
            fc.insolvency_risk = InsolvencyRisk::Warning;
        } else {
            fc.insolvency_risk = InsolvencyRisk::Healthy;
        }

        // Indicador global de salud económica (0..100).
        std::int32_t health = 100;
        health -= nat.shortage_prod_penalty_pct;
        health -= nat.corruption_prod_penalty_pct;
        health -= (ic.ic_dissent_penalty_pct / 2);
        health -= (100 - ic.raw_material_throttle_pct) / 2;
        health -= (fc.insolvency_risk_score / 4);
        health += std::min<std::int32_t>(10, static_cast<std::int32_t>(nat.recovery_cycles));
        nat.economic_health_pct = std::clamp<std::int32_t>(health, 0, 100);
    }
}

bool EconomySystem::set_province_modifier_pct(std::uint16_t province_id, std::int32_t modifier_pct) noexcept {
    if (province_id >= provinces_.size() || modifier_pct < 0 || modifier_pct > 1000) {
        return false;
    }
    ProvinceEconomy& pe = provinces_[province_id];
    pe.modifier_pct = modifier_pct;
    pe.effective_production = (pe.base_production * static_cast<std::int64_t>(pe.modifier_pct)) / 100LL;
    if (pe.has_secondary_resource) {
        pe.secondary_resource = pe.primary_resource;
        pe.secondary_subtype = pe.primary_subtype;
        pe.secondary_base_production = pe.base_production;
        pe.secondary_production = pe.effective_production;
    }
    recalculate_national_aggregates();
    diagnostics_.economy_checksum = compute_checksum();
    return true;
}

bool EconomySystem::set_province_tax_modifier_pct(
    std::uint16_t province_id,
    std::int32_t tax_modifier_pct) noexcept {
    if (province_id >= provinces_.size() || tax_modifier_pct < 0 || tax_modifier_pct > 1000) {
        return false;
    }
    provinces_[province_id].tax_modifier_pct = tax_modifier_pct;
    recalculate_national_aggregates();
    diagnostics_.economy_checksum = compute_checksum();
    return true;
}

bool EconomySystem::set_nation_stock_safe(
    std::uint8_t nation_id,
    ResourceId resource,
    std::int64_t new_stock) noexcept {
    if (nation_id >= nations_.size() || static_cast<std::size_t>(resource) >= kResourceCount) {
        return false;
    }
    nations_[nation_id].resources[static_cast<std::size_t>(resource)].stock =
        std::clamp<std::int64_t>(new_stock, 0, config_.max_stock_cap);
    recalculate_national_aggregates();
    diagnostics_.economy_checksum = compute_checksum();
    return true;
}

bool EconomySystem::set_food_consumption_slider(std::uint8_t nation_id, std::int32_t grain_share_pct) noexcept {
    if (nation_id >= nations_.size()) {
        return false;
    }
    nations_[nation_id].sliders.grain_share_pct = std::clamp<std::int32_t>(grain_share_pct, 0, 100);
    recalculate_national_aggregates();
    diagnostics_.economy_checksum = compute_checksum();
    return true;
}

bool EconomySystem::set_energy_consumption_sliders(
    std::uint8_t nation_id,
    std::int32_t coal_share_pct,
    std::int32_t oil_share_pct) noexcept {
    if (nation_id >= nations_.size()) {
        return false;
    }
    const std::int32_t c = std::clamp<std::int32_t>(coal_share_pct, 0, 100);
    const std::int32_t o = std::clamp<std::int32_t>(oil_share_pct, 0, 100 - c);
    nations_[nation_id].sliders.coal_share_pct = c;
    nations_[nation_id].sliders.oil_share_pct = o;
    recalculate_national_aggregates();
    diagnostics_.economy_checksum = compute_checksum();
    return true;
}

bool EconomySystem::set_tax_rate_pct(std::uint8_t nation_id, std::int32_t tax_rate_pct) noexcept {
    if (nation_id >= nations_.size()) {
        return false;
    }
    nations_[nation_id].sliders.tax_rate_pct = std::clamp<std::int32_t>(tax_rate_pct, 50, 150);
    recalculate_national_aggregates();
    diagnostics_.economy_checksum = compute_checksum();
    return true;
}

bool EconomySystem::set_rationing_pct(std::uint8_t nation_id, std::int32_t rationing_pct) noexcept {
    if (nation_id >= nations_.size()) {
        return false;
    }
    nations_[nation_id].sliders.rationing_pct = std::clamp<std::int32_t>(rationing_pct, 50, 125);
    recalculate_national_aggregates();
    diagnostics_.economy_checksum = compute_checksum();
    return true;
}

bool EconomySystem::set_nation_extra_corruption_pct(std::uint8_t nation_id, std::int32_t extra_pct) noexcept {
    if (nation_id >= nations_.size()) {
        return false;
    }
    nations_[nation_id].extra_corruption_pct = std::clamp<std::int32_t>(extra_pct, 0, 50);
    recalculate_national_aggregates();
    diagnostics_.economy_checksum = compute_checksum();
    return true;
}

bool EconomySystem::set_nation_industrial_base(
    std::uint8_t nation_id,
    std::int32_t factory_levels,
    std::int32_t active_construction_count,
    std::int64_t committed_construction_money) noexcept {
    if (nation_id >= nations_.size()) {
        return false;
    }
    IndustrialCapacityState& ic = nations_[nation_id].ic;
    ic.factory_levels = std::max<std::int32_t>(0, factory_levels);
    ic.active_construction_count = std::max<std::int32_t>(0, active_construction_count);
    ic.committed_construction_money = std::max<std::int64_t>(0, committed_construction_money);
    recalculate_national_aggregates();
    diagnostics_.economy_checksum = compute_checksum();
    return true;
}

bool EconomySystem::set_nation_military_load(
    std::uint8_t nation_id,
    std::int32_t active_unit_order_count,
    std::int32_t damaged_army_hp_missing,
    std::int32_t upgrade_backlog_units,
    bool at_war) noexcept {
    if (nation_id >= nations_.size()) {
        return false;
    }
    IndustrialCapacityState& ic = nations_[nation_id].ic;
    ic.active_unit_order_count = std::max<std::int32_t>(0, active_unit_order_count);
    ic.damaged_army_hp_missing = std::max<std::int32_t>(0, damaged_army_hp_missing);
    ic.upgrade_backlog_units = std::max<std::int32_t>(0, upgrade_backlog_units);
    ic.at_war = at_war;
    recalculate_national_aggregates();
    diagnostics_.economy_checksum = compute_checksum();
    return true;
}

bool EconomySystem::set_ic_slider(std::uint8_t nation_id, IcCategory cat, std::int32_t pct) noexcept {
    const auto idx = static_cast<std::size_t>(cat);
    if (nation_id >= nations_.size() || idx >= kIcCategoryCount) {
        return false;
    }
    IcAllocationSliders& s = nations_[nation_id].ic_sliders;
    s.auto_manage = false;
    normalize_ic_sliders(s);

    std::int32_t locked_other_sum = 0;
    std::size_t unlocked_other_count = 0;
    for (std::size_t c = 0; c < kIcCategoryCount; ++c) {
        if (c == idx) continue;
        if (s.locked[c]) {
            locked_other_sum += s.share_pct[c];
        } else {
            ++unlocked_other_count;
        }
    }
    const std::int32_t max_allowed = std::max<std::int32_t>(0, 100 - locked_other_sum);
    if (unlocked_other_count == 0U) {
        // Sin otras categorías desbloqueadas no se puede alterar el total.
        return false;
    }
    const std::int32_t target = std::clamp<std::int32_t>(pct, 0, max_allowed);
    const std::int32_t delta = target - s.share_pct[idx];
    s.share_pct[idx] = target;

    if (delta > 0) {
        std::int32_t to_take = delta;
        for (std::size_t step = 0; step < kIcCategoryCount && to_take > 0; ++step) {
            const std::size_t c = (idx + kIcCategoryCount - 1U - step) % kIcCategoryCount;
            if (c == idx || s.locked[c] || s.share_pct[c] <= 0) continue;
            const std::int32_t take = std::min<std::int32_t>(to_take, s.share_pct[c]);
            s.share_pct[c] -= take;
            to_take -= take;
        }
    } else if (delta < 0) {
        std::int32_t to_give = -delta;
        for (std::size_t step = 1; step < kIcCategoryCount && to_give > 0; ++step) {
            const std::size_t c = (idx + step) % kIcCategoryCount;
            if (c == idx || s.locked[c]) continue;
            const std::int32_t give = std::min<std::int32_t>(to_give, 100 - s.share_pct[c]);
            s.share_pct[c] += give;
            to_give -= give;
        }
    }
    normalize_ic_sliders(s);
    recalculate_national_aggregates();
    diagnostics_.economy_checksum = compute_checksum();
    return true;
}

bool EconomySystem::set_ic_slider_locked(std::uint8_t nation_id, IcCategory cat, bool locked) noexcept {
    const auto idx = static_cast<std::size_t>(cat);
    if (nation_id >= nations_.size() || idx >= kIcCategoryCount) {
        return false;
    }
    nations_[nation_id].ic_sliders.locked[idx] = locked;
    diagnostics_.economy_checksum = compute_checksum();
    return true;
}

bool EconomySystem::set_ic_auto_manage(std::uint8_t nation_id, bool enabled) noexcept {
    if (nation_id >= nations_.size()) {
        return false;
    }
    nations_[nation_id].ic_sliders.auto_manage = enabled;
    recalculate_national_aggregates();
    diagnostics_.economy_checksum = compute_checksum();
    return true;
}

bool EconomySystem::set_ic_priorities(
    std::uint8_t nation_id,
    bool prioritize_cg,
    bool prioritize_reinf) noexcept {
    if (nation_id >= nations_.size()) {
        return false;
    }
    nations_[nation_id].ic_sliders.prioritize_consumer_goods = prioritize_cg;
    nations_[nation_id].ic_sliders.prioritize_reinforcements = prioritize_reinf;
    recalculate_national_aggregates();
    diagnostics_.economy_checksum = compute_checksum();
    return true;
}

bool EconomySystem::set_nation_reserve_days(
    std::uint8_t nation_id,
    std::int32_t critical_days,
    std::int32_t desired_days,
    std::int32_t max_days) noexcept {
    if (nation_id >= nations_.size()) {
        return false;
    }
    const std::int32_t cd = std::clamp<std::int32_t>(critical_days, 1, 60);
    const std::int32_t dd = std::clamp<std::int32_t>(desired_days, cd + 1, 120);
    const std::int32_t md = std::clamp<std::int32_t>(max_days, dd + 1, 365);
    nations_[nation_id].reserve_policy = ReservePolicyDays{cd, dd, md};
    nations_[nation_id].has_custom_reserve_policy = true;
    recalculate_national_aggregates();
    diagnostics_.economy_checksum = compute_checksum();
    return true;
}

bool EconomySystem::set_nation_flagged_buildings(std::uint8_t nation_id, std::uint32_t count) noexcept {
    if (nation_id >= nations_.size()) {
        return false;
    }
    nations_[nation_id].crisis.buildings_flagged_for_review = count;
    return true;
}

bool EconomySystem::can_afford(
    std::uint8_t nation_id,
    const std::array<std::int64_t, kResourceCount>& cost) const noexcept {
    if (nation_id >= nations_.size()) {
        return false;
    }
    const NationalEconomy& nat = nations_[nation_id];
    for (std::size_t r = 0; r < kResourceCount; ++r) {
        if (cost[r] < 0) {
            return false;
        }
        if (nat.resources[r].stock < cost[r]) {
            return false;
        }
    }
    return true;
}

bool EconomySystem::spend_resources(
    std::uint8_t nation_id,
    const std::array<std::int64_t, kResourceCount>& cost,
    simulation::WorldTime world_time,
    simulation::EventId event_id,
    TransactionKind kind) noexcept {
    if (!can_afford(nation_id, cost)) {
        return false;
    }
    NationalEconomy& nat = nations_[nation_id];
    const std::int64_t money_cost = cost[static_cast<std::size_t>(ResourceId::Money)];
    if (money_cost > 0) {
        if (kind == TransactionKind::Construction) {
            nat.budget.construction_spent_cycle += money_cost;
            nat.budget.total_construction_spent += money_cost;
        } else if (kind == TransactionKind::UnitProduction) {
            nat.budget.production_spent_cycle += money_cost;
            nat.budget.total_production_spent += money_cost;
        } else if (kind == TransactionKind::MilitaryPurchase) {
            nat.budget.military_spent_cycle += money_cost;
            nat.budget.total_military_spent += money_cost;
        } else if (kind == TransactionKind::Trade) {
            nat.budget.trade_spent_cycle += money_cost;
            nat.budget.total_trade_spent += money_cost;
        }
    }
    for (std::size_t r = 0; r < kResourceCount; ++r) {
        if (cost[r] <= 0) {
            continue;
        }
        nat.resources[r].stock -= cost[r];
        record_transaction(
            event_id,
            world_time,
            nation_id,
            static_cast<ResourceId>(r),
            -cost[r],
            nat.resources[r].stock,
            kind,
            false);
    }
    recalculate_national_aggregates();
    diagnostics_.economy_checksum = compute_checksum();
    return true;
}

bool EconomySystem::refund_resources(
    std::uint8_t nation_id,
    const std::array<std::int64_t, kResourceCount>& amount,
    simulation::WorldTime world_time,
    TransactionKind kind) noexcept {
    if (nation_id >= nations_.size()) {
        return false;
    }
    NationalEconomy& nat = nations_[nation_id];
    for (std::size_t r = 0; r < kResourceCount; ++r) {
        if (amount[r] <= 0) {
            continue;
        }
        bool overflow = false;
        bool underflow = false;
        std::int64_t deficit = 0;
        const std::int64_t next_val =
            safe_add_stock(nat.resources[r].stock, amount[r], overflow, underflow, deficit);
        nat.resources[r].stock = next_val;
        record_transaction(
            simulation::kInvalidEventId,
            world_time,
            nation_id,
            static_cast<ResourceId>(r),
            amount[r],
            next_val,
            kind,
            overflow);
    }
    recalculate_national_aggregates();
    diagnostics_.economy_checksum = compute_checksum();
    return true;
}

bool EconomySystem::set_military_upkeep(
    std::uint8_t nation_id,
    const std::array<std::int64_t, kResourceCount>& upkeep) noexcept {
    if (nation_id >= nations_.size()) {
        return false;
    }
    for (std::size_t r = 0; r < kResourceCount; ++r) {
        nations_[nation_id].military_upkeep[r] = std::max<std::int64_t>(0, upkeep[r]);
    }
    recalculate_national_aggregates();
    diagnostics_.economy_checksum = compute_checksum();
    return true;
}

bool EconomySystem::set_building_upkeep(
    std::uint8_t nation_id,
    const std::array<std::int64_t, kResourceCount>& upkeep) noexcept {
    if (nation_id >= nations_.size()) {
        return false;
    }
    for (std::size_t r = 0; r < kResourceCount; ++r) {
        nations_[nation_id].building_upkeep[r] = std::max<std::int64_t>(0, upkeep[r]);
    }
    recalculate_national_aggregates();
    diagnostics_.economy_checksum = compute_checksum();
    return true;
}

void EconomySystem::transfer_nation_share_on_capital_fall(
    std::uint8_t loser_nation_id,
    std::uint8_t winner_nation_id,
    std::int32_t share_pct,
    simulation::WorldTime world_time) noexcept {
    if (loser_nation_id >= nations_.size() || winner_nation_id >= nations_.size() ||
        loser_nation_id == winner_nation_id || share_pct <= 0) {
        return;
    }
    const std::int32_t clamped_pct = std::clamp<std::int32_t>(share_pct, 0, 100);
    NationalEconomy& loser = nations_[loser_nation_id];
    NationalEconomy& winner = nations_[winner_nation_id];
    for (std::size_t r = 0; r < kResourceCount; ++r) {
        const std::int64_t take = (loser.resources[r].stock * static_cast<std::int64_t>(clamped_pct)) / 100LL;
        if (take <= 0) {
            continue;
        }
        loser.resources[r].stock -= take;
        bool ovf = false, udf = false;
        std::int64_t def = 0;
        winner.resources[r].stock = safe_add_stock(winner.resources[r].stock, take, ovf, udf, def);
        record_transaction(
            simulation::kInvalidEventId,
            world_time,
            winner_nation_id,
            static_cast<ResourceId>(r),
            take,
            winner.resources[r].stock,
            TransactionKind::ProvinceTransfer,
            ovf);
    }
    recalculate_national_aggregates();
    diagnostics_.economy_checksum = compute_checksum();
}

bool EconomySystem::transfer_province_owner(
    std::uint16_t province_id,
    std::uint8_t new_nation_id,
    simulation::WorldTime world_time) noexcept {
    if (province_id >= provinces_.size() || new_nation_id >= nations_.size()) {
        return false;
    }
    ProvinceEconomy& pe = provinces_[province_id];
    if (pe.nation_id == new_nation_id) {
        return true;
    }
    pe.nation_id = new_nation_id;
    recalculate_national_aggregates();
    record_transaction(
        simulation::kInvalidEventId,
        world_time,
        new_nation_id,
        pe.primary_resource,
        pe.effective_production,
        nations_[new_nation_id].resources[static_cast<std::size_t>(pe.primary_resource)].stock,
        TransactionKind::ProvinceTransfer,
        false);
    diagnostics_.economy_checksum = compute_checksum();
    return true;
}

bool EconomySystem::is_duplicate_event(simulation::EventId event_id, std::uint64_t cycle_id) const noexcept {
    if (cycle_id != 0ULL && cycle_id <= last_applied_cycle_) {
        return true;
    }
    if (event_id == simulation::kInvalidEventId) {
        return false;
    }
    for (std::size_t i = 0; i < seen_count_; ++i) {
        if (seen_event_ids_[i] == event_id) {
            return true;
        }
    }
    return false;
}

void EconomySystem::mark_event_processed(simulation::EventId event_id, std::uint64_t cycle_id) noexcept {
    if (cycle_id > last_applied_cycle_) {
        last_applied_cycle_ = cycle_id;
    }
    if (event_id != simulation::kInvalidEventId) {
        seen_event_ids_[seen_head_] = event_id;
        seen_head_ = (seen_head_ + 1U) % kRecentEventIdGuardCapacity;
        if (seen_count_ < kRecentEventIdGuardCapacity) {
            ++seen_count_;
        }
    }
}

void EconomySystem::schedule_next_cycle(simulation::WorldTime from_time) {
    if (sim_ == nullptr) {
        return;
    }
    const std::int64_t interval = config_.cycle_interval_seconds;
    const simulation::WorldTime next_time = ((from_time / interval) + 1) * interval;
    const std::uint64_t cycle_id = next_cycle_number_++;

    const simulation::EventId id = sim_->schedule_event(
        next_time,
        kEconomyCycleEventType,
        kEconomySubsystemId,
        15,
        cycle_id,
        interval,
        localization::tr(localization::StringId::EventEconomyCycle));

    diagnostics_.next_cycle_event_id = id;
    diagnostics_.next_cycle_time = next_time;
}

bool EconomySystem::hourly_flows_active() const noexcept {
    return config_.enable_hourly_flows &&
           config_.hourly_interval_seconds > 0 &&
           config_.hourly_interval_seconds < config_.cycle_interval_seconds &&
           (config_.cycle_interval_seconds % config_.hourly_interval_seconds) == 0;
}

std::int64_t EconomySystem::hourly_net_rate(std::uint8_t nation_id, ResourceId resource) const noexcept {
    const NationalEconomy* nat = nation_economy(nation_id);
    const auto r_idx = static_cast<std::size_t>(resource);
    if (nat == nullptr || r_idx >= kResourceCount) {
        return 0;
    }
    const std::int64_t steps = (config_.hourly_interval_seconds > 0)
        ? std::max<std::int64_t>(1, config_.cycle_interval_seconds / config_.hourly_interval_seconds)
        : 24;
    const std::int64_t daily_net = nat->resources[r_idx].production - nat->resources[r_idx].consumption;
    return daily_net / steps;
}

void EconomySystem::schedule_next_hourly(simulation::WorldTime from_time) {
    if (sim_ == nullptr || !hourly_flows_active()) {
        return;
    }
    const std::int64_t interval = config_.hourly_interval_seconds;
    const simulation::WorldTime next_time = ((from_time / interval) + 1) * interval;
    const std::uint64_t hour_id = next_hour_number_++;

    // Prioridad 10 (< 15 del ciclo diario) para garantizar que la hora 24 se aplique
    // estrictamente antes del cierre contable diario en el límite exacto de 86400 s.
    const simulation::EventId id = sim_->schedule_event(
        next_time,
        kEconomyHourlyEventType,
        kEconomySubsystemId,
        10,
        hour_id,
        interval,
        "Flujo económico horario");

    diagnostics_.next_hourly_event_id = id;
    diagnostics_.next_hourly_time = next_time;
}

void EconomySystem::apply_hourly_flow(
    simulation::EventId event_id,
    std::uint64_t hour_id,
    simulation::WorldTime world_time) {
    (void)event_id;
    (void)hour_id;
    (void)world_time;
    if (!hourly_flows_active()) {
        return;
    }
    if (hourly_accum_.size() != nations_.size()) {
        hourly_accum_.assign(nations_.size(), HourlyAccum{});
    }
    const std::int64_t steps = std::max<std::int64_t>(
        1, config_.cycle_interval_seconds / config_.hourly_interval_seconds);

    for (std::size_t i = 0; i < nations_.size(); ++i) {
        NationalEconomy& nat = nations_[i];
        HourlyAccum& ha = hourly_accum_[i];
        for (std::size_t r = 0; r < kResourceCount; ++r) {
            ResourceLedger& ledger = nat.resources[r];
            const auto rid = static_cast<ResourceId>(r);

            const std::int64_t prod_num = std::max<std::int64_t>(0, ledger.production) + ha.prod_rem[r];
            const std::int64_t q_p = prod_num / steps;
            ha.prod_rem[r] = prod_num % steps;

            const std::int64_t cons_num = std::max<std::int64_t>(0, ledger.consumption) + ha.cons_rem[r];
            const std::int64_t q_c = cons_num / steps;
            ha.cons_rem[r] = cons_num % steps;

            bool overflow = false;
            bool underflow = false;
            std::int64_t deficit = 0;
            const std::int64_t prev_stock = ledger.stock;
            const std::int64_t after_prod = safe_add_stock(prev_stock, q_p, overflow, underflow, deficit);
            if (overflow) {
                ha.overflow_cycle[r] = true;
            }
            ha.prod_applied_cycle[r] += (after_prod - prev_stock);

            const std::int64_t after_cons = safe_add_stock(after_prod, -q_c, overflow, underflow, deficit);
            if (underflow && rid == ResourceId::Money && config_.enable_emergency_debt) {
                const std::int64_t room = std::max<std::int64_t>(0, nat.crisis.max_debt_limit - nat.crisis.debt_balance);
                const std::int64_t borrowed = std::min<std::int64_t>(deficit, room);
                if (borrowed > 0) {
                    nat.crisis.debt_balance += borrowed;
                    deficit -= borrowed;
                    underflow = (deficit > 0);
                }
            }
            if (underflow) {
                ha.deficit_cycle[r] += deficit;
            }
            ha.cons_applied_cycle[r] += (after_prod - after_cons);
            ledger.stock = after_cons;
        }
        ++ha.ticks_in_cycle;
    }

    ++diagnostics_.hourly_ticks_processed;
    diagnostics_.economy_checksum = compute_checksum();
}

std::int64_t EconomySystem::safe_add_stock(
    std::int64_t base,
    std::int64_t delta,
    bool& out_overflow,
    bool& out_underflow,
    std::int64_t& out_deficit) const noexcept {
    out_overflow = false;
    out_underflow = false;
    out_deficit = 0;

    if (delta >= 0) {
        if (base > config_.max_stock_cap - delta) {
            out_overflow = true;
            return config_.max_stock_cap;
        }
        return base + delta;
    }

    const std::int64_t loss = (delta == std::numeric_limits<std::int64_t>::min())
        ? config_.max_stock_cap
        : -delta;
    if (loss > base) {
        out_underflow = true;
        out_deficit = loss - base;
        return 0;
    }
    return base - loss;
}

void EconomySystem::record_transaction(
    simulation::EventId event_id,
    simulation::WorldTime world_time,
    std::uint8_t nation_id,
    ResourceId resource,
    std::int64_t delta,
    std::int64_t resulting_stock,
    TransactionKind kind,
    bool error_flag) noexcept {
    EconomicTransaction& slot = tx_log_[tx_head_];
    slot.tx_id = next_tx_id_++;
    slot.event_id = event_id;
    slot.world_time = world_time;
    slot.nation_id = nation_id;
    slot.resource = resource;
    slot.delta = delta;
    slot.resulting_stock = resulting_stock;
    slot.kind = kind;
    slot.error_flag = error_flag;

    tx_head_ = (tx_head_ + 1U) % kTransactionLogCapacity;
    if (tx_count_ < kTransactionLogCapacity) {
        ++tx_count_;
    }
    ++diagnostics_.transactions_recorded;
}

void EconomySystem::record_shortage(
    std::uint64_t cycle_number,
    simulation::WorldTime world_time,
    std::uint8_t nation_id,
    ResourceId resource,
    std::int64_t deficit) noexcept {
    ShortageWarning& slot = shortage_log_[shortage_head_];
    slot.cycle_number = cycle_number;
    slot.world_time = world_time;
    slot.nation_id = nation_id;
    slot.resource = resource;
    slot.deficit = deficit;

    shortage_head_ = (shortage_head_ + 1U) % kShortageLogCapacity;
    if (shortage_count_ < kShortageLogCapacity) {
        ++shortage_count_;
    }
    ++diagnostics_.shortage_events;
}

void EconomySystem::apply_cycle(
    simulation::EventId event_id,
    std::uint64_t cycle_id,
    simulation::WorldTime world_time) {
    const std::uint64_t t_start_ns = platform::get_monotonic_time_ns();

    recalculate_national_aggregates();

    for (NationalEconomy& nat : nations_) {
        const CrisisStage prev_stage = nat.crisis.stage;
        EconomyHistoryEntry entry = {};
        entry.cycle_number = cycle_id;
        entry.world_time = world_time;
        entry.balance = nat.balance;
        entry.corruption_loss = nat.budget.corruption_loss;
        entry.had_shortage = false;
        nat.any_shortage = false;

        // Registrar explícitamente la pérdida fiscal por corrupción de sobreexpansión.
        if (nat.budget.corruption_loss > 0) {
            nat.budget.total_corruption_lost += nat.budget.corruption_loss;
            record_transaction(
                event_id,
                world_time,
                nat.nation_id,
                ResourceId::Money,
                -nat.budget.corruption_loss,
                nat.resources[static_cast<std::size_t>(ResourceId::Money)].stock,
                TransactionKind::Corruption,
                false);
        }

        // Registrar intereses reales de deuda pública si corresponde.
        if (nat.budget.debt_interest_expense > 0) {
            nat.budget.total_debt_interest_paid += nat.budget.debt_interest_expense;
            record_transaction(
                event_id,
                world_time,
                nat.nation_id,
                ResourceId::Money,
                -nat.budget.debt_interest_expense,
                nat.resources[static_cast<std::size_t>(ResourceId::Money)].stock,
                TransactionKind::DebtInterest,
                false);
        }

        if (hourly_accum_.size() != nations_.size()) {
            hourly_accum_.assign(nations_.size(), HourlyAccum{});
        }
        HourlyAccum& ha = hourly_accum_[static_cast<std::size_t>(&nat - nations_.data())];
        const bool used_hourly = (ha.ticks_in_cycle > 0U);

        for (std::size_t r = 0; r < kResourceCount; ++r) {
            ResourceLedger& ledger = nat.resources[r];
            const auto rid = static_cast<ResourceId>(r);
            const std::int64_t prev_stock = ledger.stock;
            ledger.last_deficit = 0;

            bool overflow = false;
            bool underflow = false;
            std::int64_t deficit = 0;
            std::int64_t after_cons = prev_stock;

            if (used_hourly) {
                // Los flujos de producción y consumo ya se acumularon/descontaron cada hora.
                // Aquí consolidamos el resultado diario sin volver a aplicarlos (cero doble cobro).
                overflow = ha.overflow_cycle[r];
                deficit = ha.deficit_cycle[r];
                underflow = (deficit > 0);

                if (overflow) {
                    ++diagnostics_.overflows_blocked;
                    record_transaction(
                        event_id, world_time, nat.nation_id, rid,
                        ledger.production, ledger.stock, TransactionKind::OverflowBlocked, true);
                } else if (ha.prod_applied_cycle[r] > 0) {
                    record_transaction(
                        event_id, world_time, nat.nation_id, rid,
                        ha.prod_applied_cycle[r], ledger.stock,
                        (rid == ResourceId::Money) ? TransactionKind::Income : TransactionKind::Production,
                        false);
                }

                if (!underflow && rid == ResourceId::Money && config_.enable_emergency_debt &&
                    nat.crisis.debt_balance > 0) {
                    const std::int64_t cash_surplus = std::max<std::int64_t>(
                        0, ha.prod_applied_cycle[r] - ha.cons_applied_cycle[r]);
                    const std::int64_t repay = std::min<std::int64_t>(nat.crisis.debt_balance, cash_surplus);
                    if (repay > 0) {
                        nat.crisis.debt_balance -= repay;
                        after_cons = std::max<std::int64_t>(0, after_cons - repay);
                        record_transaction(
                            event_id, world_time, nat.nation_id, ResourceId::Money,
                            -repay, after_cons, TransactionKind::DebtRepayment, false);
                    }
                }
            } else {
                // 1) Producción / ingresos netos (modo diario compacto sin ticks horarios).
                std::int64_t after_prod = safe_add_stock(prev_stock, ledger.production, overflow, underflow, deficit);
                if (overflow) {
                    ++diagnostics_.overflows_blocked;
                    record_transaction(
                        event_id, world_time, nat.nation_id, rid,
                        ledger.production, after_prod, TransactionKind::OverflowBlocked, true);
                } else if (ledger.production > 0) {
                    record_transaction(
                        event_id, world_time, nat.nation_id, rid,
                        ledger.production, after_prod,
                        (rid == ResourceId::Money) ? TransactionKind::Income : TransactionKind::Production,
                        false);
                }

                // 2) Consumo / gastos recurrentes, deuda de emergencia acotada y detección de escasez.
                after_cons = safe_add_stock(after_prod, -ledger.consumption, overflow, underflow, deficit);
                if (underflow && rid == ResourceId::Money && config_.enable_emergency_debt) {
                    const std::int64_t room = std::max<std::int64_t>(0, nat.crisis.max_debt_limit - nat.crisis.debt_balance);
                    const std::int64_t borrowed = std::min<std::int64_t>(deficit, room);
                    if (borrowed > 0) {
                        nat.crisis.debt_balance += borrowed;
                        deficit -= borrowed;
                        underflow = (deficit > 0);
                    }
                } else if (!underflow && rid == ResourceId::Money && config_.enable_emergency_debt &&
                           nat.crisis.debt_balance > 0) {
                    const std::int64_t cash_surplus = std::max<std::int64_t>(0, ledger.production - ledger.consumption);
                    const std::int64_t repay = std::min<std::int64_t>(nat.crisis.debt_balance, cash_surplus);
                    if (repay > 0) {
                        nat.crisis.debt_balance -= repay;
                        after_cons -= repay;
                        record_transaction(
                            event_id, world_time, nat.nation_id, ResourceId::Money,
                            -repay, after_cons, TransactionKind::DebtRepayment, false);
                    }
                }
            }

            if (underflow) {
                nat.any_shortage = true;
                entry.had_shortage = true;
                ++ledger.shortage_count;
                ++ledger.consecutive_shortages;
                ledger.last_deficit = deficit;
                record_shortage(cycle_id, world_time, nat.nation_id, rid, deficit);
                record_transaction(
                    event_id, world_time, nat.nation_id, rid,
                    -deficit, after_cons, TransactionKind::ShortageClamp, true);
                ENGINE_LOG_WARN(
                    "econ",
                    "Escasez detectada | ciclo=%llu | nación=%u | recurso=%s | déficit=%lld %s | racha=%u",
                    static_cast<unsigned long long>(cycle_id),
                    static_cast<unsigned int>(nat.nation_id),
                    resource_name_es(rid),
                    static_cast<long long>(deficit),
                    resource_unit_es(rid),
                    static_cast<unsigned int>(ledger.consecutive_shortages));
            } else {
                // Recuperación real de este recurso si cerró el ciclo cubriendo su consumo.
                ledger.consecutive_shortages = 0U;
                const std::int64_t cons_logged = used_hourly ? ha.cons_applied_cycle[r] : ledger.consumption;
                if (cons_logged > 0) {
                    record_transaction(
                        event_id, world_time, nat.nation_id, rid,
                        -cons_logged, after_cons,
                        (rid == ResourceId::Money) ? TransactionKind::Expense : TransactionKind::Consumption,
                        false);
                }
            }

            ledger.stock = after_cons;
            ledger.net_variation = used_hourly
                ? (ha.prod_applied_cycle[r] - ha.cons_applied_cycle[r])
                : (ledger.stock - prev_stock);
            entry.net[r] = ledger.net_variation;

            if (used_hourly) {
                ha.prod_applied_cycle[r] = 0;
                ha.cons_applied_cycle[r] = 0;
                ha.deficit_cycle[r] = 0;
                ha.overflow_cycle[r] = false;
            }
        }
        if (used_hourly) {
            ha.ticks_in_cycle = 0U;
        }

        // Actualizar estado real de Capacidad Industrial: disenso, suministros y progreso de mejoras.
        nat.ic.dissent_pct = std::clamp<std::int32_t>(nat.ic.dissent_pct + nat.ic.dissent_delta_day, 0, 100);
        const std::int64_t next_supplies = nat.ic.supplies_stock + nat.ic.supplies_produced - nat.ic.supplies_consumed;
        nat.ic.supplies_stock = std::clamp<std::int64_t>(next_supplies, 0, config_.max_stock_cap);
        const std::size_t c_upgr = static_cast<std::size_t>(IcCategory::Upgrades);
        if (nat.ic.upgrade_backlog_units > 0 && nat.ic.allocated_ic[c_upgr] > 0) {
            const std::int32_t step = std::clamp<std::int32_t>(
                (nat.ic.allocated_ic[c_upgr] * 100) / std::max<std::int32_t>(1, nat.ic.needed_ic[c_upgr] * 5),
                1,
                25);
            nat.ic.upgrade_progress_pct = std::min<std::int32_t>(100, nat.ic.upgrade_progress_pct + step);
        } else if (nat.ic.upgrade_backlog_units == 0) {
            nat.ic.upgrade_progress_pct = 0;
        }

        // Actualizar rachas de déficit fiscal / recuperación económica.
        const std::size_t idx_money = static_cast<std::size_t>(ResourceId::Money);
        if (nat.balance < 0 || nat.resources[idx_money].last_deficit > 0) {
            ++nat.money_deficit_streak;
            nat.recovery_cycles = 0U;
        } else {
            nat.money_deficit_streak = 0U;
            if (!nat.any_shortage && nat.crisis.debt_balance == 0) {
                ++nat.recovery_cycles;
            } else {
                nat.recovery_cycles = 0U;
            }
        }

        // Registrar penalización productiva si hubo escasez prolongada.
        if (nat.any_shortage && nat.shortage_prod_penalty_pct > 0) {
            record_transaction(
                event_id,
                world_time,
                nat.nation_id,
                ResourceId::Grain,
                -static_cast<std::int64_t>(nat.shortage_prod_penalty_pct),
                static_cast<std::int64_t>(nat.total_prod_efficiency_pct),
                TransactionKind::ShortagePenalty,
                true);
        }

        // Reiniciar contadores extraordinarios del ciclo que acaba de cerrar.
        nat.budget.construction_spent_cycle = 0;
        nat.budget.military_spent_cycle = 0;
        nat.budget.production_spent_cycle = 0;
        nat.budget.trade_spent_cycle = 0;

        entry.risk = nat.forecast.insolvency_risk;
        nat.push_history(entry);

        // Registrar escalada de etapa de crisis tras el ciclo si empeoró.
        if (nat.crisis.stage > prev_stage) {
            record_transaction(
                event_id,
                world_time,
                nat.nation_id,
                ResourceId::Money,
                -static_cast<std::int64_t>(nat.crisis.stage),
                nat.crisis.debt_balance,
                TransactionKind::CrisisAction,
                true);
        }
    }

    // Recalcular agregados, penalizaciones y previsiones con los nuevos stocks y rachas.
    recalculate_national_aggregates();

    ++diagnostics_.cycles_processed;
    diagnostics_.economy_checksum = compute_checksum();
    const std::uint64_t elapsed_ns = platform::get_monotonic_time_ns() - t_start_ns;
    diagnostics_.last_cycle_us = elapsed_ns / 1000ULL;
}

void EconomySystem::on_simulation_event(
    const simulation::SimulationEvent& event,
    const simulation::SimulationTick& tick) {
    if (event.type == kEconomyHourlyEventType) {
        const std::uint64_t hour_id = event.payload_a;
        if (hour_id != 0ULL && hour_id <= last_applied_hour_) {
            ++diagnostics_.duplicates_blocked;
            return;
        }
        last_applied_hour_ = hour_id;
        apply_hourly_flow(event.id, hour_id, tick.world_time);
        schedule_next_hourly(tick.world_time);
        return;
    }

    if (event.type != kEconomyCycleEventType) {
        return;
    }

    const std::uint64_t cycle_id = event.payload_a;
    if (is_duplicate_event(event.id, cycle_id)) {
        ++diagnostics_.duplicates_blocked;
        record_transaction(
            event.id, tick.world_time, 0, ResourceId::Money,
            0, 0, TransactionKind::DuplicateBlocked, true);
        return;
    }

    mark_event_processed(event.id, cycle_id);
    apply_cycle(event.id, cycle_id, tick.world_time);
    schedule_next_cycle(tick.world_time);
}

const NationalEconomy* EconomySystem::nation_economy(std::uint8_t nation_id) const noexcept {
    if (nation_id >= nations_.size()) {
        return nullptr;
    }
    return &nations_[nation_id];
}

const ProvinceEconomy* EconomySystem::province_economy(std::uint16_t province_id) const noexcept {
    if (province_id >= provinces_.size()) {
        return nullptr;
    }
    return &provinces_[province_id];
}

const EconomicTransaction* EconomySystem::recent_transaction(std::size_t reverse_index) const noexcept {
    if (reverse_index >= tx_count_) {
        return nullptr;
    }
    const std::size_t idx =
        (tx_head_ + kTransactionLogCapacity - 1U - reverse_index) % kTransactionLogCapacity;
    return &tx_log_[idx];
}

const ShortageWarning* EconomySystem::recent_shortage(std::size_t reverse_index) const noexcept {
    if (reverse_index >= shortage_count_) {
        return nullptr;
    }
    const std::size_t idx =
        (shortage_head_ + kShortageLogCapacity - 1U - reverse_index) % kShortageLogCapacity;
    return &shortage_log_[idx];
}

std::uint64_t EconomySystem::compute_checksum() const noexcept {
    std::uint64_t h = simulation::kFnvOffsetBasis64;
    for (const NationalEconomy& nat : nations_) {
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(nat.nation_id));
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(nat.balance));
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(nat.sliders.grain_share_pct));
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(nat.sliders.coal_share_pct));
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(nat.sliders.oil_share_pct));
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(nat.sliders.tax_rate_pct));
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(nat.sliders.rationing_pct));
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(nat.budget.corruption_pct));
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(nat.shortage_prod_penalty_pct));
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(nat.money_deficit_streak));
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(nat.ic.effective_ic));
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(nat.ic.dissent_pct));
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(nat.ic.supplies_stock));
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(nat.crisis.debt_balance));
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(nat.crisis.stage));
        for (std::size_t c = 0; c < kIcCategoryCount; ++c) {
            h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(nat.ic_sliders.share_pct[c]));
        }
        for (std::size_t r = 0; r < kResourceCount; ++r) {
            h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(nat.resources[r].stock));
            h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(nat.resources[r].net_variation));
            h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(nat.resources[r].consecutive_shortages));
        }
    }
    return h;
}

bool EconomySystem::export_binary(std::vector<std::uint8_t>& out) const noexcept {
    try {
        out.clear();
        persistence::BinaryWriter w(out);
        w.write_u32(4U); // schema ECO1 v4 (flujo horario progresivo exacto + compatibilidad v2/v3)

        w.write_i64(config_.cycle_interval_seconds);
        for (std::size_t r = 0; r < kResourceCount; ++r) w.write_i64(config_.initial_stock[r]);
        for (std::size_t r = 0; r < kResourceCount; ++r) w.write_i64(config_.base_production_by_resource[r]);
        for (std::size_t r = 0; r < kResourceCount; ++r) w.write_i64(config_.base_consumption_per_province[r]);
        w.write_i64(config_.base_tax_per_province);
        w.write_i64(config_.coastal_tax_bonus);
        w.write_i64(config_.base_admin_expense_per_province);
        w.write_i32(config_.coastal_modifier_pct);
        w.write_i32(config_.inland_modifier_pct);
        w.write_i32(config_.large_area_bonus_pct);
        w.write_u16(config_.overexpansion_free_provinces);
        w.write_i32(config_.corruption_per_extra_province_pct);
        w.write_i32(config_.corruption_deficit_surcharge_pct);
        w.write_i32(config_.corruption_max_pct);
        w.write_i32(config_.corruption_prod_penalty_divisor);
        w.write_i32(config_.min_reserve_days);
        w.write_i32(config_.desired_reserve_days);
        w.write_i32(config_.max_reserve_days);
        w.write_i32(config_.war_reserve_bonus_pct);
        w.write_i32(config_.shortage_prod_penalty_per_cycle_pct);
        w.write_i32(config_.shortage_prod_penalty_max_pct);
        w.write_i32(config_.shortage_combat_penalty_per_cycle_pct);
        w.write_i32(config_.shortage_combat_penalty_max_pct);
        w.write_bool(config_.ic_consume_raw_materials);
        w.write_bool(config_.cg_generates_money);
        w.write_i32(config_.base_ic_per_province);
        w.write_i32(config_.ic_per_factory_level);
        w.write_i32(config_.ic_coal_per_10);
        w.write_i32(config_.ic_iron_per_10);
        w.write_i32(config_.ic_wood_per_10);
        w.write_i32(config_.ic_oil_per_10);
        w.write_i32(config_.ic_gas_per_10);
        w.write_i64(config_.cg_money_per_ic);
        w.write_i64(config_.supplies_per_ic);
        w.write_i64(config_.initial_supplies_stock);
        w.write_i32(config_.cg_peace_demand_pct);
        w.write_i32(config_.cg_war_demand_pct);
        w.write_bool(config_.enable_emergency_debt);
        w.write_i32(config_.debt_daily_interest_pct);
        w.write_i32(config_.max_debt_income_days);
        w.write_i64(config_.max_stock_cap);

        w.write_u32(static_cast<std::uint32_t>(nations_.size()));
        for (const NationalEconomy& nat : nations_) {
            w.write_u8(nat.nation_id);
            w.write_u16(nat.province_count);
            for (std::size_t r = 0; r < kResourceCount; ++r) {
                const ResourceLedger& lg = nat.resources[r];
                w.write_i64(lg.stock);
                w.write_i64(lg.production);
                w.write_i64(lg.gross_production);
                w.write_i64(lg.consumption);
                w.write_i64(lg.base_consumption);
                w.write_i64(lg.net_variation);
                w.write_u32(lg.shortage_count);
                w.write_u32(lg.consecutive_shortages);
                w.write_i64(lg.last_deficit);
            }
            w.write_i64(nat.income);
            w.write_i64(nat.expenses);
            w.write_i64(nat.balance);
            w.write_bool(nat.any_shortage);
            for (std::size_t r = 0; r < kResourceCount; ++r) w.write_i64(nat.military_upkeep[r]);
            for (std::size_t r = 0; r < kResourceCount; ++r) w.write_i64(nat.building_upkeep[r]);

            w.write_i32(nat.sliders.grain_share_pct);
            w.write_i32(nat.sliders.coal_share_pct);
            w.write_i32(nat.sliders.oil_share_pct);
            w.write_i32(nat.sliders.tax_rate_pct);
            w.write_i32(nat.sliders.rationing_pct);

            // Campos v3: CI sliders, estado industrial, política de reservas, crisis/deuda.
            for (std::size_t c = 0; c < kIcCategoryCount; ++c) {
                w.write_i32(nat.ic_sliders.share_pct[c]);
                w.write_bool(nat.ic_sliders.locked[c]);
            }
            w.write_bool(nat.ic_sliders.auto_manage);
            w.write_bool(nat.ic_sliders.prioritize_consumer_goods);
            w.write_bool(nat.ic_sliders.prioritize_reinforcements);

            w.write_i32(nat.ic.factory_levels);
            w.write_i32(nat.ic.dissent_pct);
            w.write_i64(nat.ic.supplies_stock);
            w.write_i32(nat.ic.upgrade_progress_pct);
            w.write_i32(nat.ic.active_construction_count);
            w.write_i32(nat.ic.active_unit_order_count);
            w.write_i32(nat.ic.damaged_army_hp_missing);
            w.write_i32(nat.ic.upgrade_backlog_units);
            w.write_i64(nat.ic.committed_construction_money);
            w.write_bool(nat.ic.at_war);

            w.write_i32(nat.reserve_policy.critical_days);
            w.write_i32(nat.reserve_policy.desired_days);
            w.write_i32(nat.reserve_policy.max_days);
            w.write_bool(nat.has_custom_reserve_policy);

            w.write_i64(nat.crisis.debt_balance);
            w.write_u32(nat.crisis.buildings_flagged_for_review);

            w.write_i64(nat.budget.construction_spent_cycle);
            w.write_i64(nat.budget.military_spent_cycle);
            w.write_i64(nat.budget.production_spent_cycle);
            w.write_i64(nat.budget.trade_spent_cycle);
            w.write_i64(nat.budget.total_construction_spent);
            w.write_i64(nat.budget.total_military_spent);
            w.write_i64(nat.budget.total_production_spent);
            w.write_i64(nat.budget.total_trade_spent);
            w.write_i64(nat.budget.total_debt_interest_paid);
            w.write_i64(nat.budget.total_corruption_lost);

            w.write_i32(nat.extra_corruption_pct);
            w.write_u32(nat.money_deficit_streak);
            w.write_u32(nat.recovery_cycles);

            w.write_u32(static_cast<std::uint32_t>(nat.history_count));
            w.write_u32(static_cast<std::uint32_t>(nat.history_head));
            for (std::size_t i = 0; i < kEconomyHistoryCapacity; ++i) {
                const EconomyHistoryEntry& he = nat.history[i];
                w.write_u64(he.cycle_number);
                w.write_i64(he.world_time);
                w.write_i64(he.balance);
                w.write_i64(he.corruption_loss);
                for (std::size_t r = 0; r < kResourceCount; ++r) w.write_i64(he.net[r]);
                w.write_bool(he.had_shortage);
                w.write_u8(static_cast<std::uint8_t>(he.risk));
            }
        }

        w.write_u32(static_cast<std::uint32_t>(provinces_.size()));
        for (const ProvinceEconomy& pe : provinces_) {
            w.write_u16(pe.province_id);
            w.write_u8(pe.nation_id);
            w.write_u8(static_cast<std::uint8_t>(pe.primary_resource));
            w.write_u8(static_cast<std::uint8_t>(pe.primary_subtype));
            w.write_i64(pe.base_production);
            w.write_i32(pe.modifier_pct);
            w.write_i64(pe.effective_production);
            w.write_bool(pe.has_secondary_resource);
            w.write_u8(static_cast<std::uint8_t>(pe.secondary_resource));
            w.write_u8(static_cast<std::uint8_t>(pe.secondary_subtype));
            w.write_i64(pe.secondary_base_production);
            w.write_i64(pe.secondary_production);
            w.write_u8(pe.strategic_importance);
            w.write_i64(pe.tax_income);
            w.write_i32(pe.tax_modifier_pct);
        }

        w.write_u32(static_cast<std::uint32_t>(seen_head_));
        w.write_u32(static_cast<std::uint32_t>(seen_count_));
        for (std::size_t i = 0; i < kRecentEventIdGuardCapacity; ++i) {
            w.write_u64(seen_event_ids_[i]);
        }
        w.write_u64(last_applied_cycle_);
        w.write_u64(next_cycle_number_);
        w.write_u64(next_tx_id_);

        w.write_u32(static_cast<std::uint32_t>(tx_head_));
        w.write_u32(static_cast<std::uint32_t>(tx_count_));
        for (std::size_t i = 0; i < kTransactionLogCapacity; ++i) {
            const EconomicTransaction& tx = tx_log_[i];
            w.write_u64(tx.tx_id);
            w.write_u64(tx.event_id);
            w.write_i64(tx.world_time);
            w.write_u8(tx.nation_id);
            w.write_u8(static_cast<std::uint8_t>(tx.resource));
            w.write_i64(tx.delta);
            w.write_i64(tx.resulting_stock);
            w.write_u8(static_cast<std::uint8_t>(tx.kind));
            w.write_bool(tx.error_flag);
        }

        w.write_u32(static_cast<std::uint32_t>(shortage_head_));
        w.write_u32(static_cast<std::uint32_t>(shortage_count_));
        for (std::size_t i = 0; i < kShortageLogCapacity; ++i) {
            const ShortageWarning& sw = shortage_log_[i];
            w.write_u64(sw.cycle_number);
            w.write_i64(sw.world_time);
            w.write_u8(sw.nation_id);
            w.write_u8(static_cast<std::uint8_t>(sw.resource));
            w.write_i64(sw.deficit);
        }

        w.write_u64(diagnostics_.cycles_processed);
        w.write_u64(diagnostics_.transactions_recorded);
        w.write_u64(diagnostics_.duplicates_blocked);
        w.write_u64(diagnostics_.overflows_blocked);
        w.write_u64(diagnostics_.shortage_events);
        w.write_u64(diagnostics_.validation_errors);
        w.write_u64(diagnostics_.last_cycle_us);
        w.write_u64(diagnostics_.next_cycle_event_id);
        w.write_i64(diagnostics_.next_cycle_time);
        w.write_u64(diagnostics_.economy_checksum);

        // Campos v4: configuración y acumuladores exactos del flujo horario progresivo.
        w.write_bool(config_.enable_hourly_flows);
        w.write_i64(config_.hourly_interval_seconds);
        w.write_u64(diagnostics_.hourly_ticks_processed);
        w.write_u64(diagnostics_.next_hourly_event_id);
        w.write_i64(diagnostics_.next_hourly_time);
        w.write_u64(next_hour_number_);
        w.write_u64(last_applied_hour_);
        w.write_u32(static_cast<std::uint32_t>(hourly_accum_.size()));
        for (const HourlyAccum& ha : hourly_accum_) {
            for (std::size_t r = 0; r < kResourceCount; ++r) w.write_i64(ha.prod_rem[r]);
            for (std::size_t r = 0; r < kResourceCount; ++r) w.write_i64(ha.cons_rem[r]);
            for (std::size_t r = 0; r < kResourceCount; ++r) w.write_i64(ha.prod_applied_cycle[r]);
            for (std::size_t r = 0; r < kResourceCount; ++r) w.write_i64(ha.cons_applied_cycle[r]);
            for (std::size_t r = 0; r < kResourceCount; ++r) w.write_i64(ha.deficit_cycle[r]);
            for (std::size_t r = 0; r < kResourceCount; ++r) w.write_bool(ha.overflow_cycle[r]);
            w.write_u32(ha.ticks_in_cycle);
        }
        return true;
    } catch (...) {
        return false;
    }
}

bool EconomySystem::import_binary(const std::uint8_t* data, std::size_t size) noexcept {
    if (data == nullptr || size == 0U) return false;
    try {
        persistence::BinaryReader r(data, size);
        std::uint32_t schema = 0;
        if (!r.read_u32(schema) || (schema != 2U && schema != 3U && schema != 4U)) return false;

        EconomyConfig cfg;
        if (!r.read_i64(cfg.cycle_interval_seconds)) return false;
        for (std::size_t i = 0; i < kResourceCount; ++i) { if (!r.read_i64(cfg.initial_stock[i])) return false; }
        for (std::size_t i = 0; i < kResourceCount; ++i) { if (!r.read_i64(cfg.base_production_by_resource[i])) return false; }
        for (std::size_t i = 0; i < kResourceCount; ++i) { if (!r.read_i64(cfg.base_consumption_per_province[i])) return false; }
        if (!r.read_i64(cfg.base_tax_per_province) || !r.read_i64(cfg.coastal_tax_bonus) ||
            !r.read_i64(cfg.base_admin_expense_per_province) || !r.read_i32(cfg.coastal_modifier_pct) ||
            !r.read_i32(cfg.inland_modifier_pct) || !r.read_i32(cfg.large_area_bonus_pct) ||
            !r.read_u16(cfg.overexpansion_free_provinces) ||
            !r.read_i32(cfg.corruption_per_extra_province_pct) ||
            !r.read_i32(cfg.corruption_deficit_surcharge_pct) ||
            !r.read_i32(cfg.corruption_max_pct) ||
            !r.read_i32(cfg.corruption_prod_penalty_divisor) ||
            !r.read_i32(cfg.min_reserve_days)) {
            return false;
        }
        if (schema >= 3U) {
            if (!r.read_i32(cfg.desired_reserve_days) ||
                !r.read_i32(cfg.max_reserve_days) ||
                !r.read_i32(cfg.war_reserve_bonus_pct)) {
                return false;
            }
        }
        if (!r.read_i32(cfg.shortage_prod_penalty_per_cycle_pct) ||
            !r.read_i32(cfg.shortage_prod_penalty_max_pct) ||
            !r.read_i32(cfg.shortage_combat_penalty_per_cycle_pct) ||
            !r.read_i32(cfg.shortage_combat_penalty_max_pct)) {
            return false;
        }
        if (schema >= 3U) {
            if (!r.read_bool(cfg.ic_consume_raw_materials) ||
                !r.read_bool(cfg.cg_generates_money) ||
                !r.read_i32(cfg.base_ic_per_province) ||
                !r.read_i32(cfg.ic_per_factory_level) ||
                !r.read_i32(cfg.ic_coal_per_10) ||
                !r.read_i32(cfg.ic_iron_per_10) ||
                !r.read_i32(cfg.ic_wood_per_10) ||
                !r.read_i32(cfg.ic_oil_per_10) ||
                !r.read_i32(cfg.ic_gas_per_10) ||
                !r.read_i64(cfg.cg_money_per_ic) ||
                !r.read_i64(cfg.supplies_per_ic) ||
                !r.read_i64(cfg.initial_supplies_stock) ||
                !r.read_i32(cfg.cg_peace_demand_pct) ||
                !r.read_i32(cfg.cg_war_demand_pct) ||
                !r.read_bool(cfg.enable_emergency_debt) ||
                !r.read_i32(cfg.debt_daily_interest_pct) ||
                !r.read_i32(cfg.max_debt_income_days)) {
                return false;
            }
        }
        if (!r.read_i64(cfg.max_stock_cap)) return false;
        if (cfg.cycle_interval_seconds <= 0 || cfg.max_stock_cap <= 0) return false;

        std::uint32_t ncount = 0;
        if (!r.read_u32(ncount) || ncount > 256U) return false;
        std::vector<NationalEconomy> nations(ncount);
        for (std::uint32_t i = 0; i < ncount; ++i) {
            NationalEconomy& nat = nations[i];
            if (!r.read_u8(nat.nation_id) || !r.read_u16(nat.province_count)) return false;
            for (std::size_t ri = 0; ri < kResourceCount; ++ri) {
                ResourceLedger& lg = nat.resources[ri];
                if (!r.read_i64(lg.stock) || !r.read_i64(lg.production) ||
                    !r.read_i64(lg.gross_production) || !r.read_i64(lg.consumption) ||
                    !r.read_i64(lg.base_consumption) || !r.read_i64(lg.net_variation) ||
                    !r.read_u32(lg.shortage_count) || !r.read_u32(lg.consecutive_shortages) ||
                    !r.read_i64(lg.last_deficit)) {
                    return false;
                }
                lg.stock = std::clamp<std::int64_t>(lg.stock, 0, cfg.max_stock_cap);
            }
            if (!r.read_i64(nat.income) || !r.read_i64(nat.expenses) ||
                !r.read_i64(nat.balance) || !r.read_bool(nat.any_shortage)) {
                return false;
            }
            for (std::size_t ri = 0; ri < kResourceCount; ++ri) { if (!r.read_i64(nat.military_upkeep[ri])) return false; }
            for (std::size_t ri = 0; ri < kResourceCount; ++ri) { if (!r.read_i64(nat.building_upkeep[ri])) return false; }

            if (!r.read_i32(nat.sliders.grain_share_pct) ||
                !r.read_i32(nat.sliders.coal_share_pct) ||
                !r.read_i32(nat.sliders.oil_share_pct) ||
                !r.read_i32(nat.sliders.tax_rate_pct) ||
                !r.read_i32(nat.sliders.rationing_pct)) {
                return false;
            }
            if (schema >= 3U) {
                for (std::size_t c = 0; c < kIcCategoryCount; ++c) {
                    if (!r.read_i32(nat.ic_sliders.share_pct[c]) ||
                        !r.read_bool(nat.ic_sliders.locked[c])) {
                        return false;
                    }
                }
                if (!r.read_bool(nat.ic_sliders.auto_manage) ||
                    !r.read_bool(nat.ic_sliders.prioritize_consumer_goods) ||
                    !r.read_bool(nat.ic_sliders.prioritize_reinforcements) ||
                    !r.read_i32(nat.ic.factory_levels) ||
                    !r.read_i32(nat.ic.dissent_pct) ||
                    !r.read_i64(nat.ic.supplies_stock) ||
                    !r.read_i32(nat.ic.upgrade_progress_pct) ||
                    !r.read_i32(nat.ic.active_construction_count) ||
                    !r.read_i32(nat.ic.active_unit_order_count) ||
                    !r.read_i32(nat.ic.damaged_army_hp_missing) ||
                    !r.read_i32(nat.ic.upgrade_backlog_units) ||
                    !r.read_i64(nat.ic.committed_construction_money) ||
                    !r.read_bool(nat.ic.at_war) ||
                    !r.read_i32(nat.reserve_policy.critical_days) ||
                    !r.read_i32(nat.reserve_policy.desired_days) ||
                    !r.read_i32(nat.reserve_policy.max_days) ||
                    !r.read_bool(nat.has_custom_reserve_policy) ||
                    !r.read_i64(nat.crisis.debt_balance) ||
                    !r.read_u32(nat.crisis.buildings_flagged_for_review)) {
                    return false;
                }
                if (!r.read_i64(nat.budget.construction_spent_cycle) ||
                    !r.read_i64(nat.budget.military_spent_cycle) ||
                    !r.read_i64(nat.budget.production_spent_cycle) ||
                    !r.read_i64(nat.budget.trade_spent_cycle) ||
                    !r.read_i64(nat.budget.total_construction_spent) ||
                    !r.read_i64(nat.budget.total_military_spent) ||
                    !r.read_i64(nat.budget.total_production_spent) ||
                    !r.read_i64(nat.budget.total_trade_spent) ||
                    !r.read_i64(nat.budget.total_debt_interest_paid) ||
                    !r.read_i64(nat.budget.total_corruption_lost)) {
                    return false;
                }
            } else {
                // Migración limpia desde ECO1 v2.
                nat.ic_sliders = IcAllocationSliders{};
                nat.ic = IndustrialCapacityState{};
                nat.ic.supplies_stock = std::max<std::int64_t>(0, cfg.initial_supplies_stock);
                nat.reserve_policy = ReservePolicyDays{cfg.min_reserve_days, cfg.desired_reserve_days, cfg.max_reserve_days};
                nat.has_custom_reserve_policy = false;
                nat.crisis = CrisisMeasuresState{};
                if (!r.read_i64(nat.budget.construction_spent_cycle) ||
                    !r.read_i64(nat.budget.military_spent_cycle) ||
                    !r.read_i64(nat.budget.production_spent_cycle) ||
                    !r.read_i64(nat.budget.total_construction_spent) ||
                    !r.read_i64(nat.budget.total_military_spent) ||
                    !r.read_i64(nat.budget.total_production_spent) ||
                    !r.read_i64(nat.budget.total_corruption_lost)) {
                    return false;
                }
            }
            if (!r.read_i32(nat.extra_corruption_pct) ||
                !r.read_u32(nat.money_deficit_streak) ||
                !r.read_u32(nat.recovery_cycles)) {
                return false;
            }

            std::uint32_t hcount = 0, hhead = 0;
            if (!r.read_u32(hcount) || !r.read_u32(hhead) ||
                hcount > kEconomyHistoryCapacity || hhead >= kEconomyHistoryCapacity) {
                return false;
            }
            nat.history_count = hcount;
            nat.history_head = hhead;
            for (std::size_t hi = 0; hi < kEconomyHistoryCapacity; ++hi) {
                EconomyHistoryEntry& he = nat.history[hi];
                std::uint8_t risk_u8 = 0;
                if (!r.read_u64(he.cycle_number) || !r.read_i64(he.world_time) ||
                    !r.read_i64(he.balance) || !r.read_i64(he.corruption_loss)) {
                    return false;
                }
                for (std::size_t ri = 0; ri < kResourceCount; ++ri) { if (!r.read_i64(he.net[ri])) return false; }
                if (!r.read_bool(he.had_shortage) || !r.read_u8(risk_u8)) return false;
                he.risk = (risk_u8 <= static_cast<std::uint8_t>(InsolvencyRisk::Insolvent))
                    ? static_cast<InsolvencyRisk>(risk_u8) : InsolvencyRisk::Healthy;
            }
        }

        std::uint32_t pcount = 0;
        if (!r.read_u32(pcount) || pcount > 10000U) return false;
        std::vector<ProvinceEconomy> provs(pcount);
        for (std::uint32_t i = 0; i < pcount; ++i) {
            ProvinceEconomy& pe = provs[i];
            std::uint8_t pr_u8 = 0, ps_u8 = 0, sr_u8 = 0, ss_u8 = 0;
            if (!r.read_u16(pe.province_id) || !r.read_u8(pe.nation_id) ||
                !r.read_u8(pr_u8) || !r.read_u8(ps_u8) ||
                !r.read_i64(pe.base_production) || !r.read_i32(pe.modifier_pct) ||
                !r.read_i64(pe.effective_production) || !r.read_bool(pe.has_secondary_resource) ||
                !r.read_u8(sr_u8) || !r.read_u8(ss_u8) ||
                !r.read_i64(pe.secondary_base_production) || !r.read_i64(pe.secondary_production) ||
                !r.read_u8(pe.strategic_importance) || !r.read_i64(pe.tax_income) ||
                !r.read_i32(pe.tax_modifier_pct)) {
                return false;
            }
            pe.primary_resource = (pr_u8 < kResourceCount) ? static_cast<ResourceId>(pr_u8) : ResourceId::Grain;
            pe.primary_subtype = (ps_u8 <= static_cast<std::uint8_t>(ResourceSubtype::Gas))
                ? static_cast<ResourceSubtype>(ps_u8) : ResourceSubtype::General;
            pe.secondary_resource = (sr_u8 < kResourceCount) ? static_cast<ResourceId>(sr_u8) : pe.primary_resource;
            pe.secondary_subtype = (ss_u8 <= static_cast<std::uint8_t>(ResourceSubtype::Gas))
                ? static_cast<ResourceSubtype>(ss_u8) : pe.primary_subtype;
            if (pe.has_secondary_resource) {
                pe.secondary_resource = pe.primary_resource;
                pe.secondary_subtype = pe.primary_subtype;
                pe.secondary_base_production = pe.base_production;
                pe.secondary_production = pe.effective_production;
            } else {
                pe.secondary_resource = pe.primary_resource;
                pe.secondary_subtype = pe.primary_subtype;
                pe.secondary_base_production = 0;
                pe.secondary_production = 0;
            }
        }

        std::uint32_t sh = 0, sc = 0;
        if (!r.read_u32(sh) || !r.read_u32(sc) ||
            sh >= kRecentEventIdGuardCapacity || sc > kRecentEventIdGuardCapacity) {
            return false;
        }
        std::array<simulation::EventId, kRecentEventIdGuardCapacity> seen = {};
        for (std::size_t i = 0; i < kRecentEventIdGuardCapacity; ++i) {
            if (!r.read_u64(seen[i])) return false;
        }
        std::uint64_t last_cyc = 0, next_cyc = 1, next_tx = 1;
        if (!r.read_u64(last_cyc) || !r.read_u64(next_cyc) || !r.read_u64(next_tx)) return false;

        std::uint32_t th = 0, tc = 0;
        if (!r.read_u32(th) || !r.read_u32(tc) ||
            th >= kTransactionLogCapacity || tc > kTransactionLogCapacity) {
            return false;
        }
        std::array<EconomicTransaction, kTransactionLogCapacity> tx_log = {};
        for (std::size_t i = 0; i < kTransactionLogCapacity; ++i) {
            EconomicTransaction& tx = tx_log[i];
            std::uint8_t res_u8 = 0, kind_u8 = 0;
            if (!r.read_u64(tx.tx_id) || !r.read_u64(tx.event_id) || !r.read_i64(tx.world_time) ||
                !r.read_u8(tx.nation_id) || !r.read_u8(res_u8) || !r.read_i64(tx.delta) ||
                !r.read_i64(tx.resulting_stock) || !r.read_u8(kind_u8) || !r.read_bool(tx.error_flag)) {
                return false;
            }
            tx.resource = (res_u8 < kResourceCount) ? static_cast<ResourceId>(res_u8) : ResourceId::Grain;
            tx.kind = (kind_u8 <= static_cast<std::uint8_t>(TransactionKind::CrisisAction))
                ? static_cast<TransactionKind>(kind_u8) : TransactionKind::Production;
        }

        std::uint32_t wh = 0, wc = 0;
        if (!r.read_u32(wh) || !r.read_u32(wc) ||
            wh >= kShortageLogCapacity || wc > kShortageLogCapacity) {
            return false;
        }
        std::array<ShortageWarning, kShortageLogCapacity> sw_log = {};
        for (std::size_t i = 0; i < kShortageLogCapacity; ++i) {
            ShortageWarning& sw = sw_log[i];
            std::uint8_t res_u8 = 0;
            if (!r.read_u64(sw.cycle_number) || !r.read_i64(sw.world_time) ||
                !r.read_u8(sw.nation_id) || !r.read_u8(res_u8) || !r.read_i64(sw.deficit)) {
                return false;
            }
            sw.resource = (res_u8 < kResourceCount) ? static_cast<ResourceId>(res_u8) : ResourceId::Grain;
        }

        EconomyDiagnostics diag = {};
        if (!r.read_u64(diag.cycles_processed) || !r.read_u64(diag.transactions_recorded) ||
            !r.read_u64(diag.duplicates_blocked) || !r.read_u64(diag.overflows_blocked) ||
            !r.read_u64(diag.shortage_events) || !r.read_u64(diag.validation_errors) ||
            !r.read_u64(diag.last_cycle_us) || !r.read_u64(diag.next_cycle_event_id) ||
            !r.read_i64(diag.next_cycle_time) || !r.read_u64(diag.economy_checksum)) {
            return false;
        }

        std::vector<HourlyAccum> haccum(nations.size());
        std::uint64_t next_hr = 1ULL;
        std::uint64_t last_hr = 0ULL;
        if (schema >= 4U) {
            if (!r.read_bool(cfg.enable_hourly_flows) ||
                !r.read_i64(cfg.hourly_interval_seconds) ||
                !r.read_u64(diag.hourly_ticks_processed) ||
                !r.read_u64(diag.next_hourly_event_id) ||
                !r.read_i64(diag.next_hourly_time) ||
                !r.read_u64(next_hr) ||
                !r.read_u64(last_hr)) {
                return false;
            }
            if (cfg.hourly_interval_seconds <= 0) cfg.hourly_interval_seconds = simulation::kSecondsPerHour;
            std::uint32_t hacount = 0;
            if (!r.read_u32(hacount) || hacount > 256U) return false;
            haccum.assign(hacount, HourlyAccum{});
            for (std::uint32_t i = 0; i < hacount; ++i) {
                HourlyAccum& ha = haccum[i];
                for (std::size_t ri = 0; ri < kResourceCount; ++ri) { if (!r.read_i64(ha.prod_rem[ri])) return false; }
                for (std::size_t ri = 0; ri < kResourceCount; ++ri) { if (!r.read_i64(ha.cons_rem[ri])) return false; }
                for (std::size_t ri = 0; ri < kResourceCount; ++ri) { if (!r.read_i64(ha.prod_applied_cycle[ri])) return false; }
                for (std::size_t ri = 0; ri < kResourceCount; ++ri) { if (!r.read_i64(ha.cons_applied_cycle[ri])) return false; }
                for (std::size_t ri = 0; ri < kResourceCount; ++ri) { if (!r.read_i64(ha.deficit_cycle[ri])) return false; }
                for (std::size_t ri = 0; ri < kResourceCount; ++ri) { if (!r.read_bool(ha.overflow_cycle[ri])) return false; }
                if (!r.read_u32(ha.ticks_in_cycle)) return false;
            }
        }

        config_ = cfg;
        nations_ = std::move(nations);
        provinces_ = std::move(provs);
        hourly_accum_ = std::move(haccum);
        next_hour_number_ = next_hr;
        last_applied_hour_ = last_hr;
        seen_event_ids_ = seen;
        seen_head_ = sh;
        seen_count_ = sc;
        last_applied_cycle_ = last_cyc;
        next_cycle_number_ = next_cyc;
        next_tx_id_ = next_tx;
        tx_log_ = tx_log;
        tx_head_ = th;
        tx_count_ = tc;
        shortage_log_ = sw_log;
        shortage_head_ = wh;
        shortage_count_ = wc;
        diagnostics_ = diag;
        recalculate_national_aggregates();
        diagnostics_.economy_checksum = compute_checksum();
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace engine::economy
