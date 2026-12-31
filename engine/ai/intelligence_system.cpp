#include "engine/ai/intelligence_system.hpp"

#include <algorithm>
#include <cstdarg>
#include <cstdio>

#include "engine/persistence/binary_codec.hpp"

namespace engine::ai {

namespace {

std::int32_t clamp_i32(std::int32_t v, std::int32_t lo, std::int32_t hi) noexcept {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

std::uint32_t hash_u32(std::uint32_t x) noexcept {
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

const char* kAgentCodenames[12] = {
    "Águila", "Centinela", "Bruma", "Cuervo", "Halcón", "Sombra",
    "Lince", "Faro", "Espectro", "Vigia", "Zorro", "Alfil"
};

} // namespace

void IntelligenceSystem::reset() noexcept {
    world_ = nullptr;
    sim_ = nullptr;
    econ_ = nullptr;
    mil_ = nullptr;
    diplo_ = nullptr;
    views_.clear();
    active_ops_.clear();
    agents_.clear();
    sabotage_effects_.clear();
    next_op_id_ = 1U;
    next_agent_id_ = 1U;
    next_agent_token_ = 1;
    next_sabotage_id_ = 1U;
    next_intercept_id_ = 1U;
    daily_tick_event_id_ = simulation::kInvalidEventId;
    log_head_ = 0;
    log_count_ = 0;
    ops_launched_ = 0;
    ops_succeeded_ = 0;
    ops_detected_ = 0;
    agents_recruited_ = 0;
    agents_captured_ = 0;
    agents_recovered_ = 0;
    sabotages_applied_ = 0;
    diplo_intercepts_ = 0;
    strategic_thefts_ = 0;
}

void IntelligenceSystem::initialize(
    const world::WorldMap& world,
    simulation::SimulationManager& sim,
    economy::EconomySystem& econ,
    military::MilitarySystem& mil,
    DiplomaticSystem& diplo,
    const AIConfig& config) noexcept {
    reset();
    world_ = &world;
    sim_ = &sim;
    econ_ = &econ;
    mil_ = &mil;
    diplo_ = &diplo;
    config_ = config;

    const std::size_t n_count = std::min(world.nations.size(), kMaxAINations);
    views_.resize(n_count);
    for (std::size_t i = 0; i < n_count; ++i) {
        NationIntelView& v = views_[i];
        v.nation_id = static_cast<std::uint8_t>(i);
        v.last_refresh_time = sim.current_time();
        v.provinces.resize(world.provinces.size());
        for (std::size_t p = 0; p < world.provinces.size(); ++p) {
            v.provinces[p].province_id = static_cast<std::uint16_t>(p);
            // La propiedad territorial básica (mapa político) sí es pública; las fuerzas no.
            v.provinces[p].observed_owner = world.provinces[p].nation_id;
            v.provinces[p].level = KnowledgeLevel::Unknown;
            v.provinces[p].confidence_pct = 0;
        }
        for (std::size_t j = 0; j < n_count; ++j) {
            v.nations[j].nation_id = static_cast<std::uint8_t>(j);
            v.nations[j].level = (i == j) ? KnowledgeLevel::Exact : KnowledgeLevel::Unknown;
            v.nations[j].confidence_pct = (i == j) ? 100 : 0;
        }
    }

    refresh_all_intel(sim.current_time());
    schedule_next_sabotage_tick(sim.current_time());
}

std::int32_t IntelligenceSystem::estimate_army_strength_noisy(
    const military::Army& army,
    std::uint8_t viewer,
    std::int32_t confidence_pct) const noexcept {
    if (mil_ == nullptr) return 0;
    const auto br = mil_->evaluate_army_strength(army.id, false, army.location_province);
    const std::int32_t exact = std::max(1, br.effective_defense);
    if (confidence_pct >= 98) return exact;
    const std::int32_t spread_pct = std::max(5, (100 - confidence_pct) / 2);
    const std::uint32_t h = hash_u32(army.id * 2654435761U + static_cast<std::uint32_t>(viewer) * 97U);
    const std::int32_t signed_off = static_cast<std::int32_t>(h % static_cast<std::uint32_t>(spread_pct * 2 + 1)) - spread_pct;
    return std::max(1, (exact * (100 + signed_off)) / 100);
}

void IntelligenceSystem::upsert_contact(
    NationIntelView& view,
    const military::Army& army,
    std::int32_t strength_est,
    std::int32_t confidence_pct,
    simulation::WorldTime now) noexcept {
    for (ObservedArmyContact& c : view.observed_contacts) {
        if (c.army_id_hint == army.id) {
            c.province_id = army.location_province;
            c.domain = army.domain;
            c.estimated_strength = strength_est;
            c.estimated_units = army.total_quantity();
            c.confidence_pct = confidence_pct;
            c.last_seen_time = now;
            c.moving_toward_us = (army.destination_province != world::kNoProvince &&
                                  world_ != nullptr &&
                                  army.destination_province < world_->provinces.size() &&
                                  world_->provinces[army.destination_province].nation_id == view.nation_id);
            return;
        }
    }
    if (view.observed_contacts.size() >= kMaxObservedContacts) {
        std::size_t oldest = 0;
        for (std::size_t i = 1; i < view.observed_contacts.size(); ++i) {
            if (view.observed_contacts[i].last_seen_time < view.observed_contacts[oldest].last_seen_time) {
                oldest = i;
            }
        }
        view.observed_contacts.erase(view.observed_contacts.begin() + static_cast<std::ptrdiff_t>(oldest));
    }
    ObservedArmyContact c;
    c.army_id_hint = army.id;
    c.owner_nation = army.owner_nation;
    c.province_id = army.location_province;
    c.domain = army.domain;
    c.estimated_strength = strength_est;
    c.estimated_units = army.total_quantity();
    c.confidence_pct = confidence_pct;
    c.last_seen_time = now;
    c.moving_toward_us = (army.destination_province != world::kNoProvince &&
                          world_ != nullptr &&
                          army.destination_province < world_->provinces.size() &&
                          world_->provinces[army.destination_province].nation_id == view.nation_id);
    view.observed_contacts.push_back(c);
}

void IntelligenceSystem::upsert_construction_report(
    NationIntelView& view,
    const ObservedConstructionReport& rep) noexcept {
    for (ObservedConstructionReport& r : view.observed_constructions) {
        if (r.province_id == rep.province_id) {
            r = rep;
            return;
        }
    }
    if (view.observed_constructions.size() >= kMaxObservedConstructions) {
        view.observed_constructions.erase(view.observed_constructions.begin());
    }
    view.observed_constructions.push_back(rep);
}

void IntelligenceSystem::upsert_intercepted_diplo(
    NationIntelView& view,
    const InterceptedDiplomaticReport& rep) noexcept {
    if (view.intercepted_diplo.size() >= kMaxInterceptedDiplo) {
        view.intercepted_diplo.erase(view.intercepted_diplo.begin());
    }
    view.intercepted_diplo.push_back(rep);
}

void IntelligenceSystem::upsert_military_prep_alert(
    NationIntelView& view,
    const MilitaryPrepAlert& alert) noexcept {
    for (MilitaryPrepAlert& a : view.prep_alerts) {
        if (a.army_id_hint == alert.army_id_hint) {
            a = alert;
            return;
        }
    }
    if (view.prep_alerts.size() >= kMaxMilitaryPrepAlerts) {
        view.prep_alerts.erase(view.prep_alerts.begin());
    }
    view.prep_alerts.push_back(alert);
}

void IntelligenceSystem::refresh_nation_intel(
    std::uint8_t nation_id,
    simulation::WorldTime now) noexcept {
    if (world_ == nullptr || mil_ == nullptr || diplo_ == nullptr || econ_ == nullptr) return;
    if (nation_id >= views_.size()) return;
    if (!world_->provinces.empty() && nation_id < world_->nations.size() &&
        world_->nations[nation_id].provinces.empty()) {
        NationIntelView& dead_view = views_[nation_id];
        dead_view.observed_contacts.clear();
        dead_view.observed_constructions.clear();
        dead_view.intercepted_diplo.clear();
        dead_view.prep_alerts.clear();
        return;
    }

    NationIntelView& view = views_[nation_id];
    const std::int64_t half_day = simulation::kSecondsPerDay / 2;
    const std::int64_t elapsed_sec = std::max<std::int64_t>(0, now - view.last_refresh_time);
    const std::int32_t decay = static_cast<std::int32_t>(elapsed_sec / half_day);
    if (decay > 0) {
        view.last_refresh_time += static_cast<std::int64_t>(decay) * half_day;
    }

    // 1. Decaimiento natural de contraespionaje y contactos/informes antiguos
    if (decay > 0) {
        view.counter_intel_bonus = std::max(0, view.counter_intel_bonus - decay * 2);
    }

    // 2. Determinar visibilidad provincial (propia, aliada, y frontera adyacente observable)
    const std::size_t p_count = world_->provinces.size();
    vis_conf_scratch_.assign(p_count, 0U);
    auto& vis_conf = vis_conf_scratch_;

    for (std::size_t pid = 0; pid < p_count; ++pid) {
        const world::Province& p = world_->provinces[pid];
        view.provinces[pid].observed_owner = p.nation_id;
        if (p.nation_id == nation_id) {
            vis_conf[pid] = 100U;
        } else if (diplo_->shares_vision(nation_id, p.nation_id)) {
            vis_conf[pid] = 95U;
        }
    }

    for (std::size_t pid = 0; pid < p_count; ++pid) {
        if (vis_conf[pid] < 95U) continue;
        for (const world::ProvinceNeighbor& nb : world_->provinces[pid].neighbors) {
            if (nb.province_id < p_count && vis_conf[nb.province_id] < 78U) {
                vis_conf[nb.province_id] = 78U; // Reconocimiento fronterizo directo
            }
        }
    }

    // Si hay unidades propias cerca de territorio enemigo, revelan parcialmente esa provincia y vecinas.
    for (const military::Army& a : mil_->armies()) {
        if (!a.is_alive() || a.owner_nation != nation_id) continue;
        if (a.location_province != world::kNoProvince && a.location_province < p_count) {
            if (vis_conf[a.location_province] < 92U) {
                vis_conf[a.location_province] = 92U;
            }
            for (const world::ProvinceNeighbor& nb : world_->provinces[a.location_province].neighbors) {
                if (nb.province_id < p_count && vis_conf[nb.province_id] < 72U) {
                    vis_conf[nb.province_id] = 72U;
                }
            }
        }
    }

    // 3. Actualizar provincias visibles y decaer provincias ocultas
    for (std::size_t pid = 0; pid < p_count; ++pid) {
        ProvinceIntel& pi = view.provinces[pid];
        if (vis_conf[pid] > 0) {
            pi.confidence_pct = static_cast<std::int32_t>(vis_conf[pid]);
            pi.level = (pi.confidence_pct >= 95) ? KnowledgeLevel::Exact : KnowledgeLevel::Observed;
            pi.estimated_strength = 0;
            pi.estimated_units = 0;
            pi.last_updated = now;
        } else if (decay > 0 && pi.confidence_pct > 0) {
            pi.confidence_pct = std::max(0, pi.confidence_pct - decay * 6);
            if (pi.confidence_pct == 0) {
                pi.level = KnowledgeLevel::Unknown;
                pi.estimated_strength = 0;
                pi.estimated_units = 0;
            } else if (pi.confidence_pct < 50) {
                pi.level = KnowledgeLevel::Estimated;
            }
        }
    }

    // 4. Decaer contactos, construcciones observadas, intercepciones y alertas militares antiguas
    if (decay > 0) {
        for (ObservedArmyContact& c : view.observed_contacts) {
            c.confidence_pct = std::max(0, c.confidence_pct - decay * 8);
        }
        view.observed_contacts.erase(
            std::remove_if(view.observed_contacts.begin(), view.observed_contacts.end(),
                           [](const ObservedArmyContact& c) { return c.confidence_pct <= 0; }),
            view.observed_contacts.end());

        for (ObservedConstructionReport& cr : view.observed_constructions) {
            cr.confidence_pct = std::max(0, cr.confidence_pct - decay * 5);
        }
        view.observed_constructions.erase(
            std::remove_if(view.observed_constructions.begin(), view.observed_constructions.end(),
                           [](const ObservedConstructionReport& cr) { return cr.confidence_pct <= 0; }),
            view.observed_constructions.end());

        for (InterceptedDiplomaticReport& dr : view.intercepted_diplo) {
            dr.confidence_pct = std::max(0, dr.confidence_pct - decay * 4);
        }
        view.intercepted_diplo.erase(
            std::remove_if(view.intercepted_diplo.begin(), view.intercepted_diplo.end(),
                           [](const InterceptedDiplomaticReport& dr) { return dr.confidence_pct <= 0; }),
            view.intercepted_diplo.end());

        for (MilitaryPrepAlert& ma : view.prep_alerts) {
            ma.confidence_pct = std::max(0, ma.confidence_pct - decay * 8);
        }
        view.prep_alerts.erase(
            std::remove_if(view.prep_alerts.begin(), view.prep_alerts.end(),
                           [](const MilitaryPrepAlert& ma) { return ma.confidence_pct <= 0; }),
            view.prep_alerts.end());
    }

    // 5. Observar ejércitos dentro de provincias visibles (jamás lee ejércitos ocultos en interior enemigo)
    std::array<std::int32_t, kMaxAINations> seen_strength = {};
    std::array<std::int32_t, kMaxAINations> seen_armies = {};
    std::array<std::int32_t, kMaxAINations> seen_navals = {};

    for (const military::Army& a : mil_->armies()) {
        if (!a.is_alive() || a.owner_nation >= views_.size()) continue;
        const std::uint16_t pid = a.location_province;
        const bool is_own_or_ally = (a.owner_nation == nation_id || diplo_->shares_vision(nation_id, a.owner_nation));
        const bool is_prov_visible = (pid != world::kNoProvince && pid < p_count && vis_conf[pid] > 0);
        const bool respect_fow = config_.respect_fog_of_war;

        if (!respect_fow || is_own_or_ally || is_prov_visible) {
            const std::int32_t conf = is_own_or_ally ? 100
                                    : (is_prov_visible ? static_cast<std::int32_t>(vis_conf[pid]) : 85);
            const std::int32_t fort_lvl =
                (fortress_conceal_fn_ != nullptr && !is_own_or_ally && respect_fow && pid < p_count)
                    ? fortress_conceal_fn_(fortress_conceal_ctx_, pid)
                    : 0;
            // Fortaleza nivel >= 2 oculta fuerzas estacionadas frente a vigilancia pasiva fronteriza (<95).
            if (fort_lvl >= 2 && conf < 95 && a.owner_nation != nation_id) {
                if (pid < p_count && view.provinces[pid].level != KnowledgeLevel::Exact) {
                    view.provinces[pid].level = KnowledgeLevel::Estimated;
                    view.provinces[pid].confidence_pct = std::min(view.provinces[pid].confidence_pct, 35);
                }
                continue;
            }
            const std::int32_t est = estimate_army_strength_noisy(a, nation_id, conf);
            if (pid != world::kNoProvince && pid < p_count) {
                view.provinces[pid].estimated_strength += est;
                view.provinces[pid].estimated_units += a.total_quantity();
            }
            seen_strength[a.owner_nation] += est;
            seen_armies[a.owner_nation] += 1;
            if (a.domain == military::UnitDomain::Naval) {
                seen_navals[a.owner_nation] += 1;
            }
            if (a.owner_nation != nation_id) {
                upsert_contact(view, a, est, conf, now);
            }
        }
    }

    // 6. Actualizar resumen estimado por nación
    for (std::size_t j = 0; j < views_.size(); ++j) {
        ForeignNationIntel& fi = view.nations[j];
        fi.nation_id = static_cast<std::uint8_t>(j);
        if (j == nation_id) {
            fi.level = KnowledgeLevel::Exact;
            fi.confidence_pct = 100;
            fi.estimated_total_strength = seen_strength[j];
            fi.estimated_army_count = seen_armies[j];
            fi.estimated_naval_count = seen_navals[j];
            fi.counter_intel_level = province_counter_intel_pct(world::kNoProvince, nation_id);
            if (const auto* ne = econ_->nation_economy(static_cast<std::uint8_t>(j))) {
                fi.estimated_money = ne->resources[static_cast<std::size_t>(economy::ResourceId::Money)].stock;
                fi.estimated_food = ne->resources[static_cast<std::size_t>(economy::ResourceId::Food)].stock;
                fi.estimated_economy_health = ne->any_shortage ? -40 : clamp_i32(static_cast<std::int32_t>(ne->balance), -100, 100);
            }
            fi.last_updated = now;
            continue;
        }

        if (diplo_->shares_vision(nation_id, static_cast<std::uint8_t>(j)) || !config_.respect_fog_of_war) {
            fi.level = KnowledgeLevel::Exact;
            fi.confidence_pct = 95;
            fi.estimated_total_strength = seen_strength[j];
            fi.estimated_army_count = seen_armies[j];
            fi.estimated_naval_count = seen_navals[j];
            if (const auto* ne = econ_->nation_economy(static_cast<std::uint8_t>(j))) {
                fi.estimated_money = ne->resources[static_cast<std::size_t>(economy::ResourceId::Money)].stock;
                fi.estimated_food = ne->resources[static_cast<std::size_t>(economy::ResourceId::Food)].stock;
                fi.estimated_economy_health = ne->any_shortage ? -35 : clamp_i32(static_cast<std::int32_t>(ne->balance), -100, 100);
            }
            fi.last_updated = now;
        } else {
            if (decay > 0 && fi.confidence_pct > 0) {
                fi.confidence_pct = std::max(0, fi.confidence_pct - decay * 4);
                if (fi.confidence_pct < 35) fi.level = KnowledgeLevel::Estimated;
                if (fi.confidence_pct == 0) fi.level = KnowledgeLevel::Unknown;
            }
            if (seen_strength[j] > 0) {
                fi.estimated_total_strength = std::max(fi.estimated_total_strength, seen_strength[j]);
                fi.estimated_army_count = std::max(fi.estimated_army_count, seen_armies[j]);
                fi.estimated_naval_count = std::max(fi.estimated_naval_count, seen_navals[j]);
                fi.confidence_pct = std::max(fi.confidence_pct, 55);
                if (fi.level == KnowledgeLevel::Unknown) fi.level = KnowledgeLevel::Estimated;
                fi.last_updated = now;
            }
            std::int32_t prep = 0;
            for (const ObservedArmyContact& c : view.observed_contacts) {
                if (c.owner_nation != j) continue;
                prep += 15;
                if (c.moving_toward_us) prep += 30;
            }
            for (const MilitaryPrepAlert& ma : view.prep_alerts) {
                if (ma.owner_nation != j) continue;
                prep += 15;
                if (ma.is_offensive_posture || ma.is_amphibious_prep) prep += 20;
            }
            if (diplo_->is_at_war(nation_id, static_cast<std::uint8_t>(j))) prep += 40;
            fi.war_prep_score = clamp_i32(prep, 0, 100);
        }
    }

    // 7. Inteligencia compartida unilateral (únicamente lo que el proveedor conoce realmente).
    for (std::size_t prov_id = 0; prov_id < views_.size(); ++prov_id) {
        if (prov_id == nation_id) continue;
        const auto provider = static_cast<std::uint8_t>(prov_id);
        if (!diplo_->shares_intel(nation_id, provider)) continue;
        const NationIntelView& pv = views_[prov_id];

        const std::size_t lim_p = std::min(p_count, pv.provinces.size());
        for (std::size_t pid = 0; pid < lim_p; ++pid) {
            const ProvinceIntel& src = pv.provinces[pid];
            if (src.level == KnowledgeLevel::Unknown || src.confidence_pct <= 0) continue;
            if (src.observed_owner != provider &&
                src.observed_owner != nation_id &&
                !diplo_->shares_vision(nation_id, src.observed_owner)) {
                if (src.confidence_pct >= 95) {
                    continue;
                }
                const std::int32_t fort_lvl =
                    (fortress_conceal_fn_ != nullptr && config_.respect_fog_of_war)
                        ? fortress_conceal_fn_(fortress_conceal_ctx_, static_cast<std::uint16_t>(pid))
                        : 0;
                if (fort_lvl >= 2 && src.confidence_pct < 85) {
                    continue;
                }
            }
            const std::int32_t relay_conf = std::max(1, src.confidence_pct - 5);
            ProvinceIntel& dst = view.provinces[pid];
            if (relay_conf > dst.confidence_pct) {
                dst.observed_owner = src.observed_owner;
                dst.level = (relay_conf >= 95) ? KnowledgeLevel::Exact
                          : (relay_conf >= 50) ? KnowledgeLevel::Observed
                          : KnowledgeLevel::Estimated;
                dst.estimated_strength = src.estimated_strength;
                dst.estimated_units = src.estimated_units;
                dst.confidence_pct = relay_conf;
                dst.last_updated = std::max(dst.last_updated, src.last_updated);
            }
        }

        for (std::size_t j = 0; j < views_.size(); ++j) {
            if (j == nation_id) continue;
            const ForeignNationIntel& src = pv.nations[j];
            if (src.level == KnowledgeLevel::Unknown || src.confidence_pct <= 0) continue;
            const std::int32_t relay_conf = std::max(1, src.confidence_pct - 5);
            ForeignNationIntel& dst = view.nations[j];
            if (relay_conf > dst.confidence_pct) {
                dst.nation_id = static_cast<std::uint8_t>(j);
                dst.level = (relay_conf >= 90) ? KnowledgeLevel::Exact
                          : (relay_conf >= 50) ? KnowledgeLevel::Observed
                          : KnowledgeLevel::Estimated;
                dst.estimated_total_strength = src.estimated_total_strength;
                dst.estimated_army_count = src.estimated_army_count;
                dst.estimated_naval_count = src.estimated_naval_count;
                dst.estimated_economy_health = src.estimated_economy_health;
                dst.estimated_money = src.estimated_money;
                dst.estimated_food = src.estimated_food;
                dst.war_prep_score = std::max(dst.war_prep_score, src.war_prep_score);
                dst.confidence_pct = relay_conf;
                dst.last_updated = std::max(dst.last_updated, src.last_updated);
            }
        }

        for (const ObservedArmyContact& sc : pv.observed_contacts) {
            if (sc.owner_nation == nation_id) continue;
            const std::int32_t relay_conf = std::max(1, sc.confidence_pct - 5);
            bool found = false;
            for (ObservedArmyContact& dc : view.observed_contacts) {
                if (dc.army_id_hint == sc.army_id_hint) {
                    found = true;
                    if (relay_conf > dc.confidence_pct) {
                        dc = sc;
                        dc.confidence_pct = relay_conf;
                    }
                    break;
                }
            }
            if (!found && view.observed_contacts.size() < kMaxObservedContacts) {
                ObservedArmyContact copy = sc;
                copy.confidence_pct = relay_conf;
                view.observed_contacts.push_back(copy);
            }
        }
    }
}

void IntelligenceSystem::refresh_all_intel(simulation::WorldTime now) noexcept {
    for (std::size_t i = 0; i < views_.size(); ++i) {
        refresh_nation_intel(static_cast<std::uint8_t>(i), now);
    }
}

core::Error IntelligenceSystem::launch_espionage_op(
    std::uint8_t actor_nation,
    std::uint8_t target_nation,
    std::uint16_t target_province,
    EspionageOpType type,
    std::uint32_t* out_op_id) noexcept {
    if (world_ == nullptr || sim_ == nullptr || econ_ == nullptr) {
        return core::Error::make(core::ErrorCode::InvalidState, "Inteligencia no inicializada");
    }
    if (actor_nation >= views_.size()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Nación actora inválida");
    }
    if (type != EspionageOpType::CounterIntel &&
        (target_nation >= views_.size() || target_nation == actor_nation)) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Nación objetivo inválida");
    }
    if (active_ops_count(actor_nation) >= static_cast<std::uint32_t>(config_.max_espionage_ops_active_per_nation)) {
        return core::Error::make(core::ErrorCode::InvalidState, "Límite de operaciones activas alcanzado");
    }

    const EspionageOpConfig& cfg = config_.espionage[static_cast<std::size_t>(type)];
    std::array<std::int64_t, economy::kResourceCount> cost = {};
    cost[static_cast<std::size_t>(economy::ResourceId::Money)] = cfg.money_cost;
    if (!econ_->can_afford(actor_nation, cost)) {
        return core::Error::make(core::ErrorCode::InvalidState, "Fondos insuficientes para operación");
    }
    if (!econ_->spend_resources(actor_nation, cost, sim_->current_time(),
                                simulation::kInvalidEventId, economy::TransactionKind::Expense)) {
        return core::Error::make(core::ErrorCode::InvalidState, "No se pudo descontar coste");
    }

    ActiveEspionageOp op;
    op.op_id = next_op_id_++;
    op.actor_nation = actor_nation;
    op.target_nation = (type == EspionageOpType::CounterIntel) ? actor_nation : target_nation;
    op.target_province = target_province;
    op.type = type;
    op.start_time = sim_->current_time();
    op.completion_time = op.start_time + cfg.duration_seconds;
    op.active = true;
    op.event_id = sim_->schedule_in(
        cfg.duration_seconds,
        kAIEspionageCompleteEvent,
        kAISubsystemId,
        10,
        static_cast<std::uint64_t>(op.op_id),
        static_cast<std::int64_t>(actor_nation),
        "Operación de inteligencia");
    if (op.event_id == simulation::kInvalidEventId) {
        return core::Error::make(core::ErrorCode::InvalidState, "No se pudo programar evento");
    }

    active_ops_.push_back(op);
    ++ops_launched_;
    if (out_op_id) *out_op_id = op.op_id;
    return core::Error::ok();
}

void IntelligenceSystem::handle_espionage_event(
    const simulation::SimulationEvent& ev,
    simulation::WorldTime now) noexcept {
    const std::uint32_t op_id = static_cast<std::uint32_t>(ev.payload_a);
    ActiveEspionageOp found;
    bool ok = false;
    for (ActiveEspionageOp& op : active_ops_) {
        if (op.active && op.op_id == op_id) {
            op.active = false;
            found = op;
            ok = true;
            break;
        }
    }
    active_ops_.erase(
        std::remove_if(active_ops_.begin(), active_ops_.end(),
                       [](const ActiveEspionageOp& o) { return !o.active; }),
        active_ops_.end());
    if (!ok || world_ == nullptr || econ_ == nullptr || mil_ == nullptr || diplo_ == nullptr) return;

    const EspionageOpConfig& cfg = config_.espionage[static_cast<std::size_t>(found.type)];
    const std::int32_t target_ci = province_counter_intel_pct(found.target_province, found.target_nation);
    const std::int32_t success_chance = clamp_i32(cfg.base_success_pct - target_ci / 2, 10, 95);
    const std::int32_t detect_chance = clamp_i32(cfg.base_detection_pct + target_ci / 2, 5, 95);

    const std::uint32_t roll_s = hash_u32(found.op_id * 1103515245U + static_cast<std::uint32_t>(now)) % 100U;
    const std::uint32_t roll_d = hash_u32(found.op_id * 2246822519U + 13U) % 100U;
    const bool succeeded = (static_cast<std::int32_t>(roll_s) < success_chance);
    const bool detected = (found.type != EspionageOpType::CounterIntel) &&
                          (static_cast<std::int32_t>(roll_d) < detect_chance);

    if (succeeded) ++ops_succeeded_;
    if (detected) ++ops_detected_;

    NationIntelView& actor_view = views_[found.actor_nation];
    if (succeeded) {
        if (found.type == EspionageOpType::CounterIntel) {
            actor_view.counter_intel_bonus = clamp_i32(actor_view.counter_intel_bonus + 20, 0, 60);
        } else if (found.type == EspionageOpType::MilitaryRecon) {
            if (found.target_province < world_->provinces.size()) {
                inject_recon_report(found.actor_nation, found.target_province, 92);
            } else {
                for (const world::Province& p : world_->provinces) {
                    if (p.nation_id == found.target_nation) {
                        inject_recon_report(found.actor_nation, p.id, 84);
                    }
                }
            }
            std::int32_t tot_str = 0;
            std::int32_t tot_arm = 0;
            for (const military::Army& a : mil_->armies()) {
                if (!a.is_alive() || a.owner_nation != found.target_nation) continue;
                tot_str += estimate_army_strength_noisy(a, found.actor_nation, 88);
                ++tot_arm;
            }
            ForeignNationIntel& fi = actor_view.nations[found.target_nation];
            fi.estimated_total_strength = tot_str;
            fi.estimated_army_count = tot_arm;
            fi.confidence_pct = 86;
            fi.level = KnowledgeLevel::Observed;
            fi.last_updated = now;
        } else if (found.type == EspionageOpType::EconomicIntel) {
            if (const auto* ne = econ_->nation_economy(found.target_nation)) {
                ForeignNationIntel& fi = actor_view.nations[found.target_nation];
                fi.estimated_money = ne->resources[static_cast<std::size_t>(economy::ResourceId::Money)].stock;
                fi.estimated_food = ne->resources[static_cast<std::size_t>(economy::ResourceId::Food)].stock;
                fi.estimated_economy_health = ne->any_shortage ? -45 : clamp_i32(static_cast<std::int32_t>(ne->balance), -100, 100);
                fi.confidence_pct = std::max(fi.confidence_pct, 88);
                fi.level = KnowledgeLevel::Observed;
                fi.last_updated = now;
            }
        } else if (found.type == EspionageOpType::Sabotage) {
            std::uint16_t pid = found.target_province;
            if (pid == world::kNoProvince) {
                for (const world::Province& p : world_->provinces) {
                    if (p.nation_id == found.target_nation) {
                        pid = p.id;
                        break;
                    }
                }
            }
            if (pid < world_->provinces.size()) {
                apply_persistent_sabotage(found.actor_nation, found.target_nation, pid, false, 70, now);
            }
        }
    }

    if (detected) {
        diplo_->adjust_opinion_and_trust(found.actor_nation, found.target_nation, -15, -18);
        diplo_->adjust_global_popularity(found.actor_nation, -5);
    }

    record_event(now, found.actor_nation, found.target_nation, found.type, succeeded, detected,
                 "%s (%s -> %s): %s%s",
                 espionage_op_es(found.type),
                 world_->nations[found.actor_nation].name.c_str(),
                 world_->nations[found.target_nation].name.c_str(),
                 succeeded ? "éxito" : "fallida",
                 detected ? " [DETECTADA]" : "");
}

// ============================================================================
// Red persistente de agentes (Prompt 16)
// ============================================================================

core::Error IntelligenceSystem::recruit_agent(
    std::uint8_t owner_nation,
    std::uint32_t* out_agent_id) noexcept {
    if (world_ == nullptr || sim_ == nullptr || econ_ == nullptr) {
        return core::Error::make(core::ErrorCode::InvalidState, "Inteligencia no inicializada");
    }
    if (owner_nation >= views_.size()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Nación inválida para reclutar agente");
    }
    std::int32_t owned_count = 0;
    for (const SpyAgent& ag : agents_) {
        if (ag.owner_nation == owner_nation) ++owned_count;
    }
    if (owned_count >= config_.max_agents_per_nation) {
        return core::Error::make(core::ErrorCode::BudgetExceeded, "Límite máximo de agentes de red alcanzado");
    }

    std::array<std::int64_t, economy::kResourceCount> cost = {};
    cost[static_cast<std::size_t>(economy::ResourceId::Money)] = config_.agent_recruit_cost_money;
    if (!econ_->can_afford(owner_nation, cost)) {
        return core::Error::make(core::ErrorCode::InvalidState, "Fondos insuficientes para reclutar agente");
    }
    if (!econ_->spend_resources(owner_nation, cost, sim_->current_time(),
                                simulation::kInvalidEventId, economy::TransactionKind::Expense)) {
        return core::Error::make(core::ErrorCode::InvalidState, "No se pudo abonar reclutamiento de agente");
    }

    SpyAgent ag;
    ag.agent_id = next_agent_id_++;
    ag.owner_nation = owner_nation;
    ag.state = AgentState::Withdrawn;
    ag.daily_upkeep_money = config_.agent_missions[0].daily_upkeep_money;
    ag.efficiency_pct = config_.agent_missions[0].base_efficiency_pct;
    ag.detection_risk_pct = config_.agent_missions[0].base_detection_risk_pct;
    ag.capture_chance_pct = config_.agent_missions[0].base_capture_chance_pct;
    ag.operation_duration_seconds = config_.agent_missions[0].operation_seconds;

    const char* cname = kAgentCodenames[(ag.agent_id - 1U) % 12U];
    std::snprintf(ag.codename, sizeof(ag.codename), "%s-%u", cname, static_cast<unsigned>(ag.agent_id));
    std::snprintf(ag.last_report, sizeof(ag.last_report), "En reserva, listo para asignación.");

    agents_.push_back(ag);
    ++agents_recruited_;
    if (out_agent_id != nullptr) *out_agent_id = ag.agent_id;

    record_event(sim_->current_time(), owner_nation, owner_nation, EspionageOpType::CounterIntel,
                 true, false, "Agente %s reclutado en la red nacional.", ag.codename);
    return core::Error::ok();
}

void IntelligenceSystem::schedule_agent_event(
    SpyAgent& agent,
    std::int64_t delay_seconds,
    const char* label) noexcept {
    if (sim_ == nullptr) return;
    const std::int64_t delay = std::max<std::int64_t>(60, delay_seconds);
    agent.event_token = next_agent_token_++;
    agent.next_tick_time = sim_->current_time() + delay;
    agent.active_event_id = sim_->schedule_in(
        delay,
        kAIAgentTickEvent,
        kAISubsystemId,
        12,
        static_cast<std::uint64_t>(agent.agent_id),
        agent.event_token,
        label);
}

void IntelligenceSystem::schedule_next_sabotage_tick(simulation::WorldTime from_time) noexcept {
    if (sim_ == nullptr) return;
    (void)from_time;
    daily_tick_event_id_ = sim_->schedule_in(
        simulation::kSecondsPerDay,
        kAISabotageTickEvent,
        kAISubsystemId,
        15,
        0ULL,
        0LL,
        "Mantenimiento red y sabotajes");
}

bool IntelligenceSystem::is_target_capital(
    std::uint8_t target_nation,
    std::uint16_t province_id) const noexcept {
    if (world_ == nullptr || province_id >= world_->provinces.size() || target_nation >= world_->nations.size()) {
        return false;
    }
    if (capital_query_fn_ != nullptr) {
        return capital_query_fn_(capital_query_ctx_, target_nation) == province_id;
    }
    return world_->nations[target_nation].anchor_province_id == province_id;
}

core::Error IntelligenceSystem::assign_agent(
    std::uint32_t agent_id,
    std::uint8_t target_nation,
    std::uint16_t target_province,
    AgentTargetKind target_kind,
    AgentMissionType mission) noexcept {
    if (world_ == nullptr || sim_ == nullptr) {
        return core::Error::make(core::ErrorCode::InvalidState, "Inteligencia no inicializada");
    }
    SpyAgent* agent = find_agent_mut(agent_id);
    if (agent == nullptr) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Agente no encontrado");
    }
    if (agent->state == AgentState::Captured || agent->state == AgentState::Recovering) {
        return core::Error::make(core::ErrorCode::InvalidState, "El agente está capturado o en extracción");
    }
    if (target_nation >= views_.size()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Nación objetivo inválida");
    }
    if (mission == AgentMissionType::CounterEspionage) {
        if (target_nation != agent->owner_nation) {
            return core::Error::make(core::ErrorCode::InvalidArgument, "El contraespionaje se asigna en territorio propio");
        }
    } else if (target_nation == agent->owner_nation) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "No puede espiar ni sabotear su propia nación");
    }

    std::uint16_t resolved_pid = target_province;
    if (target_kind == AgentTargetKind::Capital && resolved_pid == world::kNoProvince) {
        resolved_pid = (capital_query_fn_ != nullptr)
                         ? capital_query_fn_(capital_query_ctx_, target_nation)
                         : world_->nations[target_nation].anchor_province_id;
    }
    if (resolved_pid == world::kNoProvince || resolved_pid >= world_->provinces.size()) {
        for (const world::Province& p : world_->provinces) {
            if (p.nation_id == target_nation) {
                resolved_pid = p.id;
                break;
            }
        }
    }
    if (resolved_pid >= world_->provinces.size() || world_->provinces[resolved_pid].nation_id != target_nation) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "La provincia objetivo no pertenece a la nación indicada");
    }

    const AgentMissionConfig& mcfg = config_.agent_missions[static_cast<std::size_t>(mission)];
    agent->target_nation = target_nation;
    agent->target_province = resolved_pid;
    agent->target_kind = target_kind;
    agent->mission = mission;
    agent->state = AgentState::Deploying;
    agent->daily_upkeep_money = mcfg.daily_upkeep_money;
    // Conserva experiencia ganada (+/- bonus leve sobre base de misión)
    const std::int32_t exp_bonus = std::min(18, static_cast<std::int32_t>(agent->successful_actions) * 3);
    agent->efficiency_pct = clamp_i32(mcfg.base_efficiency_pct + exp_bonus, 15, 98);
    agent->detection_risk_pct = clamp_i32(
        mcfg.base_detection_risk_pct + (target_kind == AgentTargetKind::Capital ? 6 : 0), 2, 95);
    agent->capture_chance_pct = mcfg.base_capture_chance_pct;
    agent->operation_duration_seconds = mcfg.operation_seconds;
    agent->assigned_time = sim_->current_time();

    std::snprintf(agent->last_report, sizeof(agent->last_report),
                  "Desplegando en %s (%s).",
                  world_->provinces[resolved_pid].name.c_str(),
                  agent_mission_es(mission));
    schedule_agent_event(*agent, agent->operation_duration_seconds, "Ciclo de agente");
    return core::Error::ok();
}

core::Error IntelligenceSystem::withdraw_agent(std::uint32_t agent_id) noexcept {
    SpyAgent* agent = find_agent_mut(agent_id);
    if (agent == nullptr) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Agente no encontrado");
    }
    if (agent->state == AgentState::Captured || agent->state == AgentState::Recovering) {
        return core::Error::make(core::ErrorCode::InvalidState, "No puede retirar un agente capturado sin rescate");
    }
    agent->state = AgentState::Withdrawn;
    agent->event_token = next_agent_token_++;
    agent->active_event_id = simulation::kInvalidEventId;
    agent->target_nation = world::kNoNation;
    agent->target_province = world::kNoProvince;
    agent->next_tick_time = 0;
    std::snprintf(agent->last_report, sizeof(agent->last_report), "Retirado a reserva.");
    return core::Error::ok();
}

core::Error IntelligenceSystem::transfer_agent(
    std::uint32_t agent_id,
    std::uint8_t target_nation,
    std::uint16_t target_province,
    AgentTargetKind target_kind,
    AgentMissionType mission) noexcept {
    SpyAgent* agent = find_agent_mut(agent_id);
    if (agent == nullptr) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Agente no encontrado");
    }
    if (agent->state == AgentState::Captured || agent->state == AgentState::Recovering) {
        return core::Error::make(core::ErrorCode::InvalidState, "Agente capturado; recupérelo primero");
    }
    const core::Error err = assign_agent(agent_id, target_nation, target_province, target_kind, mission);
    if (!err.is_ok()) return err;
    agent->state = AgentState::Reassigning;
    schedule_agent_event(*agent, config_.agent_transfer_seconds, "Traslado de agente");
    std::snprintf(agent->last_report, sizeof(agent->last_report),
                  "En traslado hacia %s.",
                  (agent->target_province < world_->provinces.size())
                      ? world_->provinces[agent->target_province].name.c_str()
                      : "objetivo");
    return core::Error::ok();
}

core::Error IntelligenceSystem::recover_agent(std::uint32_t agent_id) noexcept {
    if (sim_ == nullptr || econ_ == nullptr || world_ == nullptr) {
        return core::Error::make(core::ErrorCode::InvalidState, "Inteligencia no inicializada");
    }
    SpyAgent* agent = find_agent_mut(agent_id);
    if (agent == nullptr) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Agente no encontrado");
    }
    if (agent->state != AgentState::Captured) {
        return core::Error::make(core::ErrorCode::InvalidState, "El agente no se encuentra capturado");
    }
    std::array<std::int64_t, economy::kResourceCount> cost = {};
    cost[static_cast<std::size_t>(economy::ResourceId::Money)] = config_.agent_recovery_cost_money;
    if (!econ_->can_afford(agent->owner_nation, cost)) {
        return core::Error::make(core::ErrorCode::InvalidState, "Fondos insuficientes para extracción");
    }
    if (!econ_->spend_resources(agent->owner_nation, cost, sim_->current_time(),
                                simulation::kInvalidEventId, economy::TransactionKind::Expense)) {
        return core::Error::make(core::ErrorCode::InvalidState, "Error al descontar rescate");
    }
    agent->state = AgentState::Recovering;
    agent->recovery_until = sim_->current_time() + config_.agent_recovery_seconds;
    std::snprintf(agent->last_report, sizeof(agent->last_report), "Operación de extracción en curso.");
    schedule_agent_event(*agent, config_.agent_recovery_seconds, "Extracción de agente");
    return core::Error::ok();
}

bool IntelligenceSystem::apply_persistent_sabotage(
    std::uint8_t actor_nation,
    std::uint8_t target_nation,
    std::uint16_t province_id,
    bool is_military,
    std::int32_t efficiency_pct,
    simulation::WorldTime now) noexcept {
    if (world_ == nullptr || econ_ == nullptr || province_id >= world_->provinces.size()) return false;

    // Limitar acumulación para evitar destrucción instantánea o parálisis infinita por spam de sabotajes.
    std::int32_t same_kind_active = 0;
    for (const ActiveSabotageEffect& s : sabotage_effects_) {
        if (s.province_id == province_id && s.is_military == is_military && s.expires_time > now) {
            ++same_kind_active;
        }
    }
    if (same_kind_active >= 2) {
        return false;
    }

    ActiveSabotageEffect eff;
    eff.sabotage_id = next_sabotage_id_++;
    eff.actor_nation = actor_nation;
    eff.target_nation = target_nation;
    eff.province_id = province_id;
    eff.is_military = is_military;
    eff.applied_time = now;
    eff.expires_time = now + config_.sabotage_duration_seconds;

    if (targeted_sabotage_fn_ != nullptr) {
        eff.building_damaged = targeted_sabotage_fn_(
            targeted_sabotage_ctx_, province_id, actor_nation, target_nation, is_military, now);
    } else if (!is_military && sabotage_bld_fn_ != nullptr) {
        eff.building_damaged = sabotage_bld_fn_(
            sabotage_bld_ctx_, province_id, actor_nation, target_nation, now);
    }

    if (!is_military) {
        // Sabotaje económico: reduce productividad provincial con límite documentado y piso de 55%.
        const std::int32_t desired_pen = clamp_i32(10 + efficiency_pct / 12, 10, 18);
        if (const auto* pe = econ_->province_economy(province_id)) {
            const std::int32_t next_mod = std::max(55, pe->modifier_pct - desired_pen);
            eff.production_penalty_pct = std::max(0, pe->modifier_pct - next_mod);
            if (eff.production_penalty_pct > 0) {
                econ_->set_province_modifier_pct(province_id, next_mod);
            }
        }
        std::snprintf(eff.summary, sizeof(eff.summary),
                      "Sabotaje económico (-%d%% prod.%s)",
                      eff.production_penalty_pct,
                      eff.building_damaged ? ", edificio dañado" : "");
    } else {
        // Sabotaje militar: reduce moderadamente moral provincial y desorganiza guarnición/reclutamiento.
        eff.morale_penalty = 5;
        eff.recruit_delay_pct = clamp_i32(15 + efficiency_pct / 10, 15, 25);
        if (morale_sabotage_fn_ != nullptr) {
            if (!morale_sabotage_fn_(morale_sabotage_ctx_, province_id, -eff.morale_penalty)) {
                eff.morale_penalty = 0;
            }
        }
        std::snprintf(eff.summary, sizeof(eff.summary),
                      "Sabotaje militar (-%d moral, +%d%% demora%s)",
                      eff.morale_penalty,
                      eff.recruit_delay_pct,
                      eff.building_damaged ? ", inst. dañada" : "");
    }

    sabotage_effects_.push_back(eff);
    ++sabotages_applied_;
    return true;
}

void IntelligenceSystem::execute_agent_mission_cycle(
    SpyAgent& agent,
    simulation::WorldTime now) noexcept {
    if (world_ == nullptr || econ_ == nullptr || mil_ == nullptr || diplo_ == nullptr) return;
    if (agent.target_nation >= views_.size() || agent.target_province >= world_->provinces.size()) return;

    ++agent.cycles_completed;
    NationIntelView& actor_view = views_[agent.owner_nation];
    const std::int32_t target_ci = (agent.mission == AgentMissionType::CounterEspionage)
                                       ? 0
                                       : province_counter_intel_pct(agent.target_province, agent.target_nation);

    const std::int32_t success_chance = clamp_i32(agent.efficiency_pct - target_ci / 2, 12, 95);
    const std::int32_t detect_chance = (agent.mission == AgentMissionType::CounterEspionage)
                                           ? 0
                                           : clamp_i32(agent.detection_risk_pct + target_ci / 2, 3, 92);

    const std::uint32_t r_succ = hash_u32(agent.agent_id * 1103515245U + agent.cycles_completed * 7919U + static_cast<std::uint32_t>(now)) % 100U;
    const std::uint32_t r_det  = hash_u32(agent.agent_id * 2246822519U + agent.cycles_completed * 3571U + 29U) % 100U;
    const std::uint32_t r_cap  = hash_u32(agent.agent_id * 3266489917U + agent.cycles_completed * 997U + 71U) % 100U;

    const bool succeeded = (static_cast<std::int32_t>(r_succ) < success_chance);
    const bool detected  = (detect_chance > 0) && (static_cast<std::int32_t>(r_det) < detect_chance);

    bool captured = false;
    if (detected) {
        ++agent.times_detected;
        const std::int32_t cap_chance = clamp_i32(agent.capture_chance_pct + target_ci / 3, 5, 90);
        if (static_cast<std::int32_t>(r_cap) < cap_chance) {
            captured = true;
            agent.state = AgentState::Captured;
            agent.active_event_id = simulation::kInvalidEventId;
            agent.next_tick_time = 0;
            ++agents_captured_;
            std::snprintf(agent.last_report, sizeof(agent.last_report),
                          "CAPTURADO en %s durante %s.",
                          world_->provinces[agent.target_province].name.c_str(),
                          agent_mission_es(agent.mission));
        }
        diplo_->adjust_opinion_and_trust(agent.owner_nation, agent.target_nation, -10, -12);
        diplo_->adjust_global_popularity(agent.owner_nation, -3);
    }

    if (succeeded && !captured) {
        ++agent.successful_actions;
        agent.efficiency_pct = clamp_i32(agent.efficiency_pct + 2, 15, 98);

        switch (agent.mission) {
            case AgentMissionType::ContinuousRecon: {
                const std::int32_t conf = clamp_i32(72 + agent.efficiency_pct / 4, 72, 97);
                inject_recon_report(agent.owner_nation, agent.target_province, conf);
                std::snprintf(agent.last_report, sizeof(agent.last_report),
                              "Reconocimiento continuo de %s (conf. %d%%).",
                              world_->provinces[agent.target_province].name.c_str(), conf);
                break;
            }
            case AgentMissionType::EconomicIntel: {
                if (const auto* ne = econ_->nation_economy(agent.target_nation)) {
                    ForeignNationIntel& fi = actor_view.nations[agent.target_nation];
                    fi.estimated_money = ne->resources[static_cast<std::size_t>(economy::ResourceId::Money)].stock;
                    fi.estimated_food = ne->resources[static_cast<std::size_t>(economy::ResourceId::Food)].stock;
                    fi.estimated_economy_health = ne->any_shortage ? -45 : clamp_i32(static_cast<std::int32_t>(ne->balance), -100, 100);
                    fi.confidence_pct = std::max(fi.confidence_pct, clamp_i32(agent.efficiency_pct + 12, 65, 96));
                    if (fi.level < KnowledgeLevel::Observed) fi.level = KnowledgeLevel::Observed;
                    fi.last_updated = now;
                }
                std::snprintf(agent.last_report, sizeof(agent.last_report),
                              "Inteligencia económica actualizada sobre %s.",
                              world_->nations[agent.target_nation].name.c_str());
                break;
            }
            case AgentMissionType::CounterEspionage: {
                actor_view.counter_intel_bonus = clamp_i32(actor_view.counter_intel_bonus + 10, 0, 60);
                std::snprintf(agent.last_report, sizeof(agent.last_report),
                              "Vigilancia de contraespionaje activa (+%d%% defensa).",
                              actor_view.counter_intel_bonus);
                break;
            }
            case AgentMissionType::EconomicSabotage: {
                const bool applied = apply_persistent_sabotage(
                    agent.owner_nation, agent.target_nation, agent.target_province, false, agent.efficiency_pct, now);
                std::snprintf(agent.last_report, sizeof(agent.last_report),
                              applied ? "Sabotaje económico ejecutado en %s."
                                      : "Sabotaje económico mitigado por saturación en %s.",
                              world_->provinces[agent.target_province].name.c_str());
                break;
            }
            case AgentMissionType::MilitarySabotage: {
                const bool applied = apply_persistent_sabotage(
                    agent.owner_nation, agent.target_nation, agent.target_province, true, agent.efficiency_pct, now);
                std::snprintf(agent.last_report, sizeof(agent.last_report),
                              applied ? "Sabotaje militar ejecutado en %s."
                                      : "Sabotaje militar bloqueado en %s.",
                              world_->provinces[agent.target_province].name.c_str());
                break;
            }
            case AgentMissionType::ConstructionWatch: {
                ObservedConstructionReport rep;
                rep.province_id = agent.target_province;
                rep.owner_nation = agent.target_nation;
                rep.confidence_pct = clamp_i32(agent.efficiency_pct + 15, 65, 96);
                rep.observed_time = now;
                if (construction_query_fn_ != nullptr) {
                    construction_query_fn_(
                        construction_query_ctx_,
                        agent.target_province,
                        rep.active_building_type,
                        rep.target_level,
                        rep.progress_pct,
                        rep.queue_count);
                }
                upsert_construction_report(actor_view, rep);
                std::snprintf(agent.last_report, sizeof(agent.last_report),
                              "Obras en %s: tipo %d (nv %d, %d%%) cola:%d.",
                              world_->provinces[agent.target_province].name.c_str(),
                              rep.active_building_type, rep.target_level, rep.progress_pct, rep.queue_count);
                break;
            }
            case AgentMissionType::DiplomaticIntercept: {
                // Condición obligatoria: estar en capital enemiga o objetivo estratégico con tráfico diplomático real.
                const bool valid_node = (agent.target_kind == AgentTargetKind::Capital) ||
                                        is_target_capital(agent.target_nation, agent.target_province) ||
                                        (agent.target_kind == AgentTargetKind::StrategicTarget && agent.efficiency_pct >= 60);
                bool has_traffic = false;
                std::uint8_t partner = world::kNoNation;
                DiplomaticState st = DiplomaticState::Neutral;
                bool treaty_or_prop = false;
                const std::size_t nc = std::min(world_->nations.size(), kMaxAINations);
                for (std::size_t n = 0; n < nc; ++n) {
                    if (n == agent.target_nation) continue;
                    const auto& rel = diplo_->relation(agent.target_nation, static_cast<std::uint8_t>(n));
                    const auto treaties = diplo_->active_treaties_between(agent.target_nation, static_cast<std::uint8_t>(n));
                    if (rel.state != DiplomaticState::Neutral || !treaties.empty()) {
                        has_traffic = true;
                        partner = static_cast<std::uint8_t>(n);
                        st = rel.state;
                        treaty_or_prop = !treaties.empty();
                        break;
                    }
                }
                if (!has_traffic) {
                    for (const DiplomaticProposal& pr : diplo_->proposals()) {
                        if (pr.active && (pr.from_nation == agent.target_nation || pr.to_nation == agent.target_nation)) {
                            has_traffic = true;
                            partner = (pr.from_nation == agent.target_nation) ? pr.to_nation : pr.from_nation;
                            st = diplo_->relation(agent.target_nation, partner).state;
                            treaty_or_prop = true;
                            break;
                        }
                    }
                }

                if (valid_node && has_traffic && partner < world_->nations.size()) {
                    InterceptedDiplomaticReport dr;
                    dr.intercept_id = next_intercept_id_++;
                    dr.observed_nation_a = agent.target_nation;
                    dr.observed_nation_b = partner;
                    dr.observed_state = st;
                    dr.has_pending_or_active_treaty = treaty_or_prop;
                    dr.is_hostile_prep = (st == DiplomaticState::War) ||
                                         (diplo_->relation(agent.target_nation, partner).opinion <= -40);
                    dr.confidence_pct = clamp_i32(agent.efficiency_pct + 10, 60, 95);
                    dr.intercepted_time = now;
                    std::snprintf(dr.summary, sizeof(dr.summary),
                                  "Despacho interceptado: %s <-> %s [%s]%s",
                                  world_->nations[agent.target_nation].name.c_str(),
                                  world_->nations[partner].name.c_str(),
                                  diplomatic_state_es(st),
                                  treaty_or_prop ? " (tratado/propuesta)" : "");
                    upsert_intercepted_diplo(actor_view, dr);
                    ++diplo_intercepts_;
                    std::snprintf(agent.last_report, sizeof(agent.last_report), "%s", dr.summary);
                } else {
                    std::snprintf(agent.last_report, sizeof(agent.last_report),
                                  "Sin enlace diplomático interceptable en %s.",
                                  world_->provinces[agent.target_province].name.c_str());
                }
                break;
            }
            case AgentMissionType::MilitaryMovementWatch: {
                std::int32_t detected_armies = 0;
                const world::Province& tp = world_->provinces[agent.target_province];
                for (const military::Army& a : mil_->armies()) {
                    if (!a.is_alive() || a.owner_nation == agent.owner_nation) continue;
                    bool in_watch_zone = (a.location_province == agent.target_province) ||
                                         (a.destination_province == agent.target_province);
                    if (!in_watch_zone) {
                        for (const world::ProvinceNeighbor& nb : tp.neighbors) {
                            if (a.location_province == nb.province_id) {
                                in_watch_zone = true;
                                break;
                            }
                        }
                    }
                    if (!in_watch_zone) continue;

                    const std::int32_t conf = clamp_i32(agent.efficiency_pct + 12, 65, 96);
                    const std::int32_t est = estimate_army_strength_noisy(a, agent.owner_nation, conf);
                    upsert_contact(actor_view, a, est, conf, now);

                    MilitaryPrepAlert ma;
                    ma.army_id_hint = a.id;
                    ma.owner_nation = a.owner_nation;
                    ma.origin_province = a.location_province;
                    ma.destination_province = a.destination_province;
                    ma.domain = a.domain;
                    ma.estimated_strength = est;
                    ma.is_offensive_posture = (a.posture == military::CombatPosture::Offensive) || a.attack_move;
                    ma.is_amphibious_prep = (a.amphibious_state != military::AmphibiousState::None);
                    ma.confidence_pct = conf;
                    ma.detected_time = now;
                    upsert_military_prep_alert(actor_view, ma);
                    ++detected_armies;
                }
                std::snprintf(agent.last_report, sizeof(agent.last_report),
                              "Vigilancia militar en %s: %d fuerzas/movimientos detectados.",
                              tp.name.c_str(), detected_armies);
                break;
            }
            case AgentMissionType::StrategicIntelTheft: {
                // Robo de información estratégica: revela estado global real del objetivo sin vulnerar Fog of War para terceros.
                std::int32_t tot_str = 0;
                std::int32_t tot_arm = 0;
                std::int32_t tot_nav = 0;
                for (const military::Army& a : mil_->armies()) {
                    if (!a.is_alive() || a.owner_nation != agent.target_nation) continue;
                    tot_str += estimate_army_strength_noisy(a, agent.owner_nation, 95);
                    ++tot_arm;
                    if (a.domain == military::UnitDomain::Naval) ++tot_nav;
                }
                ForeignNationIntel& fi = actor_view.nations[agent.target_nation];
                fi.estimated_total_strength = tot_str;
                fi.estimated_army_count = tot_arm;
                fi.estimated_naval_count = tot_nav;
                if (const auto* ne = econ_->nation_economy(agent.target_nation)) {
                    fi.estimated_money = ne->resources[static_cast<std::size_t>(economy::ResourceId::Money)].stock;
                    fi.estimated_food = ne->resources[static_cast<std::size_t>(economy::ResourceId::Food)].stock;
                    fi.estimated_economy_health = ne->any_shortage ? -45 : clamp_i32(static_cast<std::int32_t>(ne->balance), -100, 100);
                }
                fi.confidence_pct = 94;
                fi.level = KnowledgeLevel::Observed;
                fi.last_updated = now;
                inject_recon_report(agent.owner_nation, agent.target_province, 95);
                ++strategic_thefts_;
                std::snprintf(agent.last_report, sizeof(agent.last_report),
                              "Robo estratégico en %s: %d ejércitos (FZ:%d).",
                              world_->nations[agent.target_nation].name.c_str(), tot_arm, tot_str);
                break;
            }
        }
    } else if (!captured) {
        std::snprintf(agent.last_report, sizeof(agent.last_report),
                      "Operación frustrada por seguridad local en %s.",
                      world_->provinces[agent.target_province].name.c_str());
    }

    EspionageOpType log_type = EspionageOpType::MilitaryRecon;
    if (agent.mission == AgentMissionType::EconomicIntel) log_type = EspionageOpType::EconomicIntel;
    else if (agent.mission == AgentMissionType::CounterEspionage) log_type = EspionageOpType::CounterIntel;
    else if (agent.mission == AgentMissionType::EconomicSabotage || agent.mission == AgentMissionType::MilitarySabotage) {
        log_type = EspionageOpType::Sabotage;
    }

    record_event(now, agent.owner_nation, agent.target_nation, log_type,
                 succeeded && !captured, detected,
                 "[%s] %s (%s): %s",
                 agent.codename,
                 agent_mission_es(agent.mission),
                 world_->nations[agent.target_nation].name.c_str(),
                 captured ? "CAPTURADO" : (succeeded ? "completada" : "sin éxito"));
}

void IntelligenceSystem::handle_agent_event(
    const simulation::SimulationEvent& ev,
    simulation::WorldTime now) noexcept {
    const auto agent_id = static_cast<std::uint32_t>(ev.payload_a);
    const std::int64_t tok = ev.payload_b;
    SpyAgent* agent = find_agent_mut(agent_id);
    if (agent == nullptr || agent->event_token != tok) {
        return; // Evento obsoleto tras retirada o traslado
    }
    agent->active_event_id = simulation::kInvalidEventId;

    if (agent->state == AgentState::Recovering) {
        agent->state = AgentState::Withdrawn;
        agent->recovery_until = 0;
        agent->target_nation = world::kNoNation;
        agent->target_province = world::kNoProvince;
        ++agents_recovered_;
        std::snprintf(agent->last_report, sizeof(agent->last_report),
                      "Agente extraído y disponible en reserva.");
        record_event(now, agent->owner_nation, agent->owner_nation, EspionageOpType::CounterIntel,
                     true, false, "Agente %s recuperado y devuelto a reserva.", agent->codename);
        return;
    }

    if (agent->state == AgentState::Withdrawn || agent->state == AgentState::Captured) {
        return;
    }

    if (agent->state == AgentState::Reassigning || agent->state == AgentState::Deploying) {
        agent->state = AgentState::Active;
    }

    execute_agent_mission_cycle(*agent, now);

    // Reprogramar siguiente ciclo discreto si sigue activo.
    if (agent->state == AgentState::Active) {
        schedule_agent_event(*agent, agent->operation_duration_seconds, "Ciclo continuo de agente");
    }
}

void IntelligenceSystem::handle_sabotage_tick_event(
    const simulation::SimulationEvent& ev,
    simulation::WorldTime now) noexcept {
    (void)ev;
    run_daily_agent_upkeep_and_sabotage_now(now);
    schedule_next_sabotage_tick(now);
}

void IntelligenceSystem::run_daily_agent_upkeep_and_sabotage_now(simulation::WorldTime now) noexcept {
    if (world_ == nullptr || econ_ == nullptr) return;

    // 1. Cobro diario de mantenimiento por cada agente activo/desplegado/en traslado.
    for (SpyAgent& agent : agents_) {
        if (agent.state != AgentState::Active &&
            agent.state != AgentState::Deploying &&
            agent.state != AgentState::Reassigning) {
            continue;
        }
        std::array<std::int64_t, economy::kResourceCount> upkeep = {};
        upkeep[static_cast<std::size_t>(economy::ResourceId::Money)] = agent.daily_upkeep_money;
        if (econ_->can_afford(agent.owner_nation, upkeep)) {
            econ_->spend_resources(agent.owner_nation, upkeep, now,
                                   simulation::kInvalidEventId, economy::TransactionKind::Expense);
        } else {
            // Sin fondos suficientes, pierde eficacia y queda en reserva hasta financiación.
            agent.efficiency_pct = std::max(15, agent.efficiency_pct - 10);
            agent.state = AgentState::Withdrawn;
            agent.event_token = next_agent_token_++;
            agent.active_event_id = simulation::kInvalidEventId;
            std::snprintf(agent.last_report, sizeof(agent.last_report),
                          "Retirado a reserva por falta de fondos de mantenimiento.");
        }
    }

    // 2. Expiración limpia y reversible de efectos persistentes de sabotaje.
    for (std::size_t i = 0; i < sabotage_effects_.size();) {
        const ActiveSabotageEffect& eff = sabotage_effects_[i];
        if (now >= eff.expires_time) {
            if (!eff.is_military && eff.production_penalty_pct > 0) {
                if (const auto* pe = econ_->province_economy(eff.province_id)) {
                    econ_->set_province_modifier_pct(
                        eff.province_id,
                        std::min<std::int32_t>(200, pe->modifier_pct + eff.production_penalty_pct));
                }
            } else if (eff.is_military && eff.morale_penalty > 0 && morale_sabotage_fn_ != nullptr) {
                morale_sabotage_fn_(morale_sabotage_ctx_, eff.province_id, eff.morale_penalty);
            }
            sabotage_effects_.erase(sabotage_effects_.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
}

void IntelligenceSystem::on_nation_eliminated(
    std::uint8_t eliminated_nation,
    simulation::WorldTime now) noexcept {
    if (eliminated_nation == world::kNoNation) return;

    active_ops_.erase(
        std::remove_if(active_ops_.begin(), active_ops_.end(),
                       [eliminated_nation](const ActiveEspionageOp& op) {
                           return op.actor_nation == eliminated_nation ||
                                  op.target_nation == eliminated_nation;
                       }),
        active_ops_.end());

    // Retirar agentes propios que operaban en la nación caída; eliminar agentes de la nación caída.
    for (std::size_t i = 0; i < agents_.size();) {
        SpyAgent& ag = agents_[i];
        if (ag.owner_nation == eliminated_nation) {
            agents_.erase(agents_.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        if (ag.target_nation == eliminated_nation) {
            ag.state = AgentState::Withdrawn;
            ag.event_token = next_agent_token_++;
            ag.active_event_id = simulation::kInvalidEventId;
            ag.target_nation = world::kNoNation;
            ag.target_province = world::kNoProvince;
            ag.next_tick_time = 0;
            std::snprintf(ag.last_report, sizeof(ag.last_report),
                          "Objetivo anexionado; agente en reserva.");
        }
        ++i;
    }

    sabotage_effects_.erase(
        std::remove_if(sabotage_effects_.begin(), sabotage_effects_.end(),
                       [eliminated_nation](const ActiveSabotageEffect& eff) {
                           return eff.actor_nation == eliminated_nation ||
                                  eff.target_nation == eliminated_nation;
                       }),
        sabotage_effects_.end());

    if (eliminated_nation < views_.size()) {
        NationIntelView& v = views_[eliminated_nation];
        v.observed_contacts.clear();
        v.observed_constructions.clear();
        v.intercepted_diplo.clear();
        v.prep_alerts.clear();
        v.last_refresh_time = now;
    }
    for (NationIntelView& v : views_) {
        v.observed_contacts.erase(
            std::remove_if(v.observed_contacts.begin(), v.observed_contacts.end(),
                           [eliminated_nation](const ObservedArmyContact& c) {
                               return c.owner_nation == eliminated_nation;
                           }),
            v.observed_contacts.end());
        v.prep_alerts.erase(
            std::remove_if(v.prep_alerts.begin(), v.prep_alerts.end(),
                           [eliminated_nation](const MilitaryPrepAlert& a) {
                               return a.owner_nation == eliminated_nation;
                           }),
            v.prep_alerts.end());
    }
}

void IntelligenceSystem::inject_recon_report(
    std::uint8_t viewer_nation,
    std::uint16_t target_province,
    std::int32_t confidence_pct) noexcept {
    if (world_ == nullptr || mil_ == nullptr || viewer_nation >= views_.size()) return;
    if (target_province >= world_->provinces.size()) return;
    const simulation::WorldTime now = (sim_ != nullptr) ? sim_->current_time() : 0;

    NationIntelView& view = views_[viewer_nation];
    ProvinceIntel& pi = view.provinces[target_province];
    pi.observed_owner = world_->provinces[target_province].nation_id;
    pi.confidence_pct = clamp_i32(confidence_pct, 10, 100);
    pi.level = (pi.confidence_pct >= 95) ? KnowledgeLevel::Exact : KnowledgeLevel::Observed;
    pi.estimated_strength = 0;
    pi.estimated_units = 0;
    pi.last_updated = now;

    for (const military::Army& a : mil_->armies()) {
        if (!a.is_alive() || a.location_province != target_province) continue;
        const std::int32_t est = estimate_army_strength_noisy(a, viewer_nation, pi.confidence_pct);
        pi.estimated_strength += est;
        pi.estimated_units += a.total_quantity();
        if (a.owner_nation != viewer_nation) {
            upsert_contact(view, a, est, pi.confidence_pct, now);
        }
    }
}

const NationIntelView* IntelligenceSystem::nation_view(std::uint8_t nation_id) const noexcept {
    if (nation_id >= views_.size()) return nullptr;
    return &views_[nation_id];
}

const ProvinceIntel* IntelligenceSystem::province_intel(
    std::uint8_t viewer,
    std::uint16_t province_id) const noexcept {
    const NationIntelView* v = nation_view(viewer);
    if (v == nullptr || province_id >= v->provinces.size()) return nullptr;
    return &v->provinces[province_id];
}

const ForeignNationIntel* IntelligenceSystem::foreign_intel(
    std::uint8_t viewer,
    std::uint8_t target_nation) const noexcept {
    const NationIntelView* v = nation_view(viewer);
    if (v == nullptr || target_nation >= views_.size()) return nullptr;
    return &v->nations[target_nation];
}

std::uint32_t IntelligenceSystem::active_ops_count(std::uint8_t actor_nation) const noexcept {
    std::uint32_t count = 0U;
    for (const ActiveEspionageOp& op : active_ops_) {
        if (op.active && op.actor_nation == actor_nation) ++count;
    }
    return count;
}

const SpyAgent* IntelligenceSystem::find_agent(std::uint32_t agent_id) const noexcept {
    for (const SpyAgent& a : agents_) {
        if (a.agent_id == agent_id) return &a;
    }
    return nullptr;
}

SpyAgent* IntelligenceSystem::find_agent_mut(std::uint32_t agent_id) noexcept {
    for (SpyAgent& a : agents_) {
        if (a.agent_id == agent_id) return &a;
    }
    return nullptr;
}

std::vector<SpyAgent> IntelligenceSystem::agents_of(std::uint8_t owner_nation) const {
    std::vector<SpyAgent> out;
    for (const SpyAgent& a : agents_) {
        if (a.owner_nation == owner_nation) out.push_back(a);
    }
    return out;
}

std::size_t IntelligenceSystem::active_agents_count(std::uint8_t owner_nation) const noexcept {
    std::size_t c = 0U;
    for (const SpyAgent& a : agents_) {
        if (a.owner_nation == owner_nation &&
            (a.state == AgentState::Active || a.state == AgentState::Deploying || a.state == AgentState::Reassigning)) {
            ++c;
        }
    }
    return c;
}

std::vector<ActiveSabotageEffect> IntelligenceSystem::active_sabotages_on_province(std::uint16_t province_id) const {
    std::vector<ActiveSabotageEffect> out;
    for (const ActiveSabotageEffect& s : sabotage_effects_) {
        if (s.province_id == province_id) out.push_back(s);
    }
    return out;
}

std::int32_t IntelligenceSystem::province_military_sabotage_delay_pct(std::uint16_t province_id) const noexcept {
    std::int32_t delay = 0;
    for (const ActiveSabotageEffect& s : sabotage_effects_) {
        if (s.province_id == province_id && s.is_military) {
            delay += s.recruit_delay_pct;
        }
    }
    return clamp_i32(delay, 0, 50);
}

std::int32_t IntelligenceSystem::province_economic_sabotage_penalty_pct(std::uint16_t province_id) const noexcept {
    std::int32_t pen = 0;
    for (const ActiveSabotageEffect& s : sabotage_effects_) {
        if (s.province_id == province_id && !s.is_military) {
            pen += s.production_penalty_pct;
        }
    }
    return clamp_i32(pen, 0, 35);
}

std::int32_t IntelligenceSystem::province_counter_intel_pct(
    std::uint16_t province_id,
    std::uint8_t owner_nation) const noexcept {
    std::int32_t ci = 15;
    if (owner_nation < views_.size()) {
        ci += views_[owner_nation].counter_intel_bonus / 2;
    }
    for (const SpyAgent& a : agents_) {
        if (a.owner_nation == owner_nation &&
            a.mission == AgentMissionType::CounterEspionage &&
            a.state == AgentState::Active) {
            if (province_id == world::kNoProvince || a.target_province == province_id) {
                ci += 18;
            } else {
                ci += 6;
            }
        }
    }
    return clamp_i32(ci, 0, 90);
}

const IntelEventRecord* IntelligenceSystem::recent_event(std::size_t reverse_index) const noexcept {
    if (reverse_index >= log_count_) return nullptr;
    const std::size_t idx =
        (log_head_ + kIntelLogCapacity - 1U - reverse_index) % kIntelLogCapacity;
    return &log_[idx];
}

std::string IntelligenceSystem::build_debug_report_es(std::uint8_t viewer_nation) const {
    if (world_ == nullptr || viewer_nation >= views_.size()) {
        return "Depuración Inteligencia: nación o mapa no inicializado.";
    }
    const NationIntelView& v = views_[viewer_nation];
    std::size_t known_provinces = 0U;
    for (const ProvinceIntel& pi : v.provinces) {
        if (pi.level > KnowledgeLevel::Unknown) ++known_provinces;
    }
    std::size_t known_nations = 0U;
    for (const ForeignNationIntel& fi : v.nations) {
        if (fi.level > KnowledgeLevel::Unknown) ++known_nations;
    }
    std::string out;
    char buf[320];
    std::snprintf(buf, sizeof(buf),
                  "=== DEPURACIÓN RED DE INTELIGENCIA (%s) ===\n"
                  "Niebla de guerra: %zu/%zu provincias reveladas | %zu/%zu naciones con inteligencia\n"
                  "Contraespionaje base:+%d | Agentes:%zu | Sabotajes activos:%zu\n"
                  "Obras vigiladas:%zu | Intercepciones diplo.:%zu | Alertas mil.:%zu\n",
                  world_->nations[viewer_nation].name.c_str(),
                  known_provinces, v.provinces.size(),
                  known_nations, v.nations.size(),
                  v.counter_intel_bonus,
                  agents_of(viewer_nation).size(),
                  sabotage_effects_.size(),
                  v.observed_constructions.size(),
                  v.intercepted_diplo.size(),
                  v.prep_alerts.size());
    out += buf;
    for (const SpyAgent& ag : agents_) {
        if (ag.owner_nation != viewer_nation) continue;
        std::snprintf(buf, sizeof(buf),
                      "- [%s] %s | %s (%s) | Ef:%d%% Riesgo:%d%% Mant:$%lld\n",
                      ag.codename,
                      agent_state_es(ag.state),
                      agent_mission_es(ag.mission),
                      (ag.target_province < world_->provinces.size())
                          ? world_->provinces[ag.target_province].name.c_str()
                          : "Reserva",
                      ag.efficiency_pct, ag.detection_risk_pct,
                      static_cast<long long>(ag.daily_upkeep_money));
        out += buf;
    }
    for (const ActiveSabotageEffect& s : sabotage_effects_) {
        if (s.actor_nation != viewer_nation && s.target_nation != viewer_nation) continue;
        std::snprintf(buf, sizeof(buf),
                      "- Sabotaje #%u en %s: %s\n",
                      s.sabotage_id,
                      (s.province_id < world_->provinces.size())
                          ? world_->provinces[s.province_id].name.c_str()
                          : "?",
                      s.summary);
        out += buf;
    }
    return out;
}

void IntelligenceSystem::record_event(
    simulation::WorldTime now,
    std::uint8_t actor,
    std::uint8_t target,
    EspionageOpType type,
    bool succeeded,
    bool detected,
    const char* fmt,
    ...) noexcept {
    IntelEventRecord& rec = log_[log_head_];
    rec = IntelEventRecord{};
    rec.world_time = now;
    rec.actor_nation = actor;
    rec.target_nation = target;
    rec.op_type = type;
    rec.succeeded = succeeded;
    rec.detected = detected;

    va_list args;
    va_start(args, fmt);
    std::vsnprintf(rec.summary, sizeof(rec.summary), fmt, args);
    va_end(args);

    log_head_ = (log_head_ + 1U) % kIntelLogCapacity;
    if (log_count_ < kIntelLogCapacity) ++log_count_;
}

std::uint64_t IntelligenceSystem::compute_checksum() const noexcept {
    std::uint64_t h = 14695981039346656037ULL;
    auto mix = [&](std::uint64_t v) {
        h ^= v;
        h *= 1099511628211ULL;
    };
    mix(views_.size());
    mix(ops_launched_);
    mix(ops_succeeded_);
    mix(ops_detected_);
    mix(agents_.size());
    mix(sabotage_effects_.size());
    mix(agents_recruited_);
    mix(agents_captured_);
    mix(agents_recovered_);
    mix(sabotages_applied_);
    mix(diplo_intercepts_);
    mix(strategic_thefts_);
    for (const NationIntelView& v : views_) {
        mix(static_cast<std::uint64_t>(v.counter_intel_bonus));
        mix(v.observed_contacts.size());
        mix(v.observed_constructions.size());
        mix(v.intercepted_diplo.size());
        mix(v.prep_alerts.size());
    }
    for (const SpyAgent& a : agents_) {
        mix(a.agent_id);
        mix(static_cast<std::uint64_t>(a.state));
        mix(static_cast<std::uint64_t>(a.mission));
        mix(a.target_province);
        mix(a.successful_actions);
    }
    return h;
}

bool IntelligenceSystem::export_binary(std::vector<std::uint8_t>& out) const noexcept {
    try {
        out.clear();
        persistence::BinaryWriter w(out);
        w.write_u32(3U); // schema INT1 v3 (red persistente de agentes + sabotajes + intercepciones)

        w.write_u32(static_cast<std::uint32_t>(views_.size()));
        for (const NationIntelView& v : views_) {
            w.write_u8(v.nation_id);
            w.write_i32(v.counter_intel_bonus);
            w.write_i64(v.last_refresh_time);

            w.write_u32(static_cast<std::uint32_t>(v.provinces.size()));
            for (const ProvinceIntel& pi : v.provinces) {
                w.write_u16(pi.province_id);
                w.write_u8(pi.observed_owner);
                w.write_u8(static_cast<std::uint8_t>(pi.level));
                w.write_i32(pi.estimated_strength);
                w.write_i32(pi.estimated_units);
                w.write_i32(pi.confidence_pct);
                w.write_i64(pi.last_updated);
            }

            for (std::size_t n = 0; n < kMaxAINations; ++n) {
                const ForeignNationIntel& fi = v.nations[n];
                w.write_u8(fi.nation_id);
                w.write_u8(static_cast<std::uint8_t>(fi.level));
                w.write_i32(fi.estimated_total_strength);
                w.write_i32(fi.estimated_army_count);
                w.write_i32(fi.estimated_naval_count);
                w.write_i32(fi.estimated_economy_health);
                w.write_i64(fi.estimated_money);
                w.write_i64(fi.estimated_food);
                w.write_i32(fi.war_prep_score);
                w.write_i32(fi.confidence_pct);
                w.write_i32(fi.counter_intel_level);
                w.write_i64(fi.last_updated);
            }

            w.write_u32(static_cast<std::uint32_t>(v.observed_contacts.size()));
            for (const ObservedArmyContact& oc : v.observed_contacts) {
                w.write_u32(oc.army_id_hint);
                w.write_u8(oc.owner_nation);
                w.write_u16(oc.province_id);
                w.write_u8(static_cast<std::uint8_t>(oc.domain));
                w.write_i32(oc.estimated_strength);
                w.write_i32(oc.estimated_units);
                w.write_i32(oc.confidence_pct);
                w.write_i64(oc.last_seen_time);
                w.write_bool(oc.moving_toward_us);
            }

            w.write_u32(static_cast<std::uint32_t>(v.observed_constructions.size()));
            for (const ObservedConstructionReport& cr : v.observed_constructions) {
                w.write_u16(cr.province_id);
                w.write_u8(cr.owner_nation);
                w.write_i32(cr.active_building_type);
                w.write_i32(cr.target_level);
                w.write_i32(cr.progress_pct);
                w.write_i32(cr.queue_count);
                w.write_i32(cr.confidence_pct);
                w.write_i64(cr.observed_time);
            }

            w.write_u32(static_cast<std::uint32_t>(v.intercepted_diplo.size()));
            for (const InterceptedDiplomaticReport& dr : v.intercepted_diplo) {
                w.write_u32(dr.intercept_id);
                w.write_u8(dr.observed_nation_a);
                w.write_u8(dr.observed_nation_b);
                w.write_u8(static_cast<std::uint8_t>(dr.observed_state));
                w.write_bool(dr.has_pending_or_active_treaty);
                w.write_bool(dr.is_hostile_prep);
                w.write_i32(dr.confidence_pct);
                w.write_i64(dr.intercepted_time);
                w.write_fixed_cstr(dr.summary, sizeof(dr.summary));
            }

            w.write_u32(static_cast<std::uint32_t>(v.prep_alerts.size()));
            for (const MilitaryPrepAlert& ma : v.prep_alerts) {
                w.write_u32(ma.army_id_hint);
                w.write_u8(ma.owner_nation);
                w.write_u16(ma.origin_province);
                w.write_u16(ma.destination_province);
                w.write_u8(static_cast<std::uint8_t>(ma.domain));
                w.write_i32(ma.estimated_strength);
                w.write_bool(ma.is_offensive_posture);
                w.write_bool(ma.is_amphibious_prep);
                w.write_i32(ma.confidence_pct);
                w.write_i64(ma.detected_time);
            }
        }

        w.write_u32(next_op_id_);
        w.write_u32(static_cast<std::uint32_t>(active_ops_.size()));
        for (const ActiveEspionageOp& op : active_ops_) {
            w.write_u32(op.op_id);
            w.write_u8(op.actor_nation);
            w.write_u8(op.target_nation);
            w.write_u16(op.target_province);
            w.write_u8(static_cast<std::uint8_t>(op.type));
            w.write_i64(op.start_time);
            w.write_i64(op.completion_time);
            w.write_u64(op.event_id);
            w.write_bool(op.active);
        }

        w.write_u32(static_cast<std::uint32_t>(log_head_));
        w.write_u32(static_cast<std::uint32_t>(log_count_));
        for (std::size_t i = 0; i < kIntelLogCapacity; ++i) {
            const IntelEventRecord& rec = log_[i];
            w.write_i64(rec.world_time);
            w.write_u8(rec.actor_nation);
            w.write_u8(rec.target_nation);
            w.write_u8(static_cast<std::uint8_t>(rec.op_type));
            w.write_bool(rec.succeeded);
            w.write_bool(rec.detected);
            w.write_fixed_cstr(rec.summary, sizeof(rec.summary));
        }

        w.write_u64(ops_launched_);
        w.write_u64(ops_succeeded_);
        w.write_u64(ops_detected_);

        // Bloque v3: agentes, sabotajes persistentes y contadores de red.
        w.write_u32(next_agent_id_);
        w.write_i64(next_agent_token_);
        w.write_u32(next_sabotage_id_);
        w.write_u32(next_intercept_id_);
        w.write_u64(daily_tick_event_id_);

        w.write_u32(static_cast<std::uint32_t>(agents_.size()));
        for (const SpyAgent& a : agents_) {
            w.write_u32(a.agent_id);
            w.write_u8(a.owner_nation);
            w.write_u8(a.target_nation);
            w.write_u16(a.target_province);
            w.write_u8(static_cast<std::uint8_t>(a.target_kind));
            w.write_u8(static_cast<std::uint8_t>(a.mission));
            w.write_u8(static_cast<std::uint8_t>(a.state));
            w.write_i64(a.daily_upkeep_money);
            w.write_i32(a.efficiency_pct);
            w.write_i32(a.detection_risk_pct);
            w.write_i32(a.capture_chance_pct);
            w.write_i64(a.operation_duration_seconds);
            w.write_i64(a.assigned_time);
            w.write_i64(a.next_tick_time);
            w.write_i64(a.recovery_until);
            w.write_u64(a.active_event_id);
            w.write_i64(a.event_token);
            w.write_u32(a.cycles_completed);
            w.write_u32(a.successful_actions);
            w.write_u32(a.times_detected);
            w.write_fixed_cstr(a.codename, sizeof(a.codename));
            w.write_fixed_cstr(a.last_report, sizeof(a.last_report));
        }

        w.write_u32(static_cast<std::uint32_t>(sabotage_effects_.size()));
        for (const ActiveSabotageEffect& s : sabotage_effects_) {
            w.write_u32(s.sabotage_id);
            w.write_u8(s.actor_nation);
            w.write_u8(s.target_nation);
            w.write_u16(s.province_id);
            w.write_bool(s.is_military);
            w.write_i32(s.production_penalty_pct);
            w.write_i32(s.morale_penalty);
            w.write_i32(s.recruit_delay_pct);
            w.write_i64(s.applied_time);
            w.write_i64(s.expires_time);
            w.write_bool(s.building_damaged);
            w.write_fixed_cstr(s.summary, sizeof(s.summary));
        }

        w.write_u64(agents_recruited_);
        w.write_u64(agents_captured_);
        w.write_u64(agents_recovered_);
        w.write_u64(sabotages_applied_);
        w.write_u64(diplo_intercepts_);
        w.write_u64(strategic_thefts_);
        return true;
    } catch (...) {
        return false;
    }
}

bool IntelligenceSystem::import_binary(const std::uint8_t* data, std::size_t size) noexcept {
    if (data == nullptr || size == 0U) return false;
    try {
        persistence::BinaryReader r(data, size);
        std::uint32_t schema = 0;
        if (!r.read_u32(schema) || (schema != 1U && schema != 2U && schema != 3U)) return false;

        const std::size_t file_nation_slots = (schema == 1U) ? 16U : kMaxAINations;

        std::uint32_t vcount = 0;
        if (!r.read_u32(vcount) || vcount > file_nation_slots) return false;
        std::vector<NationIntelView> views(vcount);
        for (std::uint32_t vi = 0; vi < vcount; ++vi) {
            NationIntelView& v = views[vi];
            std::uint32_t pcount = 0;
            if (!r.read_u8(v.nation_id) || !r.read_i32(v.counter_intel_bonus) ||
                !r.read_i64(v.last_refresh_time) || !r.read_u32(pcount) || pcount > 10000U) {
                return false;
            }
            v.provinces.resize(pcount);
            for (std::uint32_t i = 0; i < pcount; ++i) {
                ProvinceIntel& pi = v.provinces[i];
                std::uint8_t lvl = 0;
                if (!r.read_u16(pi.province_id) || !r.read_u8(pi.observed_owner) ||
                    !r.read_u8(lvl) || !r.read_i32(pi.estimated_strength) ||
                    !r.read_i32(pi.estimated_units) || !r.read_i32(pi.confidence_pct) ||
                    !r.read_i64(pi.last_updated)) {
                    return false;
                }
                pi.level = (lvl <= static_cast<std::uint8_t>(KnowledgeLevel::Exact))
                    ? static_cast<KnowledgeLevel>(lvl) : KnowledgeLevel::Unknown;
            }

            for (std::size_t n = 0; n < file_nation_slots; ++n) {
                ForeignNationIntel& fi = v.nations[n];
                std::uint8_t lvl = 0;
                if (!r.read_u8(fi.nation_id) || !r.read_u8(lvl) ||
                    !r.read_i32(fi.estimated_total_strength) || !r.read_i32(fi.estimated_army_count) ||
                    !r.read_i32(fi.estimated_naval_count) || !r.read_i32(fi.estimated_economy_health) ||
                    !r.read_i64(fi.estimated_money) || !r.read_i64(fi.estimated_food) ||
                    !r.read_i32(fi.war_prep_score) || !r.read_i32(fi.confidence_pct) ||
                    !r.read_i32(fi.counter_intel_level) || !r.read_i64(fi.last_updated)) {
                    return false;
                }
                fi.level = (lvl <= static_cast<std::uint8_t>(KnowledgeLevel::Exact))
                    ? static_cast<KnowledgeLevel>(lvl) : KnowledgeLevel::Unknown;
            }

            std::uint32_t ccount = 0;
            if (!r.read_u32(ccount) || ccount > 2048U) return false;
            v.observed_contacts.resize(ccount);
            for (std::uint32_t i = 0; i < ccount; ++i) {
                ObservedArmyContact& oc = v.observed_contacts[i];
                std::uint8_t dom = 0;
                if (!r.read_u32(oc.army_id_hint) || !r.read_u8(oc.owner_nation) ||
                    !r.read_u16(oc.province_id) || !r.read_u8(dom) ||
                    !r.read_i32(oc.estimated_strength) || !r.read_i32(oc.estimated_units) ||
                    !r.read_i32(oc.confidence_pct) || !r.read_i64(oc.last_seen_time) ||
                    !r.read_bool(oc.moving_toward_us)) {
                    return false;
                }
                oc.domain = (dom <= static_cast<std::uint8_t>(military::UnitDomain::Air))
                    ? static_cast<military::UnitDomain>(dom) : military::UnitDomain::Land;
            }

            if (schema >= 3U) {
                std::uint32_t cr_cnt = 0;
                if (!r.read_u32(cr_cnt) || cr_cnt > 1024U) return false;
                v.observed_constructions.resize(cr_cnt);
                for (std::uint32_t i = 0; i < cr_cnt; ++i) {
                    ObservedConstructionReport& cr = v.observed_constructions[i];
                    if (!r.read_u16(cr.province_id) || !r.read_u8(cr.owner_nation) ||
                        !r.read_i32(cr.active_building_type) || !r.read_i32(cr.target_level) ||
                        !r.read_i32(cr.progress_pct) || !r.read_i32(cr.queue_count) ||
                        !r.read_i32(cr.confidence_pct) || !r.read_i64(cr.observed_time)) {
                        return false;
                    }
                }

                std::uint32_t dr_cnt = 0;
                if (!r.read_u32(dr_cnt) || dr_cnt > 1024U) return false;
                v.intercepted_diplo.resize(dr_cnt);
                for (std::uint32_t i = 0; i < dr_cnt; ++i) {
                    InterceptedDiplomaticReport& dr = v.intercepted_diplo[i];
                    std::uint8_t st = 0;
                    if (!r.read_u32(dr.intercept_id) || !r.read_u8(dr.observed_nation_a) ||
                        !r.read_u8(dr.observed_nation_b) || !r.read_u8(st) ||
                        !r.read_bool(dr.has_pending_or_active_treaty) || !r.read_bool(dr.is_hostile_prep) ||
                        !r.read_i32(dr.confidence_pct) || !r.read_i64(dr.intercepted_time) ||
                        !r.read_fixed_cstr(dr.summary, sizeof(dr.summary))) {
                        return false;
                    }
                    dr.observed_state = (st <= static_cast<std::uint8_t>(DiplomaticState::Alliance))
                        ? static_cast<DiplomaticState>(st) : DiplomaticState::Neutral;
                }

                std::uint32_t ma_cnt = 0;
                if (!r.read_u32(ma_cnt) || ma_cnt > 1024U) return false;
                v.prep_alerts.resize(ma_cnt);
                for (std::uint32_t i = 0; i < ma_cnt; ++i) {
                    MilitaryPrepAlert& ma = v.prep_alerts[i];
                    std::uint8_t dom = 0;
                    if (!r.read_u32(ma.army_id_hint) || !r.read_u8(ma.owner_nation) ||
                        !r.read_u16(ma.origin_province) || !r.read_u16(ma.destination_province) ||
                        !r.read_u8(dom) || !r.read_i32(ma.estimated_strength) ||
                        !r.read_bool(ma.is_offensive_posture) || !r.read_bool(ma.is_amphibious_prep) ||
                        !r.read_i32(ma.confidence_pct) || !r.read_i64(ma.detected_time)) {
                        return false;
                    }
                    ma.domain = (dom <= static_cast<std::uint8_t>(military::UnitDomain::Air))
                        ? static_cast<military::UnitDomain>(dom) : military::UnitDomain::Land;
                }
            }
        }

        std::uint32_t nopid = 1U, ocount = 0;
        if (!r.read_u32(nopid) || !r.read_u32(ocount) || ocount > 2048U) return false;
        std::vector<ActiveEspionageOp> ops(ocount);
        for (std::uint32_t i = 0; i < ocount; ++i) {
            ActiveEspionageOp& op = ops[i];
            std::uint8_t ty = 0;
            if (!r.read_u32(op.op_id) || !r.read_u8(op.actor_nation) ||
                !r.read_u8(op.target_nation) || !r.read_u16(op.target_province) ||
                !r.read_u8(ty) || !r.read_i64(op.start_time) ||
                !r.read_i64(op.completion_time) || !r.read_u64(op.event_id) ||
                !r.read_bool(op.active)) {
                return false;
            }
            op.type = (ty <= static_cast<std::uint8_t>(EspionageOpType::Sabotage))
                ? static_cast<EspionageOpType>(ty) : EspionageOpType::MilitaryRecon;
        }

        std::uint32_t lh = 0, lc = 0;
        if (!r.read_u32(lh) || !r.read_u32(lc) ||
            lh >= kIntelLogCapacity || lc > kIntelLogCapacity) {
            return false;
        }
        std::array<IntelEventRecord, kIntelLogCapacity> log_buf = {};
        for (std::size_t i = 0; i < kIntelLogCapacity; ++i) {
            IntelEventRecord& rec = log_buf[i];
            std::uint8_t ty = 0;
            if (!r.read_i64(rec.world_time) || !r.read_u8(rec.actor_nation) ||
                !r.read_u8(rec.target_nation) || !r.read_u8(ty) ||
                !r.read_bool(rec.succeeded) || !r.read_bool(rec.detected) ||
                !r.read_fixed_cstr(rec.summary, sizeof(rec.summary))) {
                return false;
            }
            rec.op_type = (ty <= static_cast<std::uint8_t>(EspionageOpType::Sabotage))
                ? static_cast<EspionageOpType>(ty) : EspionageOpType::MilitaryRecon;
        }

        std::uint64_t ol = 0, os = 0, od = 0;
        if (!r.read_u64(ol) || !r.read_u64(os) || !r.read_u64(od)) return false;

        std::uint32_t nag = 1U, nsab = 1U, nint = 1U;
        std::int64_t ntok = 1;
        simulation::EventId dt_ev = simulation::kInvalidEventId;
        std::vector<SpyAgent> loaded_agents;
        std::vector<ActiveSabotageEffect> loaded_sabotages;
        std::uint64_t ar = 0, ac = 0, arec = 0, sa = 0, di = 0, st_th = 0;

        if (schema >= 3U) {
            std::uint32_t acount = 0, scount = 0;
            if (!r.read_u32(nag) || !r.read_i64(ntok) || !r.read_u32(nsab) ||
                !r.read_u32(nint) || !r.read_u64(dt_ev) ||
                !r.read_u32(acount) || acount > 2048U) {
                return false;
            }
            loaded_agents.resize(acount);
            for (std::uint32_t i = 0; i < acount; ++i) {
                SpyAgent& a = loaded_agents[i];
                std::uint8_t tk = 0, ms = 0, st = 0;
                if (!r.read_u32(a.agent_id) || !r.read_u8(a.owner_nation) ||
                    !r.read_u8(a.target_nation) || !r.read_u16(a.target_province) ||
                    !r.read_u8(tk) || !r.read_u8(ms) || !r.read_u8(st) ||
                    !r.read_i64(a.daily_upkeep_money) || !r.read_i32(a.efficiency_pct) ||
                    !r.read_i32(a.detection_risk_pct) || !r.read_i32(a.capture_chance_pct) ||
                    !r.read_i64(a.operation_duration_seconds) || !r.read_i64(a.assigned_time) ||
                    !r.read_i64(a.next_tick_time) || !r.read_i64(a.recovery_until) ||
                    !r.read_u64(a.active_event_id) || !r.read_i64(a.event_token) ||
                    !r.read_u32(a.cycles_completed) || !r.read_u32(a.successful_actions) ||
                    !r.read_u32(a.times_detected) ||
                    !r.read_fixed_cstr(a.codename, sizeof(a.codename)) ||
                    !r.read_fixed_cstr(a.last_report, sizeof(a.last_report))) {
                    return false;
                }
                a.target_kind = (tk <= static_cast<std::uint8_t>(AgentTargetKind::StrategicTarget))
                    ? static_cast<AgentTargetKind>(tk) : AgentTargetKind::Province;
                a.mission = (ms < kAgentMissionCount)
                    ? static_cast<AgentMissionType>(ms) : AgentMissionType::ContinuousRecon;
                a.state = (st <= static_cast<std::uint8_t>(AgentState::Recovering))
                    ? static_cast<AgentState>(st) : AgentState::Withdrawn;
            }

            if (!r.read_u32(scount) || scount > 2048U) return false;
            loaded_sabotages.resize(scount);
            for (std::uint32_t i = 0; i < scount; ++i) {
                ActiveSabotageEffect& s = loaded_sabotages[i];
                if (!r.read_u32(s.sabotage_id) || !r.read_u8(s.actor_nation) ||
                    !r.read_u8(s.target_nation) || !r.read_u16(s.province_id) ||
                    !r.read_bool(s.is_military) || !r.read_i32(s.production_penalty_pct) ||
                    !r.read_i32(s.morale_penalty) || !r.read_i32(s.recruit_delay_pct) ||
                    !r.read_i64(s.applied_time) || !r.read_i64(s.expires_time) ||
                    !r.read_bool(s.building_damaged) ||
                    !r.read_fixed_cstr(s.summary, sizeof(s.summary))) {
                    return false;
                }
            }

            if (!r.read_u64(ar) || !r.read_u64(ac) || !r.read_u64(arec) ||
                !r.read_u64(sa) || !r.read_u64(di) || !r.read_u64(st_th)) {
                return false;
            }
        }

        views_ = std::move(views);
        next_op_id_ = nopid;
        active_ops_ = std::move(ops);
        log_head_ = lh;
        log_count_ = lc;
        log_ = log_buf;
        ops_launched_ = ol;
        ops_succeeded_ = os;
        ops_detected_ = od;

        next_agent_id_ = nag;
        next_agent_token_ = ntok;
        next_sabotage_id_ = nsab;
        next_intercept_id_ = nint;
        daily_tick_event_id_ = dt_ev;
        agents_ = std::move(loaded_agents);
        sabotage_effects_ = std::move(loaded_sabotages);
        agents_recruited_ = ar;
        agents_captured_ = ac;
        agents_recovered_ = arec;
        sabotages_applied_ = sa;
        diplo_intercepts_ = di;
        strategic_thefts_ = st_th;
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace engine::ai
