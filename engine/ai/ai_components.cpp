#include "engine/ai/ai_components.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "engine/economy/world_market.hpp"
#include "engine/province/province_manager.hpp"
#include "engine/victory/coalition_victory_system.hpp"

namespace engine::ai {

namespace {

std::int32_t clamp_i32(std::int32_t v, std::int32_t lo, std::int32_t hi) noexcept {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

std::uint32_t compute_main_landmass_id(const world::WorldMap& world) noexcept {
    std::vector<std::pair<std::uint32_t, std::uint64_t>> totals;
    for (const world::Province& pr : world.provinces) {
        if (pr.landmass_id == 0U) continue;
        const std::uint64_t w = (pr.area_pixels > 0U) ? static_cast<std::uint64_t>(pr.area_pixels) : 1ULL;
        bool found = false;
        for (auto& kv : totals) {
            if (kv.first == pr.landmass_id) {
                kv.second += w;
                found = true;
                break;
            }
        }
        if (!found) {
            totals.push_back({pr.landmass_id, w});
        }
    }
    std::uint32_t best_id = 0U;
    std::uint64_t best_w = 0ULL;
    for (const auto& kv : totals) {
        if (kv.second > best_w) {
            best_w = kv.second;
            best_id = kv.first;
        }
    }
    return best_id;
}

bool is_real_island_province(const world::WorldMap& world, std::uint32_t main_lm, std::uint16_t pid) noexcept {
    if (pid >= world.provinces.size()) return false;
    const world::Province& pr = world.provinces[pid];
    if (pr.neighbors.empty()) return true;
    return main_lm != 0U && pr.landmass_id != 0U && pr.landmass_id != main_lm;
}

std::int32_t army_power(const military::MilitarySystem& mil, const military::Army& army, bool atk) noexcept {
    const auto br = mil.evaluate_army_strength(army.id, atk, army.location_province);
    return std::max(1, atk ? br.effective_attack : br.effective_defense);
}

bool army_has_warship(const military::Army& army) noexcept {
    for (const auto& g : army.units) {
        if (g.quantity > 0 && g.hp_total > 0) {
            if (g.type == military::UnitType::Submarine ||
                g.type == military::UnitType::Cruiser ||
                g.type == military::UnitType::Battleship) {
                return true;
            }
        }
    }
    return false;
}

DoctrineEvalContext build_doctrine_ctx(
    const AIContext& ctx,
    const EconomicPlan& econ_plan,
    const ThreatReport& threats,
    bool has_superiority,
    bool oversized_stack = false,
    bool amphibious_ready = false,
    bool target_escort_threat = false,
    bool surprise = false) noexcept {
    DoctrineEvalContext dc;
    dc.economic_crisis = econ_plan.in_crisis || econ_plan.deficit_money;
    dc.food_shortage = econ_plan.deficit_food;
    dc.energy_shortage = econ_plan.deficit_coal || econ_plan.deficit_oil;
    dc.at_war = threats.active_war_fronts > 0;
    dc.multi_front = threats.two_front_risk || threats.active_war_fronts >= 2;
    dc.has_reserves = threats.own_total_strength >= 25;
    dc.has_superiority = has_superiority;
    dc.outnumbered = threats.known_enemy_total_strength > 0 && threats.power_ratio_pct < 85;
    dc.capital_threatened = threats.capital_in_danger;
    dc.amphibious_ready = amphibious_ready;
    dc.target_has_escort_threat = target_escort_threat;
    dc.low_popularity = (ctx.diplo != nullptr && ctx.diplo->global_popularity(ctx.nation_id) < 35);
    dc.oversized_stack = oversized_stack;
    dc.surprise_attack = surprise;
    dc.flanking_exposed = threats.borders.size() >= 3U;
    return dc;
}

bool is_energy_province(const economy::ProvinceEconomy* pe) noexcept {
    if (pe == nullptr) return false;
    return economy::is_energy_resource(pe->primary_resource) ||
           (pe->has_secondary_resource && economy::is_energy_resource(pe->secondary_resource));
}

struct EnergyPoolStatus {
    std::int64_t stock = 0;
    std::int64_t net = 0;
    std::int64_t cons = 0;
    std::int32_t days_left = -1;
    bool any_shortage = false;
    bool low = false;
    bool critical = false;
};

EnergyPoolStatus eval_energy_pool(const economy::NationalEconomy* ne) noexcept {
    EnergyPoolStatus st;
    if (ne == nullptr) return st;
    const std::size_t ic = static_cast<std::size_t>(economy::ResourceId::Coal);
    const std::size_t io = static_cast<std::size_t>(economy::ResourceId::Oil);
    const std::size_t ig = static_cast<std::size_t>(economy::ResourceId::Gas);
    st.stock = ne->resources[ic].stock + ne->resources[io].stock + ne->resources[ig].stock;
    st.net = ne->resources[ic].net_variation + ne->resources[io].net_variation + ne->resources[ig].net_variation;
    st.cons = ne->resources[ic].consumption + ne->resources[io].consumption + ne->resources[ig].consumption;
    if (st.net < 0) {
        st.days_left = static_cast<std::int32_t>(std::min<std::int64_t>(9999LL, st.stock / (-st.net)));
    }
    const bool coal_dry = (ne->resources[ic].stock < 35) || (ne->resources[ic].consecutive_shortages > 0U);
    const bool oil_dry = (ne->resources[io].stock < 25) || (ne->resources[io].consecutive_shortages > 0U);
    const bool gas_dry = (ne->resources[ig].stock < 25) || (ne->resources[ig].consecutive_shortages > 0U);
    const int dry_count = (coal_dry ? 1 : 0) + (oil_dry ? 1 : 0) + (gas_dry ? 1 : 0);
    st.any_shortage = (dry_count > 0);
    st.critical = (st.stock < 55) || (st.days_left >= 0 && st.days_left <= 7) || (dry_count >= 2);
    st.low = st.critical || (st.stock < 140) || (st.days_left >= 0 && st.days_left <= 16) || st.any_shortage;
    return st;
}

float province_dist_px_local(const world::WorldMap& w, std::uint16_t a, std::uint16_t b) noexcept {
    if (a >= w.provinces.size() || b >= w.provinces.size()) return 999999.0f;
    const auto& pa = w.provinces[a];
    const auto& pb = w.provinces[b];
    return std::hypot(pb.center_x - pa.center_x, pb.center_y - pa.center_y);
}

std::int32_t count_nation_land_units(const AIContext& ctx) noexcept {
    if (ctx.mil == nullptr) return 0;
    std::int32_t total = 0;
    for (const military::Army& ar : ctx.mil->armies()) {
        if (ar.is_alive() && ar.owner_nation == ctx.nation_id && ar.domain == military::UnitDomain::Land) {
            total += ar.total_quantity();
        }
    }
    return total;
}

/// Calcula la guarnición mínima obligatoria para no dejar desprotegidas fronteras
/// secundarias, puertos, costas clave ni provincias recién ocupadas (<35% moral).
std::int32_t compute_province_garrison_floor(
    const AIContext& ctx,
    std::uint16_t pid,
    std::uint16_t exclude_attack_target,
    const ThreatReport& threats,
    std::int32_t total_land_units) noexcept {
    if (ctx.world == nullptr || pid >= ctx.world->provinces.size()) return 0;
    const world::Province& pr = ctx.world->provinces[pid];
    if (pr.nation_id != ctx.nation_id) return 0;

    bool touches_other_war = false;
    bool touches_rival = false;
    bool touches_neutral = false;
    bool touches_untrusted_ally = false;
    if (ctx.diplo != nullptr) {
        for (const world::ProvinceNeighbor& nb : pr.neighbors) {
            if (nb.province_id == exclude_attack_target || nb.province_id >= ctx.world->provinces.size()) continue;
            const std::uint8_t own = ctx.world->provinces[nb.province_id].nation_id;
            if (own == ctx.nation_id || own >= ctx.world->nations.size()) continue;
            const auto& rel = ctx.diplo->relation(ctx.nation_id, own);
            if (rel.state == DiplomaticState::War) {
                touches_other_war = true;
            } else if (rel.opinion <= -10) {
                touches_rival = true;
            } else if (rel.state == DiplomaticState::Neutral) {
                touches_neutral = true;
            } else if (rel.trust < 68) {
                touches_untrusted_ally = true;
            }
        }
    }

    const std::uint16_t cap = ctx.capital_province(ctx.nation_id);
    const bool is_cap = (pid == cap);
    const bool is_port = (pr.is_coastal && ctx.mil != nullptr &&
                          ctx.mil->naval_graph().primary_port_for_province(pid) != military::kInvalidNavalNode);
    const bool has_double = (ctx.econ != nullptr && ctx.econ->province_economy(pid) != nullptr &&
                             ctx.econ->province_economy(pid)->has_secondary_resource);
    const bool has_fort = (ctx.pm != nullptr &&
                           ctx.pm->building_level(pid, province::BuildingType::Fortress) > 0U);
    const bool low_morale = (ctx.pm != nullptr && ctx.pm->province_state(pid) != nullptr &&
                             ctx.pm->province_state(pid)->morale < 35);

    const std::int32_t own_provs_f = std::max<std::int32_t>(1, ctx.own_province_count());
    const bool rich_manpower = (total_land_units >= own_provs_f * 2 + 4);
    std::int32_t floor_u = 0;
    if (touches_other_war) {
        floor_u = std::max(floor_u, rich_manpower ? 4 : ((total_land_units >= 12) ? 2 : 1));
    }
    if (touches_rival) {
        floor_u = std::max(floor_u, rich_manpower ? 3 : ((total_land_units >= 10) ? 2 : 1));
    }
    if ((touches_neutral && (threats.active_war_fronts == 0 || rich_manpower)) || touches_untrusted_ally) {
        floor_u = std::max(floor_u, rich_manpower ? 2 : 1);
    }
    if (is_cap) {
        floor_u = std::max(floor_u, threats.capital_in_danger
                                        ? (rich_manpower ? 5 : 3)
                                        : (rich_manpower ? 3 : 2));
    }
    if (pr.is_coastal) {
        if (threats.coastal_landing_threat && (is_port || has_double || has_fort)) {
            floor_u = std::max(floor_u, rich_manpower ? 3 : 2);
        } else if (is_port && (has_double || has_fort)) {
            floor_u = std::max(floor_u, rich_manpower ? 2 : 1);
        } else if (is_port && total_land_units >= own_provs_f) {
            floor_u = std::max(floor_u, 1);
        }
    }
    if (has_fort && (touches_other_war || touches_rival) && rich_manpower) {
        floor_u = std::max(floor_u, 3);
    }
    if (low_morale) {
        floor_u = std::max(floor_u, 1);
    }
    return floor_u;
}

bool nation_can_recruit_unit_at(
    const AIContext& ctx,
    std::uint16_t province_id,
    military::UnitType ut) noexcept {
    if (ctx.world == nullptr || ctx.mil == nullptr || province_id >= ctx.world->provinces.size()) return false;
    if (ut == military::UnitType::Transport) return false;
    const world::Province& pr = ctx.world->provinces[province_id];
    if (pr.nation_id != ctx.nation_id) return false;
    const auto& udef = military::unit_def(ctx.mil->config(), ut);
    if (udef.requires_coast &&
        (!pr.is_coastal || ctx.mil->naval_graph().primary_port_for_province(province_id) == military::kInvalidNavalNode)) {
        return false;
    }
    if (ctx.pm != nullptr) {
        const auto& req = province::unit_tech_requirement(ut);
        const std::int32_t current_day = static_cast<std::int32_t>(
            std::max<std::int64_t>(0, ctx.now) / simulation::kSecondsPerDay) + 1;
        if (current_day < req.min_day) return false;
        if (ctx.pm->building_level(province_id, province::BuildingType::Factory) < req.min_factory_level) return false;
        if (req.requires_railroad &&
            ctx.pm->building_level(province_id, province::BuildingType::Railroad) == 0U) return false;
        if (req.requires_harbor &&
            ctx.pm->building_level(province_id, province::BuildingType::Harbor) == 0U) return false;
        if (req.requires_aerodrome &&
            ctx.pm->building_level(province_id, province::BuildingType::Aerodrome) == 0U) return false;
    } else if (ut == military::UnitType::RailroadGun &&
               !ctx.mil->is_railroad_operational_for(province_id, ctx.nation_id)) {
        return false;
    }
    return true;
}

const char* pick_coalition_name_for_nation(const char* nation_name) noexcept {
    if (nation_name == nullptr || nation_name[0] == '\0') return "Pacto Europeo";
    std::string nm(nation_name);
    for (char& ch : nm) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    if (nm.find("alem") != std::string::npos || nm.find("austro") != std::string::npos) {
        return "Potencias Centrales";
    }
    if (nm.find("franc") != std::string::npos || nm.find("reino unido") != std::string::npos ||
        nm.find("ruso") != std::string::npos) {
        return "Triple Entente";
    }
    if (nm.find("serbia") != std::string::npos || nm.find("grecia") != std::string::npos ||
        nm.find("bulgaria") != std::string::npos || nm.find("ruman") != std::string::npos ||
        nm.find("montenegro") != std::string::npos) {
        return "Liga Balcánica";
    }
    if (nm.find("otomano") != std::string::npos) {
        return "Eje de Oriente";
    }
    if (nm.find("italia") != std::string::npos || nm.find("espa") != std::string::npos ||
        nm.find("portugal") != std::string::npos) {
        return "Pacto Mediterráneo";
    }
    if (nm.find("suecia") != std::string::npos || nm.find("noruega") != std::string::npos ||
        nm.find("dinamarca") != std::string::npos) {
        return "Unión Nórdica";
    }
    return nullptr;
}

} // namespace

// ============================================================================
// AIContext
// ============================================================================

const char* AIContext::nation_name(std::uint8_t nid) const noexcept {
    if (world == nullptr || nid >= world->nations.size()) return "Desconocida";
    return world->nations[nid].name.empty() ? "Nación" : world->nations[nid].name.c_str();
}

const char* AIContext::province_name(std::uint16_t pid) const noexcept {
    if (world == nullptr || pid >= world->provinces.size()) return "Alta mar";
    return world->provinces[pid].name.empty() ? "Provincia" : world->provinces[pid].name.c_str();
}

std::uint16_t AIContext::capital_province(std::uint8_t nid) const noexcept {
    if (world == nullptr || nid >= world->nations.size()) return world::kNoProvince;
    const std::uint16_t anchor = world->nations[nid].anchor_province_id;
    if (anchor < world->provinces.size() && world->provinces[anchor].nation_id == nid) {
        return anchor;
    }
    for (const world::Province& p : world->provinces) {
        if (p.nation_id == nid) return p.id;
    }
    return world::kNoProvince;
}

std::int32_t AIContext::own_total_strength() const noexcept {
    if (mil == nullptr) return 0;
    std::int32_t total = 0;
    for (const military::Army& a : mil->armies()) {
        if (a.is_alive() && a.owner_nation == nation_id) {
            total += army_power(*mil, a, false);
        }
    }
    return total;
}

std::int32_t AIContext::own_province_count() const noexcept {
    if (world == nullptr) return 0;
    std::int32_t count = 0;
    for (const world::Province& p : world->provinces) {
        if (p.nation_id == nation_id) ++count;
    }
    return count;
}

// ============================================================================
// PersonalitySystem
// ============================================================================

PersonalityWeights PersonalitySystem::base_weights_for(PersonalityType type) noexcept {
    PersonalityWeights w;
    switch (type) {
        case PersonalityType::Expansionist:
            w = {155, 85, 95, 125, 85, 130, 100, 125};
            break;
        case PersonalityType::Defensive:
            w = {60, 165, 110, 105, 125, 70, 115, 65};
            break;
        case PersonalityType::Industrial:
            w = {80, 115, 165, 85, 115, 85, 105, 75};
            break;
        case PersonalityType::Militarist:
            w = {130, 105, 80, 165, 75, 115, 110, 135};
            break;
        case PersonalityType::Diplomatic:
            w = {70, 110, 115, 80, 165, 85, 120, 70};
            break;
        case PersonalityType::Opportunist:
            w = {135, 90, 100, 110, 95, 165, 145, 130};
            break;
        case PersonalityType::Balanced:
        default:
            w = {100, 105, 110, 105, 110, 100, 105, 95};
            break;
    }
    return w;
}

void PersonalitySystem::set_profile(PersonalityType type) noexcept {
    type_ = type;
    weights_ = base_weights_for(type);
}

void PersonalitySystem::evolve(
    const EconomicPlan& econ_plan,
    const ThreatReport& threats,
    bool allow_drift) noexcept {
    if (!allow_drift) return;
    const PersonalityWeights base = base_weights_for(type_);
    auto drift = [](std::int32_t cur, std::int32_t target, std::int32_t base_v) noexcept {
        const std::int32_t step = (target > cur) ? 2 : ((target < cur) ? -2 : 0);
        return clamp_i32(cur + step, std::max(40, base_v - 35), std::min(190, base_v + 35));
    };

    const std::int32_t target_def = (threats.power_ratio_pct < 80 || threats.capital_in_danger) ? base.defense + 30 : base.defense;
    const std::int32_t target_eco = econ_plan.in_crisis ? base.economy + 30 : base.economy;
    const std::int32_t target_exp = econ_plan.in_crisis ? std::max(45, base.expansion - 25) : base.expansion;
    const std::int32_t target_dip = threats.two_front_risk ? base.diplomacy + 28 : base.diplomacy;

    weights_.defense = drift(weights_.defense, target_def, base.defense);
    weights_.economy = drift(weights_.economy, target_eco, base.economy);
    weights_.expansion = drift(weights_.expansion, target_exp, base.expansion);
    weights_.diplomacy = drift(weights_.diplomacy, target_dip, base.diplomacy);
}

// ============================================================================
// ThreatAssessment (estrictamente basado en niebla de guerra)
// ============================================================================

ThreatReport ThreatAssessment::evaluate(const AIContext& ctx) const {
    ThreatReport report;
    if (ctx.world == nullptr || ctx.mil == nullptr || ctx.diplo == nullptr || ctx.intel == nullptr) {
        last_report_ = report;
        return report;
    }

    const NationIntelView* view = ctx.intel->nation_view(ctx.nation_id);
    if (view == nullptr) {
        last_report_ = report;
        return report;
    }

    const std::uint16_t capital = ctx.capital_province(ctx.nation_id);
    report.own_total_strength = ctx.own_total_strength();
    report.active_war_fronts = static_cast<std::int32_t>(ctx.diplo->count_active_wars(ctx.nation_id));

    std::int32_t highest_rival_score = 0;
    std::int32_t highest_border_score = 0;
    std::array<bool, kMaxAINations> threatening_nations = {};

    // Fuerza enemiga conocida (jamás consulta ejércitos ocultos directamente).
    for (std::size_t nid = 0; nid < ctx.world->nations.size() && nid < kMaxAINations; ++nid) {
        if (nid == ctx.nation_id) continue;
        const auto other = static_cast<std::uint8_t>(nid);
        const ForeignNationIntel& fi = view->nations[nid];
        const auto& rel = ctx.diplo->relation(ctx.nation_id, other);
        const bool is_war = (rel.state == DiplomaticState::War);
        const bool is_hostile = is_war || rel.opinion < -15 || fi.war_prep_score >= 30;
        if (is_war || (is_hostile && rel.shared_borders > 0)) {
            report.known_enemy_total_strength += fi.estimated_total_strength;
            const std::int32_t rival_score =
                fi.estimated_total_strength + (is_war ? 120 : 0) + (rel.shared_borders > 0 ? 40 : 0) - rel.opinion;
            if (rival_score > highest_rival_score) {
                highest_rival_score = rival_score;
                report.primary_rival = other;
            }
        }
    }

    // Pre-índice O(P + A) de guarnición propia por provincia (evita bucle anidado sobre todos los ejércitos).
    const std::size_t p_count = ctx.world->provinces.size();
    std::vector<std::int32_t> own_garrison_by_prov(p_count, 0);
    for (const military::Army& a : ctx.mil->armies()) {
        if (a.is_alive() && a.owner_nation == ctx.nation_id &&
            a.location_province < p_count && a.domain == military::UnitDomain::Land) {
            own_garrison_by_prov[a.location_province] += army_power(*ctx.mil, a, false);
        }
    }
    const std::int32_t campaign_day = std::max<std::int32_t>(
        1, static_cast<std::int32_t>(ctx.now / simulation::kSecondsPerDay) + 1);
    const std::int32_t unknown_base_floor = std::clamp(3 + campaign_day / 3, 4, 10);

    // Evaluar provincias fronterizas y costeras propias.
    bool any_threatening_nation = false;
    for (const world::Province& p : ctx.world->provinces) {
        if (p.nation_id != ctx.nation_id) continue;
        const std::int32_t own_garrison = own_garrison_by_prov[p.id];

        for (const world::ProvinceNeighbor& nb : p.neighbors) {
            if (nb.province_id >= p_count) continue;
            const world::Province& np = ctx.world->provinces[nb.province_id];
            if (np.nation_id == ctx.nation_id || np.nation_id >= kMaxAINations) continue;
            if (ctx.diplo->are_allied(ctx.nation_id, np.nation_id)) continue;

            const ProvinceIntel& pi = view->provinces[np.id];
            const auto& rel = ctx.diplo->relation(ctx.nation_id, np.nation_id);
            const bool is_war = (rel.state == DiplomaticState::War);
            const bool observed = (pi.level != KnowledgeLevel::Unknown && pi.confidence_pct >= 50);
            const std::int32_t fort_lvl = (ctx.pm != nullptr)
                ? static_cast<std::int32_t>(ctx.pm->building_level(np.id, province::BuildingType::Fortress))
                : 0;
            // En niebla de guerra o fortaleza Nv2+ oculta, jamás asumir fuerza enemiga = 0.
            const std::int32_t concealed_floor = unknown_base_floor + (fort_lvl >= 2 ? 4 : 0) + (is_war ? 3 : 0);
            const std::int32_t enemy_str = (observed && fort_lvl < 2)
                ? pi.estimated_strength
                : std::max(pi.estimated_strength, concealed_floor);

            std::int32_t score = is_war ? 45 : 12;
            score += (rel.opinion < 0) ? (-rel.opinion / 4) : 0;
            if (enemy_str > own_garrison) {
                score += clamp_i32((enemy_str - own_garrison) / 3, 0, 40);
            }
            if (p.id == capital) {
                score += 20;
                if ((is_war && (enemy_str * 2 >= own_garrison || own_garrison < 12)) ||
                    enemy_str > own_garrison) {
                    report.capital_in_danger = true;
                }
            }
            score = clamp_i32(score, 0, 100);

            if (is_war || score >= 48) {
                threatening_nations[np.nation_id] = true;
                any_threatening_nation = true;
            }

            BorderThreat bt;
            bt.own_province = p.id;
            bt.enemy_province = np.id;
            bt.enemy_nation = np.nation_id;
            bt.known_enemy_strength = enemy_str;
            bt.own_garrison_strength = own_garrison;
            bt.threat_score = score;
            bt.is_coastal = p.is_coastal;
            bt.is_capital_adjacent = (p.id == capital);
            bt.enemy_observed = observed && (fort_lvl < 2);
            report.borders.push_back(bt);

            if (score > highest_border_score) {
                highest_border_score = score;
                report.most_threatened_province = p.id;
            }
        }

        // Detección real de amenaza costera de desembarco (sin falso positivo por std::array::empty()).
        if (p.is_coastal) {
            const bool is_port = (ctx.mil->naval_graph().primary_port_for_province(p.id) != military::kInvalidNavalNode);
            const bool key_coast = (p.id == capital || is_port);
            if (key_coast && own_garrison < 6 && (report.active_war_fronts > 0 || any_threatening_nation)) {
                if (p.id == capital || own_garrison < 3) {
                    report.coastal_landing_threat = true;
                }
            }
            if (own_garrison < 4 && (p.id == capital || is_port) && report.most_threatened_province == world::kNoProvince) {
                report.most_threatened_province = p.id;
            }
        }
    }

    // Comprobar si hay flotas enemigas o rivales observadas cerca de nuestras costas
    for (const ObservedArmyContact& c : view->observed_contacts) {
        if (c.domain == military::UnitDomain::Naval && c.owner_nation != ctx.nation_id &&
            c.owner_nation < kMaxAINations && c.confidence_pct >= 30) {
            const auto& crel = ctx.diplo->relation(ctx.nation_id, c.owner_nation);
            if (crel.state == DiplomaticState::War || crel.opinion <= -15) {
                report.coastal_landing_threat = true;
                if (c.province_id < ctx.world->provinces.size()) {
                    float best_d = 999999.0f;
                    for (const world::Province& pr : ctx.world->provinces) {
                        if (pr.nation_id != ctx.nation_id || !pr.is_coastal) continue;
                        const float d = province_dist_px_local(*ctx.world, pr.id, c.province_id);
                        if (d < best_d) {
                            best_d = d;
                            if (highest_border_score < 60) {
                                report.most_threatened_province = pr.id;
                            }
                        }
                    }
                }
                break;
            }
        }
    }

    std::int32_t front_nations = 0;
    for (bool f : threatening_nations) {
        if (f) ++front_nations;
    }
    report.two_front_risk = (front_nations >= 2) || (report.active_war_fronts >= 2);
    report.total_threat_score = clamp_i32(highest_border_score, 0, 100);

    if (report.known_enemy_total_strength > 0) {
        report.power_ratio_pct = clamp_i32(
            (report.own_total_strength * 100) / std::max(1, report.known_enemy_total_strength), 10, 500);
    } else {
        report.power_ratio_pct = (report.own_total_strength > 0) ? 180 : 100;
    }

    last_report_ = report;
    return report;
}

// ============================================================================
// GoalManager
// ============================================================================

void GoalManager::upsert_goal(
    GoalType type,
    std::int32_t score,
    std::uint8_t target_nation,
    std::uint16_t target_province,
    economy::ResourceId res,
    simulation::WorldTime now,
    const char* reason_es) {
    for (StrategicGoal& g : goals_) {
        if (g.type == type && g.status == GoalStatus::Active) {
            g.priority_score = score;
            g.target_nation = target_nation;
            g.target_province = target_province;
            g.target_resource = res;
            g.last_eval_time = now;
            std::snprintf(g.reason, sizeof(g.reason), "%s", reason_es);
            return;
        }
    }
    StrategicGoal g;
    g.goal_id = next_goal_id_++;
    g.type = type;
    g.status = GoalStatus::Active;
    g.priority_score = score;
    g.target_nation = target_nation;
    g.target_province = target_province;
    g.target_resource = res;
    g.created_time = now;
    g.last_eval_time = now;
    std::snprintf(g.reason, sizeof(g.reason), "%s", reason_es);
    goals_.push_back(g);
}

void GoalManager::update_goals(
    const AIContext& ctx,
    const PersonalityWeights& weights,
    const EconomicPlan& econ_plan,
    const ThreatReport& threats,
    const DoctrineManager& doctrine) {
    // Limpiar objetivos antiguos y reevaluar según la realidad actual.
    goals_.clear();

    const bool has_sup = threats.power_ratio_pct >= ctx.config->offensive_power_ratio_pct;
    const auto dc = build_doctrine_ctx(ctx, econ_plan, threats, has_sup);

    if (econ_plan.in_crisis || econ_plan.deficit_money || econ_plan.deficit_food) {
        const auto adv = doctrine.evaluate_context(DoctrineCategory::Economy, dc);
        const std::int32_t score = clamp_i32((85 * weights.economy) / 100 + adv.total_modifier, 10, 200);
        upsert_goal(GoalType::AvoidEconomicCrisis, score, world::kNoNation, econ_plan.key_economic_province,
                    econ_plan.scarce_resource, ctx.now,
                    "Déficit o reservas bajas exigen estabilizar la economía");
    }

    if (econ_plan.deficit_food || econ_plan.deficit_iron || econ_plan.deficit_oil || econ_plan.deficit_coal) {
        const std::int32_t score = clamp_i32((68 * weights.economy) / 100, 10, 180);
        upsert_goal(GoalType::SecureScarceResource, score, threats.primary_rival, world::kNoProvince,
                    econ_plan.scarce_resource, ctx.now,
                    "Recurso estratégico escaso limita el crecimiento nacional");
    }

    if (threats.capital_in_danger || threats.total_threat_score >= 55) {
        const auto adv = doctrine.evaluate_context(DoctrineCategory::Defense, dc);
        const std::int32_t score = clamp_i32((90 * weights.defense) / 100 + adv.total_modifier, 15, 220);
        upsert_goal(GoalType::DefendStrategicProvince, score, threats.primary_rival,
                    threats.most_threatened_province, economy::ResourceId::Food, ctx.now,
                    "Capital o provincia estratégica bajo amenaza directa");
    }

    if (!threats.borders.empty() && threats.total_threat_score >= 30) {
        const std::int32_t score = clamp_i32((64 * weights.defense) / 100, 10, 175);
        upsert_goal(GoalType::ReinforceVulnerableBorder, score, threats.primary_rival,
                    threats.most_threatened_province, economy::ResourceId::Food, ctx.now,
                    "Cobertura fronteriza insuficiente ante vecinos activos");
    }

    if (threats.two_front_risk) {
        const auto adv = doctrine.evaluate_context(DoctrineCategory::Diplomacy, dc);
        const std::int32_t score = clamp_i32((84 * weights.diplomacy) / 100 + adv.total_modifier, 15, 210);
        upsert_goal(GoalType::AvoidTwoFrontWar, score, threats.primary_rival, world::kNoProvince,
                    economy::ResourceId::Money, ctx.now,
                    "Riesgo de guerra simultánea en dos frentes");
    }

    if (threats.power_ratio_pct < 90 || ctx.diplo->count_allies(ctx.nation_id) == 0U) {
        const std::int32_t score = clamp_i32((58 * weights.diplomacy) / 100, 10, 165);
        upsert_goal(GoalType::SeekAlly, score, world::kNoNation, world::kNoProvince,
                    economy::ResourceId::Money, ctx.now,
                    "Buscar respaldo diplomático para equilibrar el poder regional");
    }

    if (has_sup && !econ_plan.in_crisis && !threats.two_front_risk) {
        const auto adv = doctrine.evaluate_context(DoctrineCategory::Offense, dc);
        const std::int32_t score = clamp_i32((72 * weights.expansion) / 100 + adv.total_modifier, 10, 195);
        upsert_goal(GoalType::ConquerImportantRegion, score, threats.primary_rival, world::kNoProvince,
                    economy::ResourceId::Food, ctx.now,
                    "Superioridad militar y solvencia permiten evaluar ofensiva");
    }

    if (threats.active_war_fronts > 0 && threats.primary_rival != world::kNoNation) {
        const std::int32_t score = clamp_i32((78 * weights.military) / 100, 15, 200);
        upsert_goal(GoalType::EliminateMilitaryThreat, score, threats.primary_rival, world::kNoProvince,
                    economy::ResourceId::Iron, ctx.now,
                    "Guerra activa requiere neutralizar la capacidad rival");
    }

    if (threats.own_total_strength < 12) {
        upsert_goal(GoalType::RecoverFromDefeat, 92, world::kNoNation, ctx.capital_province(ctx.nation_id),
                    economy::ResourceId::Food, ctx.now,
                    "Fuerza militar debilitada: reorganizar y reconstruir tropas");
    }

    // Impulso de cierre de campaña hacia el 100% del mapa (victoria individual o de coalición).
    if (ctx.world != nullptr && !ctx.world->provinces.empty() && !econ_plan.in_crisis) {
        std::int32_t bloc_provs = 0;
        const auto* my_col = (ctx.victory != nullptr && ctx.victory->is_initialized())
                               ? ctx.victory->nation_coalition(ctx.nation_id)
                               : nullptr;
        for (const world::Province& pr : ctx.world->provinces) {
            if (pr.nation_id == ctx.nation_id) {
                ++bloc_provs;
            } else if (my_col != nullptr && ctx.victory->nation_coalition(pr.nation_id) == my_col) {
                ++bloc_provs;
            }
        }
        const std::int32_t total_provs = static_cast<std::int32_t>(ctx.world->provinces.size());
        const std::int32_t bloc_pct = (bloc_provs * 100) / std::max(1, total_provs);
        if (bloc_pct >= 35 && bloc_pct < 100 && has_sup) {
            const std::int32_t sweep_score = clamp_i32(80 + (bloc_pct / 4), 80, 130);
            upsert_goal(GoalType::ConquerImportantRegion, sweep_score, threats.primary_rival,
                        world::kNoProvince, economy::ResourceId::Iron, ctx.now,
                        "Avanzar hacia el control total del 100% del mapa");
        }
    }

    std::sort(goals_.begin(), goals_.end(), [](const StrategicGoal& a, const StrategicGoal& b) {
        return a.priority_score > b.priority_score;
    });
}

const StrategicGoal* GoalManager::primary_goal() const noexcept {
    if (goals_.empty()) return nullptr;
    return &goals_[0];
}

// ============================================================================
// DecisionEngine
// ============================================================================

int DecisionEngine::choose_best(
    std::uint8_t nation_id,
    simulation::WorldTime now,
    const std::vector<DecisionOption>& options,
    const char* error_note) noexcept {
    if (options.empty()) return -1;
    int best_idx = 0;
    std::int32_t best_score = options[0].total_score;
    for (std::size_t i = 1; i < options.size(); ++i) {
        if (options[i].total_score > best_score) {
            best_score = options[i].total_score;
            best_idx = static_cast<int>(i);
        }
    }
    const DecisionOption& win = options[static_cast<std::size_t>(best_idx)];
    std::string rejected;
    for (std::size_t i = 0; i < options.size(); ++i) {
        if (static_cast<int>(i) == best_idx) continue;
        if (!rejected.empty()) rejected += "; ";
        rejected += options[i].label + " (" + std::to_string(options[i].total_score) + " < " +
                    std::to_string(win.total_score) + ")";
        if (rejected.size() > 110U) break;
    }
    record_detailed(nation_id, now, win.domain.c_str(), win.total_score,
                    static_cast<std::int32_t>(options.size()),
                    win.doctrine_used.c_str(),
                    "Evaluación periódica de postura nacional",
                    win.label.c_str(),
                    win.reason_es.c_str(),
                    rejected.empty() ? "Sin alternativas competidoras" : rejected.c_str(),
                    error_note);
    return best_idx;
}

void DecisionEngine::record_direct(
    std::uint8_t nation_id,
    simulation::WorldTime now,
    const char* category,
    std::int32_t score,
    std::int32_t alternatives,
    const char* doctrine_ref,
    const char* summary,
    const char* error_note) noexcept {
    record_detailed(nation_id, now, category, score, alternatives, doctrine_ref,
                    "", category, summary, "", error_note);
}

void DecisionEngine::record_detailed(
    std::uint8_t nation_id,
    simulation::WorldTime now,
    const char* category,
    std::int32_t score,
    std::int32_t alternatives,
    const char* doctrine_ref,
    const char* detected,
    const char* objective,
    const char* action_executed,
    const char* rejected_reason,
    const char* error_note) noexcept {
    AIDecisionRecord& rec = log_[log_head_];
    rec = AIDecisionRecord{};
    rec.world_time = now;
    rec.nation_id = nation_id;
    rec.winning_score = score;
    rec.alternatives_evaluated = alternatives;
    std::snprintf(rec.category, sizeof(rec.category), "%s", category ? category : "Estrategia");
    std::snprintf(rec.doctrine_ref, sizeof(rec.doctrine_ref), "%s",
                  (doctrine_ref && doctrine_ref[0]) ? doctrine_ref : "Evaluación heurística");
    std::snprintf(rec.action_summary, sizeof(rec.action_summary), "%s", action_executed ? action_executed : "");
    std::snprintf(rec.detected, sizeof(rec.detected), "%s", detected ? detected : "");
    std::snprintf(rec.objective, sizeof(rec.objective), "%s", objective ? objective : "");
    std::snprintf(rec.rejected_reason, sizeof(rec.rejected_reason), "%s", rejected_reason ? rejected_reason : "");
    if (error_note && error_note[0]) {
        std::snprintf(rec.error_note, sizeof(rec.error_note), "%s", error_note);
    }
    log_head_ = (log_head_ + 1U) % kDecisionLogCapacity;
    if (log_count_ < kDecisionLogCapacity) {
        ++log_count_;
    }
}

const AIDecisionRecord* DecisionEngine::recent(std::size_t reverse_index) const noexcept {
    if (reverse_index >= log_count_) return nullptr;
    const std::size_t idx =
        (log_head_ + kDecisionLogCapacity - 1U - reverse_index) % kDecisionLogCapacity;
    return &log_[idx];
}

// ============================================================================
// StrategicPlanner
// ============================================================================

Campaign* StrategicPlanner::create_or_update_campaign(
    CampaignKind kind,
    std::uint8_t target_nation,
    std::uint16_t target_province,
    std::uint16_t staging_province,
    std::int32_t required_strength,
    std::int32_t estimated_risk_pct,
    bool is_amphibious,
    simulation::WorldTime now,
    const char* start_cond,
    const char* cancel_cond,
    const char* risk_summary) {
    for (Campaign& c : campaigns_) {
        if (c.status != CampaignStatus::Completed && c.status != CampaignStatus::Cancelled &&
            c.kind == kind && c.target_province == target_province) {
            c.required_strength = required_strength;
            c.estimated_risk_pct = estimated_risk_pct;
            c.last_update_time = now;
            return &c;
        }
    }
    if (campaigns_.size() >= kMaxCampaignsPerNation) {
        // Reutilizar hueco terminado/cancelado
        campaigns_.erase(
            std::remove_if(campaigns_.begin(), campaigns_.end(), [](const Campaign& c) {
                return c.status == CampaignStatus::Completed || c.status == CampaignStatus::Cancelled;
            }),
            campaigns_.end());
        if (campaigns_.size() >= kMaxCampaignsPerNation) {
            return nullptr;
        }
    }
    Campaign c;
    c.campaign_id = next_campaign_id_++;
    c.kind = kind;
    c.status = CampaignStatus::Planning;
    c.target_nation = target_nation;
    c.target_province = target_province;
    c.staging_province = staging_province;
    c.required_strength = required_strength;
    c.estimated_risk_pct = estimated_risk_pct;
    c.is_amphibious = is_amphibious;
    c.started_time = now;
    c.last_update_time = now;
    std::snprintf(c.start_condition, sizeof(c.start_condition), "%s", start_cond ? start_cond : "Fuerza suficiente");
    std::snprintf(c.cancel_condition, sizeof(c.cancel_condition), "%s", cancel_cond ? cancel_cond : "Pérdida de ventaja o paz");
    std::snprintf(c.risk_summary, sizeof(c.risk_summary), "%s", risk_summary ? risk_summary : "Riesgo evaluado");
    campaigns_.push_back(c);
    ++campaigns_created_;
    return &campaigns_.back();
}

void StrategicPlanner::prune_and_validate(const AIContext& ctx, std::int32_t& out_cancelled_count) {
    if (ctx.world == nullptr || ctx.diplo == nullptr) return;
    for (Campaign& c : campaigns_) {
        if (c.status == CampaignStatus::Completed || c.status == CampaignStatus::Cancelled) {
            continue;
        }
        if (c.kind == CampaignKind::ProvinceOffensive || c.kind == CampaignKind::AmphibiousInvasion) {
            if (c.target_province < ctx.world->provinces.size() &&
                ctx.world->provinces[c.target_province].nation_id == ctx.nation_id) {
                c.status = CampaignStatus::Completed;
                continue;
            }
            if (c.target_nation != world::kNoNation && !ctx.diplo->is_at_war(ctx.nation_id, c.target_nation)) {
                c.status = CampaignStatus::Cancelled;
                ++campaigns_cancelled_;
                ++out_cancelled_count;
                continue;
            }
            if (c.estimated_risk_pct > 82) {
                c.status = CampaignStatus::Cancelled;
                ++campaigns_cancelled_;
                ++out_cancelled_count;
                continue;
            }
        }
    }
    if (campaigns_.size() > kMaxCampaignsPerNation) {
        campaigns_.erase(
            std::remove_if(campaigns_.begin(), campaigns_.end(), [](const Campaign& c) {
                return c.status == CampaignStatus::Completed || c.status == CampaignStatus::Cancelled;
            }),
            campaigns_.end());
    }
}

std::uint32_t StrategicPlanner::active_count() const noexcept {
    std::uint32_t n = 0U;
    for (const Campaign& c : campaigns_) {
        if (c.status == CampaignStatus::Planning ||
            c.status == CampaignStatus::Gathering ||
            c.status == CampaignStatus::Executing) {
            ++n;
        }
    }
    return n;
}

// ============================================================================
// EconomicAI
// ============================================================================

EconomicPlan EconomicAI::analyze(const AIContext& ctx, SliderHysteresisState* hyst) const {
    EconomicPlan plan;
    if (ctx.econ == nullptr || ctx.world == nullptr) {
        last_plan_ = plan;
        return plan;
    }
    const auto* ne = ctx.econ->nation_economy(ctx.nation_id);
    if (ne == nullptr) {
        last_plan_ = plan;
        return plan;
    }

    const std::size_t idx_grain = static_cast<std::size_t>(economy::ResourceId::Grain);
    const std::size_t idx_fish = static_cast<std::size_t>(economy::ResourceId::Fish);
    const std::size_t idx_wood = static_cast<std::size_t>(economy::ResourceId::Wood);
    const std::size_t idx_iron = static_cast<std::size_t>(economy::ResourceId::Iron);
    const std::size_t idx_coal = static_cast<std::size_t>(economy::ResourceId::Coal);
    const std::size_t idx_oil = static_cast<std::size_t>(economy::ResourceId::Oil);
    const std::size_t idx_gas = static_cast<std::size_t>(economy::ResourceId::Gas);
    const std::size_t idx_money = static_cast<std::size_t>(economy::ResourceId::Money);

    const auto& grain = ne->resources[idx_grain];
    const auto& fish = ne->resources[idx_fish];
    const auto& wood = ne->resources[idx_wood];
    const auto& iron = ne->resources[idx_iron];
    const auto& coal = ne->resources[idx_coal];
    const auto& oil = ne->resources[idx_oil];
    const auto& gas = ne->resources[idx_gas];
    const auto& money = ne->resources[idx_money];

    // Copiar previsiones de 7 y 30 días y días hasta agotamiento por recurso.
    plan.daily_balance = ne->balance;
    plan.forecast_7d_money = ne->forecast.forecast_7d_money;
    plan.forecast_30d_money = ne->forecast.forecast_30d_money;
    plan.forecast_7d_food = ne->forecast.forecast_7d_stock[idx_grain] + ne->forecast.forecast_7d_stock[idx_fish];
    plan.forecast_30d_food = ne->forecast.forecast_30d_stock[idx_grain] + ne->forecast.forecast_30d_stock[idx_fish];
    plan.days_until_money_depletion = ne->forecast.days_until_depletion[idx_money];
    plan.min_days_until_any_depletion = -1;

    const std::int64_t food_stock = grain.stock + fish.stock;
    const std::int64_t food_net = grain.net_variation + fish.net_variation;
    if (food_net < 0) {
        plan.days_until_food_depletion = static_cast<std::int32_t>(
            std::min<std::int64_t>(9999LL, food_stock / (-food_net)));
    } else {
        plan.days_until_food_depletion = -1;
    }

    for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
        const auto& lg = ne->resources[r];
        plan.forecast_7d_stock[r] = ne->forecast.forecast_7d_stock[r];
        plan.forecast_30d_stock[r] = ne->forecast.forecast_30d_stock[r];
        const std::int32_t d_dep = ne->forecast.days_until_depletion[r];
        plan.days_until_depletion[r] = d_dep;
        if (d_dep >= 0 && (plan.min_days_until_any_depletion < 0 || d_dep < plan.min_days_until_any_depletion)) {
            plan.min_days_until_any_depletion = d_dep;
        }

        const std::int64_t cons = std::max<std::int64_t>(1LL, lg.consumption);
        const std::int64_t min_target = (r == idx_money)
            ? std::max<std::int64_t>(ctx.config->min_money_reserve, ne->forecast.minimum_reserve_target[r])
            : ne->forecast.minimum_reserve_target[r];
        if (lg.consecutive_shortages > 0U || (d_dep >= 0 && d_dep <= 7) || lg.stock < (min_target / 2)) {
            plan.resource_priority[r] = ResourcePriority::Critical;
        } else if ((d_dep >= 0 && d_dep <= 21) || lg.stock < min_target || lg.net_variation < 0) {
            plan.resource_priority[r] = ResourcePriority::High;
        } else if (lg.net_variation > 0 && lg.stock > cons * 12LL &&
                   lg.stock > min_target * 2LL) {
            plan.resource_priority[r] = ResourcePriority::Surplus;
        } else {
            plan.resource_priority[r] = ResourcePriority::Normal;
        }
    }

    // Detectar déficits reales y anticipados (7/30 días).
    const std::int64_t min_food = ctx.config->min_food_reserve;
    plan.deficit_food = (food_stock < min_food) ||
                        (plan.days_until_food_depletion >= 0 && plan.days_until_food_depletion <= 20) ||
                        (grain.net_variation < 0 && ne->forecast.days_until_depletion[idx_grain] >= 0 &&
                         ne->forecast.days_until_depletion[idx_grain] <= 12) ||
                        (fish.net_variation < 0 && ne->forecast.days_until_depletion[idx_fish] >= 0 &&
                         ne->forecast.days_until_depletion[idx_fish] <= 12);
    plan.deficit_wood = (wood.stock < 40) ||
                        (plan.days_until_depletion[idx_wood] >= 0 && plan.days_until_depletion[idx_wood] <= 20);
    plan.deficit_iron = (iron.stock < 35) ||
                        (plan.days_until_depletion[idx_iron] >= 0 && plan.days_until_depletion[idx_iron] <= 20);
    plan.deficit_coal = (coal.stock < 35) ||
                        (plan.days_until_depletion[idx_coal] >= 0 && plan.days_until_depletion[idx_coal] <= 20);
    plan.deficit_oil = (oil.stock < 15) ||
                       (plan.days_until_depletion[idx_oil] >= 0 && plan.days_until_depletion[idx_oil] <= 20);
    plan.deficit_gas = (gas.stock < 15) ||
                       (plan.days_until_depletion[idx_gas] >= 0 && plan.days_until_depletion[idx_gas] <= 20);
    plan.deficit_money = (ne->balance < 0) ||
                         (money.stock < ctx.config->min_money_reserve) ||
                         (plan.days_until_money_depletion >= 0 && plan.days_until_money_depletion <= 30);

    const std::int64_t mil_money = ne->military_upkeep[idx_money];
    const std::int64_t bld_money = ne->building_upkeep[idx_money];
    const std::int64_t inc = std::max<std::int64_t>(1LL, ne->income);
    plan.upkeep_to_income_pct = static_cast<std::int32_t>(std::min<std::int64_t>(300LL, (mil_money * 100LL) / inc));
    plan.building_upkeep_to_income_pct = static_cast<std::int32_t>(std::min<std::int64_t>(300LL, (bld_money * 100LL) / inc));
    plan.total_expense_to_income_pct = static_cast<std::int32_t>(std::min<std::int64_t>(400LL, (ne->expenses * 100LL) / inc));
    plan.corruption_pct = ne->budget.corruption_pct;

    // Contar reclutamientos pendientes propios.
    if (ctx.mil != nullptr) {
        for (const military::ProductionOrder& ord : ctx.mil->production_orders()) {
            if (ord.nation_id == ctx.nation_id) {
                ++plan.pending_recruitment_count;
            }
        }
    }

    // Provincia clave y moral media provincial (también detecta lastre de ocupación).
    std::int64_t best_val = -1;
    std::int64_t morale_sum = 0;
    std::int32_t prov_count = 0;
    std::int32_t low_morale_provs = 0;
    for (const world::Province& p : ctx.world->provinces) {
        if (p.nation_id != ctx.nation_id) continue;
        ++prov_count;
        if (const auto* pe = ctx.econ->province_economy(p.id)) {
            const std::int64_t val = pe->effective_production + pe->tax_income;
            if (val > best_val) {
                best_val = val;
                plan.key_economic_province = p.id;
            }
        }
        if (ctx.pm != nullptr) {
            if (const auto* ps = ctx.pm->province_state(p.id)) {
                morale_sum += ps->morale;
                if (ps->morale < 55) {
                    ++low_morale_provs;
                }
            }
        }
    }
    if (prov_count > 0 && ctx.pm != nullptr) {
        plan.morale_avg_pct = static_cast<std::int32_t>(morale_sum / prov_count);
    } else {
        plan.morale_avg_pct = 85;
    }

    // Diagnóstico explícito de causas raíz del déficit (Prompt 20 §3).
    plan.cause_initial_low_cash = (money.stock < ctx.config->min_money_reserve && ne->balance >= 0);
    plan.cause_excess_mil_upkeep = (plan.upkeep_to_income_pct > ctx.config->max_upkeep_to_income_pct) ||
                                   (ne->balance < 0 && mil_money > (ne->expenses * 45LL) / 100LL);
    plan.cause_excess_bld_upkeep = (plan.building_upkeep_to_income_pct > 30) ||
                                   (ne->balance < 0 && bld_money > (ne->expenses * 25LL) / 100LL);
    plan.cause_pending_recruitment = (plan.pending_recruitment_count > 0 && (ne->balance < 0 || money.stock < ctx.config->min_money_reserve));
    plan.cause_occupation_drag = (low_morale_provs > 0 && prov_count > 0 && low_morale_provs * 3 >= prov_count);
    plan.cause_resource_shortage_drag = (ne->shortage_prod_penalty_pct > 0 || ne->any_shortage);
    plan.cause_overexpansion_corruption = (ne->budget.corruption_pct >= 10);
    plan.cause_low_income = (ne->balance < 0 && !plan.cause_excess_mil_upkeep && !plan.cause_excess_bld_upkeep);

    // Máquina de estados finitos fiscal con histéresis (evita alternancia brusca).
    const bool insolvent_now = (money.stock == 0 && ne->balance < 0) ||
                               ne->forecast.insolvency_risk == economy::InsolvencyRisk::Insolvent;
    const bool money_crisis = (plan.days_until_money_depletion >= 0 && plan.days_until_money_depletion <= 7) ||
                              (money.stock < ctx.config->min_money_reserve / 2 && ne->balance < 0) ||
                              (ne->money_deficit_streak >= 3U);
    const bool food_crisis = (food_stock < min_food / 2) ||
                             (plan.days_until_food_depletion >= 0 && plan.days_until_food_depletion <= 7);
    std::int32_t shortage_resources = 0;
    for (std::size_t r = 0; r < economy::kTradableResourceCount; ++r) {
        if (ne->resources[r].consecutive_shortages > 0U) {
            ++shortage_resources;
        }
    }
    const bool severe_shortage = (shortage_resources >= 2) ||
                                 (ne->shortage_prod_penalty_pct >= 15) ||
                                 (plan.upkeep_to_income_pct > ctx.config->max_upkeep_to_income_pct + 15);
    const bool active_deficit = (ne->balance < 0) ||
                                (money.stock < ctx.config->min_money_reserve) ||
                                (plan.days_until_money_depletion >= 0 && plan.days_until_money_depletion <= 15);
    const EnergyPoolStatus en_st = eval_energy_pool(ne);
    const bool early_warning = (plan.days_until_money_depletion >= 0 && plan.days_until_money_depletion <= 30) ||
                               (plan.days_until_food_depletion >= 0 && plan.days_until_food_depletion <= 30) ||
                               plan.deficit_food ||
                               plan.deficit_coal || plan.deficit_oil || plan.deficit_gas ||
                               en_st.low ||
                               (shortage_resources == 1) ||
                               (plan.upkeep_to_income_pct > ctx.config->max_upkeep_to_income_pct - 10);

    FiscalState target_state = FiscalState::Healthy;
    if (insolvent_now) {
        target_state = FiscalState::Insolvent;
    } else if (money_crisis || food_crisis || en_st.critical || severe_shortage) {
        target_state = FiscalState::Crisis;
    } else if (active_deficit) {
        target_state = FiscalState::Austerity;
    } else if (early_warning) {
        target_state = FiscalState::Caution;
    } else {
        target_state = FiscalState::Healthy;
    }

    if (hyst != nullptr) {
        const FiscalState prev = hyst->last_fiscal_state;
        if ((prev == FiscalState::Austerity || prev == FiscalState::Crisis || prev == FiscalState::Insolvent) &&
            target_state == FiscalState::Healthy && hyst->consecutive_positive_evals < 2) {
            target_state = FiscalState::Recovering;
        }
        plan.fiscal_state = target_state;
    } else {
        plan.fiscal_state = target_state;
    }

    plan.in_crisis = (plan.fiscal_state == FiscalState::Crisis ||
                      plan.fiscal_state == FiscalState::Insolvent ||
                      money.stock < ctx.config->min_money_reserve / 2 ||
                      food_stock < min_food / 2 ||
                      en_st.critical ||
                      plan.upkeep_to_income_pct > ctx.config->max_upkeep_to_income_pct + 15);

    plan.allow_recruitment = !plan.in_crisis &&
                             plan.fiscal_state != FiscalState::Austerity &&
                             !en_st.critical &&
                             ne->balance >= 5 &&
                             money.stock >= ctx.config->min_money_reserve &&
                             food_stock >= min_food &&
                             plan.upkeep_to_income_pct < ctx.config->max_upkeep_to_income_pct &&
                             (plan.days_until_money_depletion < 0 || plan.days_until_money_depletion > 20);

    // Identificar el recurso más escaso en términos de cobertura real (días).
    std::int32_t worst_score = 1000000;
    plan.scarce_resource = economy::ResourceId::Grain;
    for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
        const auto rid = static_cast<economy::ResourceId>(r);
        const auto& lg = ne->resources[r];
        std::int32_t cov_score = 10000;
        if (plan.days_until_depletion[r] >= 0) {
            cov_score = plan.days_until_depletion[r];
        } else {
            const std::int64_t norm = (r == idx_money) ? (lg.stock / 3LL) : lg.stock;
            cov_score = 1000 + static_cast<std::int32_t>(std::min<std::int64_t>(8000LL, norm));
        }
        if (lg.consecutive_shortages > 0U) {
            cov_score -= 500;
        }
        if (cov_score < worst_score) {
            worst_score = cov_score;
            plan.scarce_resource = rid;
        }
    }

    plan.reserve_ratio_pct = clamp_i32(
        static_cast<std::int32_t>((money.stock * 100LL) / std::max<std::int64_t>(1LL, ctx.config->min_money_reserve)),
        0, 300);

    std::snprintf(plan.summary, sizeof(plan.summary),
                  "%s | bal %+lld$/d | 30d %lld$ | mant. %d%% | escaso: %s",
                  fiscal_state_es(plan.fiscal_state),
                  static_cast<long long>(ne->balance),
                  static_cast<long long>(plan.forecast_30d_money),
                  plan.upkeep_to_income_pct,
                  economy::resource_name_es(plan.scarce_resource));
    last_plan_ = plan;
    return plan;
}

void EconomicAI::manage_sliders_with_hysteresis(
    const AIContext& ctx,
    const EconomicPlan& plan,
    SliderHysteresisState& hyst,
    DecisionEngine& decisions,
    EconomicActionStats& stats) {
    if (ctx.econ == nullptr || ctx.config == nullptr) return;
    const auto* ne = ctx.econ->nation_economy(ctx.nation_id);
    if (ne == nullptr) return;

    const std::int64_t cooldown = std::max<std::int64_t>(simulation::kSecondsPerDay * 2LL, ctx.config->slider_cooldown_seconds);

    auto days_cov = [&](std::size_t r) -> std::int32_t {
        if (ne->forecast.days_until_depletion[r] >= 0) return ne->forecast.days_until_depletion[r];
        const std::int64_t cons = std::max<std::int64_t>(1LL, ne->resources[r].consumption);
        return static_cast<std::int32_t>(std::min<std::int64_t>(180LL, ne->resources[r].stock / cons + 30LL));
    };

    // Estimar excedente exportable y déficit crítico usando reservas bilaterales y valoración interna.
    std::int64_t liquidatable_surplus_cash = 0;
    std::int64_t urgent_import_cost = 0;
    if (ctx.market != nullptr) {
        const auto actor_id = static_cast<std::uint16_t>(ctx.nation_id);
        for (std::size_t r = 0; r < economy::kTradableResourceCount; ++r) {
            const auto rid = static_cast<economy::ResourceId>(r);
            const std::int64_t unit_val = ctx.market->internal_unit_value_for(actor_id, rid);
            const std::int64_t avail = ctx.market->available_exportable_surplus(actor_id, rid);
            const std::int64_t stk = ne->resources[r].stock;
            const std::int64_t crit = ctx.market->actor_critical_reserve(actor_id, rid);
            if (avail > 0 && ne->resources[r].net_variation >= 0) {
                liquidatable_surplus_cash += std::min<std::int64_t>(avail, 20LL) * unit_val;
            } else if (stk < crit) {
                urgent_import_cost += std::min<std::int64_t>(crit - stk, 20LL) * unit_val;
            }
        }
    }

    // 1. Optimizador de mezcla alimentaria (Grano vs Pesca) con cobertura + mercado + bypass de emergencia (permite 0%).
    {
        const std::size_t idx_g = static_cast<std::size_t>(economy::ResourceId::Grain);
        const std::size_t idx_f = static_cast<std::size_t>(economy::ResourceId::Fish);
        const std::int64_t stock_g = ne->resources[idx_g].stock;
        const std::int64_t stock_f = ne->resources[idx_f].stock;
        const std::int64_t prod_g = ne->resources[idx_g].production;
        const std::int64_t prod_f = ne->resources[idx_f].production;
        const std::int32_t cov_g = days_cov(idx_g);
        const std::int32_t cov_f = days_cov(idx_f);
        const std::int32_t cur_g = ne->sliders.grain_share_pct;
        const std::int64_t tr_g = (ctx.market != nullptr)
            ? ctx.market->net_daily_trade_flow(static_cast<std::uint16_t>(ctx.nation_id), economy::ResourceId::Grain)
            : 0;
        const std::int64_t tr_f = (ctx.market != nullptr)
            ? ctx.market->net_daily_trade_flow(static_cast<std::uint16_t>(ctx.nation_id), economy::ResourceId::Fish)
            : 0;
        const bool g_dry = (stock_g <= 5 || (cov_g <= 2 && (prod_g + tr_g) <= 0));
        const bool f_dry = (stock_f <= 5 || (cov_f <= 2 && (prod_f + tr_f) <= 0));
        const bool food_emerg =
            (g_dry && cur_g > 0 && stock_f >= 25) ||
            (f_dry && cur_g < 100 && stock_g >= 25);

        if (food_emerg || (ctx.now - hyst.last_food_adjust_time) >= cooldown) {
            std::int32_t target_g = cur_g;
            if (g_dry && stock_f >= 25) {
                target_g = 0;
            } else if (f_dry && stock_g >= 25) {
                target_g = 100;
            } else if ((stock_g < 100 || cov_g < 18) && stock_f > stock_g + 80 && cov_f >= cov_g + 12 && cur_g > 10) {
                target_g = std::max(0, cur_g - 20);
            } else if ((stock_f < 100 || cov_f < 18) && stock_g > stock_f + 80 && cov_g >= cov_f + 12 && cur_g < 90) {
                target_g = std::min(100, cur_g + 20);
            } else if (stock_g >= 180 && stock_f >= 180 && cov_g >= 28 && cov_f >= 28 && (cur_g < 45 || cur_g > 55)) {
                target_g = (cur_g < 50) ? std::min(50, cur_g + 10) : std::max(50, cur_g - 10);
            }

            if (std::abs(target_g - cur_g) >= 10) {
                if (ctx.econ->set_food_consumption_slider(ctx.nation_id, target_g)) {
                    hyst.last_food_adjust_time = ctx.now;
                    ++stats.slider_adjustments;
                    char det[128], act[160];
                    std::snprintf(det, sizeof(det), "Alimento: Grano %lld/%dd, Pesca %lld/%dd",
                                  static_cast<long long>(stock_g), cov_g,
                                  static_cast<long long>(stock_f), cov_f);
                    std::snprintf(act, sizeof(act), "%s optimiza mezcla alimentaria a %d%% grano / %d%% pesca.",
                                  ctx.nation_name(ctx.nation_id), target_g, 100 - target_g);
                    decisions.record_detailed(ctx.nation_id, ctx.now, "Economía", food_emerg ? 92 : 72, 2,
                                              "Asistente Recurso-Fiscal (pool alimentario)",
                                              det, "Eliminar escasez usando alimento disponible",
                                              act, "Mantener cuota agotada provoca penalización de moral y producción");
                }
            }
        }
    }

    // 2. Optimizador de mezcla energética (Carbón / Petróleo / Gas) con puntuación de autonomía + mercado AS-EWMA.
    // Permite bajar a 0% cualquier combustible agotado o sin producción para erradicar penalizaciones artificiales.
    {
        const std::size_t idx_c = static_cast<std::size_t>(economy::ResourceId::Coal);
        const std::size_t idx_o = static_cast<std::size_t>(economy::ResourceId::Oil);
        const std::size_t idx_gs = static_cast<std::size_t>(economy::ResourceId::Gas);
        const std::array<std::size_t, 3> e_idx = {{idx_c, idx_o, idx_gs}};
        const std::array<economy::ResourceId, 3> e_rid = {{
            economy::ResourceId::Coal, economy::ResourceId::Oil, economy::ResourceId::Gas
        }};

        const std::int32_t cur_c = ne->sliders.coal_share_pct;
        const std::int32_t cur_o = ne->sliders.oil_share_pct;
        const std::int32_t cur_gs = 100 - cur_c - cur_o;
        const std::array<std::int32_t, 3> cur_share = {{cur_c, cur_o, cur_gs}};

        bool energy_emerg = false;
        std::array<std::int64_t, 3> autonomy = {{0, 0, 0}};
        std::int64_t total_autonomy = 0;
        std::int64_t total_energy_stock = 0;
        std::int64_t total_energy_prod = 0;
        std::int64_t total_energy_cons = 0;

        const std::int64_t max_energy_stock = std::max<std::int64_t>(
            {ne->resources[idx_c].stock, ne->resources[idx_o].stock, ne->resources[idx_gs].stock});
        const auto actor_id = static_cast<std::uint16_t>(ctx.nation_id);
        for (std::size_t i = 0; i < 3; ++i) {
            const auto& lg = ne->resources[e_idx[i]];
            total_energy_stock += lg.stock;
            total_energy_prod += lg.production;
            total_energy_cons += lg.consumption;
            const std::int32_t cov = days_cov(e_idx[i]);

            const std::int64_t dh_flow = (ctx.market != nullptr)
                ? ctx.market->net_daily_trade_flow(actor_id, e_rid[i])
                : 0;
            const std::int64_t eff_supply_rate = std::max<std::int64_t>(0LL, lg.production + dh_flow);
            const bool fuel_dry = (lg.stock <= 5 || (cov <= 2 && eff_supply_rate == 0));
            const bool keep_as_upkeep_buffer =
                (eff_supply_rate == 0 && lg.stock < 90 && max_energy_stock >= 120);
            if (fuel_dry && cur_share[i] > 0) {
                energy_emerg = true;
            }

            // Puntuación O(1): autonomía física (stock + producción + flujo bilateral DH) + señal del mercado.
            std::int64_t score = lg.stock * 2LL + eff_supply_rate * 18LL;
            if (fuel_dry || keep_as_upkeep_buffer) {
                score = 0;
            } else if (ctx.market != nullptr) {
                const std::int64_t imp = ctx.market->committed_daily_import(actor_id, e_rid[i]);
                const std::int64_t crit = ctx.market->actor_critical_reserve(actor_id, e_rid[i]);
                score += (imp > 0) ? 20LL : 0LL;
                if (lg.stock < crit) score -= 20LL;
                if (score < 1) score = 1;
            }
            autonomy[i] = std::max<std::int64_t>(0LL, score);
            total_autonomy += autonomy[i];
        }

        // Solo activar bypass de emergencia si existe al menos otro combustible con reserva real.
        energy_emerg = energy_emerg && (total_autonomy > 0);

        if (energy_emerg || (ctx.now - hyst.last_energy_adjust_time) >= cooldown) {
            std::int32_t new_c = cur_c;
            std::int32_t new_o = cur_o;
            std::int32_t new_gs = cur_gs;

            if (total_autonomy > 0) {
                // Cuota proporcional entera cuantizada en múltiplos de 10% (o 0% exacto si autonomy == 0).
                std::array<std::int32_t, 3> target = {{0, 0, 0}};
                std::int32_t sum_q = 0;
                std::size_t best_i = 0;
                for (std::size_t i = 0; i < 3; ++i) {
                    if (autonomy[i] > autonomy[best_i]) best_i = i;
                    if (autonomy[i] <= 0) {
                        target[i] = 0;
                    } else {
                        const std::int64_t raw = (autonomy[i] * 100LL) / total_autonomy;
                        target[i] = static_cast<std::int32_t>(((raw + 5LL) / 10LL) * 10LL);
                        if (target[i] == 0 && autonomy[i] * 10LL >= total_autonomy) {
                            target[i] = 10;
                        }
                    }
                    sum_q += target[i];
                }
                target[best_i] = std::clamp<std::int32_t>(target[best_i] + (100 - sum_q), 0, 100);
                // Normalización final estricta a 100%.
                const std::int32_t norm_diff = 100 - (target[0] + target[1] + target[2]);
                target[best_i] = std::clamp<std::int32_t>(target[best_i] + norm_diff, 0, 100);

                // Suavizar pasos en condiciones normales; saltar directo a 0% en emergencia.
                for (std::size_t i = 0; i < 3; ++i) {
                    if (autonomy[i] == 0 && cur_share[i] > 0) {
                        continue; // Mantener target[i] = 0 inmediato
                    }
                    if (!energy_emerg) {
                        const std::int32_t delta = target[i] - cur_share[i];
                        if (std::abs(delta) > 20) {
                            target[i] = cur_share[i] + ((delta > 0) ? 20 : -20);
                        }
                    }
                }
                // Re-ajustar al combustible líder para garantizar suma exacta = 100%.
                const std::int32_t final_diff = 100 - (target[0] + target[1] + target[2]);
                target[best_i] = std::clamp<std::int32_t>(target[best_i] + final_diff, 0, 100);

                new_c = target[0];
                new_o = target[1];
                new_gs = 100 - new_c - new_o;
            }

            const bool any_changed = (std::abs(new_c - cur_c) >= 10 || std::abs(new_o - cur_o) >= 10 ||
                                      std::abs(new_gs - cur_gs) >= 10 ||
                                      (energy_emerg && (new_c != cur_c || new_o != cur_o)));
            if (any_changed && ctx.econ->set_energy_consumption_sliders(ctx.nation_id, new_c, new_o)) {
                hyst.last_energy_adjust_time = ctx.now;
                ++stats.slider_adjustments;
                char det[128], act[160];
                std::snprintf(det, sizeof(det), "Energía: C %lld/%dd, P %lld/%dd, G %lld/%dd (stock=%lld)",
                              static_cast<long long>(ne->resources[idx_c].stock), days_cov(idx_c),
                              static_cast<long long>(ne->resources[idx_o].stock), days_cov(idx_o),
                              static_cast<long long>(ne->resources[idx_gs].stock), days_cov(idx_gs),
                              static_cast<long long>(total_energy_stock));
                std::snprintf(act, sizeof(act), "%s optimiza energía a %d%% C / %d%% P / %d%% G.",
                              ctx.nation_name(ctx.nation_id), new_c, new_o, new_gs);
                decisions.record_detailed(ctx.nation_id, ctx.now, "Economía", energy_emerg ? 94 : 74, 3,
                                          "Asistente Recurso-Fiscal (pool energético + mercado)",
                                          det, "Desviar demanda desde combustible agotado/caro hacia oferta local",
                                          act, "Quemar combustible sin reserva causa penalización industrial diaria");
            }
        }
        (void)total_energy_prod;
        (void)total_energy_cons;
    }

    // 3. Política fiscal adaptativa (impuestos): priorizar monetizar excedentes antes que ahogar moral.
    if ((ctx.now - hyst.last_tax_adjust_time) >= cooldown) {
        const std::int32_t cur_tax = ne->sliders.tax_rate_pct;
        std::int32_t target_tax = cur_tax;
        const std::int64_t abs_def = (ne->balance < 0) ? (-ne->balance) : 0LL;
        const bool surplus_covers_gap = (abs_def > 0) && (liquidatable_surplus_cash >= abs_def * 4LL) &&
                                        (urgent_import_cost < liquidatable_surplus_cash);

        if (plan.fiscal_state == FiscalState::Insolvent) {
            target_tax = surplus_covers_gap ? 110 : ((plan.morale_avg_pct >= 45) ? 120 : 110);
        } else if (plan.fiscal_state == FiscalState::Crisis) {
            target_tax = surplus_covers_gap ? 105 : ((plan.morale_avg_pct >= 50) ? 115 : 105);
        } else if (plan.fiscal_state == FiscalState::Austerity) {
            target_tax = surplus_covers_gap ? 100 : ((plan.morale_avg_pct >= 55) ? 110 : 100);
        } else if (plan.fiscal_state == FiscalState::Healthy &&
                   plan.reserve_ratio_pct >= 180 && ne->balance > 25) {
            target_tax = (plan.morale_avg_pct < 65) ? 90 : 100;
        } else if (plan.fiscal_state == FiscalState::Healthy || plan.fiscal_state == FiscalState::Recovering) {
            target_tax = 100;
        }

        if (std::abs(target_tax - cur_tax) >= 10) {
            const std::int32_t step = (target_tax > cur_tax) ? std::min(10, target_tax - cur_tax)
                                                           : std::max(-10, target_tax - cur_tax);
            const std::int32_t next_tax = std::clamp<std::int32_t>(cur_tax + step, 85, 125);
            if (ctx.econ->set_tax_rate_pct(ctx.nation_id, next_tax)) {
                hyst.last_tax_adjust_time = ctx.now;
                ++stats.slider_adjustments;
                char det[128], act[160];
                std::snprintf(det, sizeof(det), "Estado %s, bal %+lld$/d, exc. mercado %lld$, moral %d%%",
                              fiscal_state_es(plan.fiscal_state), static_cast<long long>(ne->balance),
                              static_cast<long long>(liquidatable_surplus_cash), plan.morale_avg_pct);
                std::snprintf(act, sizeof(act), "%s ajusta impuestos %d%% -> %d%%.",
                              ctx.nation_name(ctx.nation_id), cur_tax, next_tax);
                decisions.record_detailed(ctx.nation_id, ctx.now, "Economía", 78, 2,
                                          "Asistente Recurso-Fiscal (impuestos vs excedentes)",
                                          det, "Cerrar déficit fiscal preservando moral y producción",
                                          act, "Subir impuestos con excedente vendible dañaría innecesariamente la moral");
            }
        }
    }

    // 4. Racionamiento civil basado en el pool COMBINADO (alimento total / energía total), no en un solo recurso.
    if ((ctx.now - hyst.last_ration_adjust_time) >= cooldown) {
        const std::size_t idx_g = static_cast<std::size_t>(economy::ResourceId::Grain);
        const std::size_t idx_f = static_cast<std::size_t>(economy::ResourceId::Fish);
        const std::size_t idx_c = static_cast<std::size_t>(economy::ResourceId::Coal);
        const std::size_t idx_o = static_cast<std::size_t>(economy::ResourceId::Oil);
        const std::size_t idx_gs = static_cast<std::size_t>(economy::ResourceId::Gas);

        const std::int64_t food_stock_all = ne->resources[idx_g].stock + ne->resources[idx_f].stock;
        const std::int64_t food_net_all = ne->resources[idx_g].net_variation + ne->resources[idx_f].net_variation;
        const std::int64_t food_cov_all = (food_net_all < 0) ? (food_stock_all / (-food_net_all)) : 999LL;

        const std::int64_t en_stock_all = ne->resources[idx_c].stock + ne->resources[idx_o].stock + ne->resources[idx_gs].stock;
        const std::int64_t en_net_all = ne->resources[idx_c].net_variation + ne->resources[idx_o].net_variation + ne->resources[idx_gs].net_variation;
        const std::int64_t en_cov_all = (en_net_all < 0) ? (en_stock_all / (-en_net_all)) : 999LL;

        const std::int32_t cur_rat = ne->sliders.rationing_pct;
        std::int32_t target_rat = 100;
        if (food_cov_all <= 7 || en_cov_all <= 5) {
            target_rat = 80;
        } else if (food_cov_all <= 14 || en_cov_all <= 10) {
            target_rat = 90;
        } else if (plan.fiscal_state == FiscalState::Insolvent && plan.morale_avg_pct >= 50) {
            target_rat = 90;
        }

        if (std::abs(target_rat - cur_rat) >= 10) {
            if (ctx.econ->set_rationing_pct(ctx.nation_id, target_rat)) {
                hyst.last_ration_adjust_time = ctx.now;
                ++stats.slider_adjustments;
                char det[128], act[160];
                std::snprintf(det, sizeof(det), "Pool alimento %lldd, pool energía %lldd (%s)",
                              static_cast<long long>(food_cov_all), static_cast<long long>(en_cov_all),
                              fiscal_state_es(plan.fiscal_state));
                std::snprintf(act, sizeof(act), "%s ajusta racionamiento %d%% -> %d%%.",
                              ctx.nation_name(ctx.nation_id), cur_rat, target_rat);
                decisions.record_detailed(ctx.nation_id, ctx.now, "Economía", 74, 2,
                                          "Control de consumo por pool combinado",
                                          det, "Frenar drenaje real de reservas totales sin castigar moral",
                                          act, "Racionar con pool sano reduciría productividad innecesariamente");
            }
        }
    }

    // 5. Automatización de sliders industriales (CI Darkest Hour) con prioridades bélicas, recuperación fiscal e histéresis.
    {
        const bool at_war_now =
            ne->ic.at_war || (ctx.diplo != nullptr && ctx.diplo->count_active_wars(ctx.nation_id) > 0U);
        const bool genuine_fiscal_stress =
            (plan.fiscal_state == FiscalState::Insolvent ||
             plan.fiscal_state == FiscalState::Crisis ||
             ne->crisis.stage >= economy::CrisisStage::ThrottleConstruction ||
             ne->crisis.debt_balance > 0 ||
             (ne->forecast.days_until_depletion[static_cast<std::size_t>(economy::ResourceId::Money)] >= 0 &&
              ne->forecast.days_until_depletion[static_cast<std::size_t>(economy::ResourceId::Money)] <= 30));
        const bool in_fiscal_distress = genuine_fiscal_stress;
        const bool post_crisis_recovery =
            (plan.fiscal_state == FiscalState::Recovering || ne->ic.dissent_pct >= 5);

        const std::size_t idx_coal = static_cast<std::size_t>(economy::ResourceId::Coal);
        const std::size_t idx_iron = static_cast<std::size_t>(economy::ResourceId::Iron);
        const bool strategic_raw_tight =
            plan.resource_priority[idx_coal] == ResourcePriority::Critical ||
            plan.resource_priority[idx_iron] == ResourcePriority::Critical ||
            ne->ic.raw_material_throttle_pct < 75;

        const bool no_active_prod_queue =
            (ne->ic.active_construction_count == 0 && ne->ic.active_unit_order_count == 0);
        const bool want_cg_prio =
            in_fiscal_distress || post_crisis_recovery || strategic_raw_tight ||
            ne->ic.dissent_pct >= 2 ||
            (!at_war_now && no_active_prod_queue);
        const bool want_reinf_prio =
            at_war_now && !in_fiscal_distress && (ne->ic.damaged_army_hp_missing > 0);

        const std::size_t c_cg   = static_cast<std::size_t>(economy::IcCategory::ConsumerGoods);
        const std::size_t c_prod = static_cast<std::size_t>(economy::IcCategory::Production);
        const std::size_t c_sup  = static_cast<std::size_t>(economy::IcCategory::Supplies);
        const std::size_t c_rein = static_cast<std::size_t>(economy::IcCategory::Reinforcements);
        const std::size_t c_upgr = static_cast<std::size_t>(economy::IcCategory::Upgrades);

        const bool ic_emerg =
            (plan.fiscal_state == FiscalState::Insolvent && ne->ic_sliders.share_pct[c_cg] < 45 && !ne->ic_sliders.locked[c_cg]) ||
            (ne->ic.dissent_pct >= 12 && !ne->ic_sliders.locked[c_cg] && ne->ic_sliders.share_pct[c_cg] < 40) ||
            (at_war_now && ne->ic.damaged_army_hp_missing >= 20 && !ne->ic_sliders.locked[c_rein] &&
             ne->ic_sliders.share_pct[c_rein] < 15 && !in_fiscal_distress);

        if (ic_emerg || (ctx.now - hyst.last_ic_adjust_time) >= cooldown) {
            bool ic_changed = false;
            if (ne->ic_sliders.prioritize_consumer_goods != want_cg_prio ||
                ne->ic_sliders.prioritize_reinforcements != want_reinf_prio) {
                if (ctx.econ->set_ic_priorities(ctx.nation_id, want_cg_prio, want_reinf_prio)) {
                    hyst.last_ic_adjust_time = ctx.now;
                    ++stats.slider_adjustments;
                    ic_changed = true;
                }
            }

            // En estrés fiscal, escasez de materias primas o gestión manual, aplicar ajuste explícito suave (<=10%)
            // respetando primero needed_ic[Production] si no estamos en crisis/ahorro ni falta de materias primas.
            const bool need_manual_ic_nudge =
                !ne->ic_sliders.auto_manage || in_fiscal_distress || post_crisis_recovery || strategic_raw_tight;
            std::int32_t locked_sum = 0;
            std::size_t unlocked_cnt = 0U;
            for (std::size_t c = 0; c < economy::kIcCategoryCount; ++c) {
                if (ne->ic_sliders.locked[c]) locked_sum += ne->ic_sliders.share_pct[c];
                else ++unlocked_cnt;
            }
            const std::int32_t rem = std::max<std::int32_t>(0, 100 - locked_sum);
            if (need_manual_ic_nudge && unlocked_cnt >= 2U && rem > 0 && ne->ic.effective_ic > 0) {
                std::array<std::int64_t, economy::kIcCategoryCount> w = {};
                const std::int32_t eff = std::max<std::int32_t>(1, ne->ic.effective_ic);
                std::int32_t total_needed = 0;
                for (std::size_t c = 0; c < economy::kIcCategoryCount; ++c) {
                    total_needed += ne->ic.needed_ic[c];
                    if (ne->ic_sliders.locked[c]) continue;
                    w[c] = static_cast<std::int64_t>(std::max<std::int32_t>(0, ne->ic.needed_ic[c])) * 100LL;
                }
                if (total_needed < eff) {
                    const std::int64_t slack = static_cast<std::int64_t>(eff - total_needed) * 100LL;
                    if (!ne->ic_sliders.locked[c_cg]) w[c_cg] += (slack * 65LL) / 100LL;
                    if (!ne->ic_sliders.locked[c_sup]) w[c_sup] += (slack * 25LL) / 100LL;
                    if (!ne->ic_sliders.locked[c_prod]) w[c_prod] += (slack * 10LL) / 100LL;
                }
                if (in_fiscal_distress || post_crisis_recovery) {
                    if (!ne->ic_sliders.locked[c_cg]) {
                        w[c_cg] = std::max<std::int64_t>(w[c_cg] * 2LL, static_cast<std::int64_t>(eff) * 55LL);
                    }
                    if (!ne->ic_sliders.locked[c_prod]) w[c_prod] = (w[c_prod] * 50LL) / 100LL;
                    if (!ne->ic_sliders.locked[c_upgr]) w[c_upgr] = (w[c_upgr] * 35LL) / 100LL;
                } else if (at_war_now) {
                    if (!ne->ic_sliders.locked[c_sup]) {
                        w[c_sup] = std::max<std::int64_t>((w[c_sup] * 135LL) / 100LL, static_cast<std::int64_t>(eff) * 25LL);
                    }
                    if (!ne->ic_sliders.locked[c_rein] && ne->ic.damaged_army_hp_missing > 0) {
                        w[c_rein] = std::max<std::int64_t>((w[c_rein] * 175LL) / 100LL, static_cast<std::int64_t>(eff) * 22LL);
                    }
                }
                if (strategic_raw_tight) {
                    if (!ne->ic_sliders.locked[c_prod]) w[c_prod] /= 2LL;
                    if (!ne->ic_sliders.locked[c_upgr]) w[c_upgr] /= 2LL;
                    if (!ne->ic_sliders.locked[c_cg]) w[c_cg] = (w[c_cg] * 130LL) / 100LL;
                }

                std::int64_t wsum = 0;
                for (std::size_t c = 0; c < economy::kIcCategoryCount; ++c) wsum += w[c];
                if (wsum > 0) {
                    std::size_t best_c = economy::kIcCategoryCount;
                    std::int32_t best_abs_diff = 9;
                    std::int32_t best_step = 0;
                    for (std::size_t c = 0; c < economy::kIcCategoryCount; ++c) {
                        if (ne->ic_sliders.locked[c]) continue;
                        const std::int32_t tgt = static_cast<std::int32_t>((w[c] * static_cast<std::int64_t>(rem) + (wsum / 2LL)) / wsum);
                        const std::int32_t cur = ne->ic_sliders.share_pct[c];
                        const std::int32_t diff = tgt - cur;
                        if (std::abs(diff) > best_abs_diff) {
                            best_abs_diff = std::abs(diff);
                            best_c = c;
                            best_step = clamp_i32(diff, -10, 10);
                        }
                    }
                    if (best_c < economy::kIcCategoryCount && best_step != 0) {
                        const std::int32_t next_pct = std::clamp<std::int32_t>(
                            ne->ic_sliders.share_pct[best_c] + best_step, 0, rem);
                        if (ctx.econ->set_ic_slider(ctx.nation_id, static_cast<economy::IcCategory>(best_c), next_pct)) {
                            hyst.last_ic_adjust_time = ctx.now;
                            ++stats.slider_adjustments;
                            ic_changed = true;
                        }
                    }
                }
            } else if (!ne->ic_sliders.auto_manage && !in_fiscal_distress && !strategic_raw_tight) {
                if (ctx.econ->set_ic_auto_manage(ctx.nation_id, true)) {
                    hyst.last_ic_adjust_time = ctx.now;
                    ++stats.slider_adjustments;
                    ic_changed = true;
                }
            }

            if (ic_changed) {
                const auto* ne_post = ctx.econ->nation_economy(ctx.nation_id);
                if (ne_post != nullptr) {
                    char det[128], act[160];
                    std::snprintf(det, sizeof(det), "CI ef=%d, dis=%d%%, guerra=%s, %s",
                                  ne_post->ic.effective_ic, ne_post->ic.dissent_pct,
                                  at_war_now ? "SÍ" : "NO", fiscal_state_es(plan.fiscal_state));
                    std::snprintf(act, sizeof(act), "%s ajusta CI: Cons %d%% / Prod %d%% / Sum %d%% / Ref %d%% / Mej %d%%.",
                                  ctx.nation_name(ctx.nation_id),
                                  ne_post->ic_sliders.share_pct[c_cg],
                                  ne_post->ic_sliders.share_pct[c_prod],
                                  ne_post->ic_sliders.share_pct[c_sup],
                                  ne_post->ic_sliders.share_pct[c_rein],
                                  ne_post->ic_sliders.share_pct[c_upgr]);
                    decisions.record_detailed(ctx.nation_id, ctx.now, "Economía", ic_emerg ? 90 : 75, 5,
                                              "Prioridades industriales Darkest Hour",
                                              det, at_war_now ? "Sostener frente bélico sin colapso civil"
                                                              : "Consolidar estabilidad fiscal y reservas estratégicas",
                                              act, "Evitar oscilación brusca mediante histéresis de CI");
                }
            }
        }
    }
}

void EconomicAI::execute_disband_surplus_if_needed(
    const AIContext& ctx,
    const EconomicPlan& plan,
    const ThreatReport& threats,
    SliderHysteresisState& hyst,
    DecisionEngine& decisions,
    EconomicActionStats& stats) {
    if (!ctx.config->allow_ai_disband_surplus || ctx.mil == nullptr || ctx.econ == nullptr || ctx.world == nullptr) {
        return;
    }
    const auto* ne = ctx.econ->nation_economy(ctx.nation_id);
    if (ne == nullptr) return;

    const bool sustained_deficit =
        (plan.fiscal_state == FiscalState::Insolvent) ||
        (plan.fiscal_state == FiscalState::Crisis &&
         ne->money_deficit_streak >= static_cast<std::uint32_t>(std::max(2, ctx.config->disband_deficit_streak_threshold)));
    const bool has_mil_upkeep = (ne->military_upkeep[static_cast<std::size_t>(economy::ResourceId::Money)] > 0);
    if (!sustained_deficit || (!plan.cause_excess_mil_upkeep && !has_mil_upkeep)) return;
    if ((ctx.now - hyst.last_disband_time) < simulation::kSecondsPerDay) return;

    // Nunca desbandar si estamos defendiendo una guerra activa con inferioridad o capital amenazada.
    if (threats.capital_in_danger) return;
    if (threats.active_war_fronts > 0 && threats.power_ratio_pct < 120) return;

    const std::uint16_t capital = ctx.capital_province(ctx.nation_id);
    std::int32_t alive_land_count = 0;
    std::int32_t total_units = 0;
    for (const military::Army& a : ctx.mil->armies()) {
        if (!a.is_alive() || a.owner_nation != ctx.nation_id) continue;
        total_units += a.total_quantity();
        if (a.domain == military::UnitDomain::Land) ++alive_land_count;
    }
    if (total_units <= 4 || alive_land_count <= 1) return;

    // Elegir la unidad ociosa más costosa en retaguardia sin comprometer defensa esencial.
    std::uint32_t victim_id = military::kInvalidMilitaryId;
    std::int64_t best_savings = 0;
    std::uint16_t victim_prov = world::kNoProvince;
    for (const military::Army& a : ctx.mil->armies()) {
        if (!a.is_alive() || a.owner_nation != ctx.nation_id) continue;
        if (a.state != military::OperationalState::Active || a.active_battle_id != military::kInvalidMilitaryId) continue;
        if (a.is_carrying_troops()) continue;
        if (a.domain == military::UnitDomain::Land && a.location_province == capital && alive_land_count <= 2) continue;
        if (a.domain == military::UnitDomain::Land && a.location_province < ctx.world->provinces.size() &&
            ctx.diplo != nullptr) {
            bool touches_enemy = false;
            for (const world::ProvinceNeighbor& nb : ctx.world->provinces[a.location_province].neighbors) {
                if (nb.province_id < ctx.world->provinces.size() &&
                    ctx.diplo->is_at_war(ctx.nation_id, ctx.world->provinces[nb.province_id].nation_id)) {
                    touches_enemy = true;
                    break;
                }
            }
            if (touches_enemy) continue;
        }
        std::int64_t upkeep_m = 0;
        for (const military::UnitGroup& ug : a.units) {
            const auto& def = military::unit_def(ctx.mil->config(), ug.type);
            upkeep_m += static_cast<std::int64_t>(ug.quantity) * def.upkeep_per_cycle[static_cast<std::size_t>(economy::ResourceId::Money)];
        }
        // Priorizar ejércitos pequeños de retaguardia o flotas ociosas caras.
        if (a.total_quantity() <= 6 && upkeep_m > best_savings) {
            best_savings = upkeep_m;
            victim_id = a.id;
            victim_prov = a.location_province;
        }
    }

    if (victim_id != military::kInvalidMilitaryId && best_savings > 0) {
        if (ctx.mil->destroy_army(victim_id)) {
            hyst.last_disband_time = ctx.now;
            ++stats.units_disbanded;
            // Consecuencia real: ligera caída moral provincial en la zona afectada.
            if (ctx.pm != nullptr && victim_prov != world::kNoProvince &&
                victim_prov < ctx.world->provinces.size()) {
                ctx.pm->adjust_province_morale_sabotage(victim_prov, -3);
            }
            char det[128], act[160];
            std::snprintf(det, sizeof(det), "Déficit sostenido (%u ciclos), mant. militar %d%%",
                          ne->money_deficit_streak, plan.upkeep_to_income_pct);
            std::snprintf(act, sizeof(act), "%s disuelve fuerza excedente #%u (ahorro %lld$/d).",
                          ctx.nation_name(ctx.nation_id), victim_id, static_cast<long long>(best_savings));
            decisions.record_detailed(ctx.nation_id, ctx.now, "Economía", 88, 2,
                                      "Desmovilización de emergencia sin trampas",
                                      det, "Reducir gasto militar estructural",
                                      act, "Mantener la fuerza lleva a insolvencia prolongada");
        }
    }
}

void EconomicAI::execute_market_operations(
    const AIContext& ctx,
    const EconomicPlan& plan,
    DecisionEngine& decisions,
    EconomicActionStats& stats) {
    if (!ctx.config->allow_ai_market_trading || ctx.market == nullptr || ctx.econ == nullptr) return;
    const auto* ne = ctx.econ->nation_economy(ctx.nation_id);
    if (ne == nullptr) return;

    const auto actor_id = static_cast<std::uint16_t>(ctx.nation_id);
    const bool at_war_now = (ctx.diplo != nullptr && ctx.diplo->count_active_wars(ctx.nation_id) > 0U);
    if (const auto* cur_pol = ctx.market->trade_policy(ctx.nation_id)) {
        economy::DarkestHourTradePolicy pol = *cur_pol;
        pol.auto_initiate = true;
        pol.auto_respond = true;
        pol.auto_cancel_inefficient = true;
        pol.help_allies = (plan.fiscal_state != FiscalState::Insolvent &&
                           plan.fiscal_state != FiscalState::Crisis);
        const EnergyPoolStatus en_st = eval_energy_pool(ne);
        if (en_st.low && plan.fiscal_state != FiscalState::Insolvent) {
            // Priorizar compras de combustible/energía antes de quedar paralizado.
            pol.max_cash_spend_pct = 45;
            pol.desired_stock_days = 24;
            pol.critical_stock_days = 8;
        } else if (plan.fiscal_state == FiscalState::Insolvent || plan.fiscal_state == FiscalState::Crisis) {
            pol.max_cash_spend_pct = 15;
            pol.desired_stock_days = 10;
            pol.critical_stock_days = 3;
        } else if (plan.fiscal_state == FiscalState::Austerity || plan.fiscal_state == FiscalState::Recovering) {
            pol.max_cash_spend_pct = 20;
            pol.desired_stock_days = 14;
            pol.critical_stock_days = 4;
        } else {
            pol.max_cash_spend_pct = at_war_now ? 35 : 28;
            pol.desired_stock_days = at_war_now ? 20 : 16;
            pol.critical_stock_days = at_war_now ? 6 : 5;
        }
        ctx.market->set_trade_policy(ctx.nation_id, pol);
    }

    const auto sum = ctx.market->run_autonomous_trade_for_actor(actor_id, ctx.now);
    stats.market_sales += sum.sales_negotiated;
    stats.market_purchases += sum.purchases_negotiated;
    stats.trade_offers_sent += sum.proposals_sent;

    if (sum.proposals_sent > 0 || sum.offers_accepted > 0 || sum.agreements_cancelled > 0) {
        char det[128], act[160];
        std::snprintf(det, sizeof(det), "%s, bal %+lld$/d, caja %lld$",
                      fiscal_state_es(plan.fiscal_state),
                      static_cast<long long>(ne->balance),
                      static_cast<long long>(ne->resources[static_cast<std::size_t>(economy::ResourceId::Money)].stock));
        std::snprintf(act, sizeof(act), "%s comercio autónomo: +%d prop, %d acep, %d canc (ayuda=%d).",
                      ctx.nation_name(ctx.nation_id),
                      sum.proposals_sent, sum.offers_accepted, sum.agreements_cancelled, sum.allied_aid_sent);
        decisions.record_detailed(ctx.nation_id, ctx.now, "Comercio", 80,
                                  std::max(1, sum.proposals_sent + sum.offers_accepted + sum.offers_rejected),
                                  "Política comercial Darkest Hour",
                                  det, "Asegurar reservas estratégicas y colocar excedentes",
                                  act, "Contratos ineficientes o con riesgo de reserva crítica descartados");
    }
}

void EconomicAI::execute_fiscal_recovery(
    const AIContext& ctx,
    const PersonalityWeights& weights,
    const EconomicPlan& plan,
    const ThreatReport& threats,
    SliderHysteresisState& hyst,
    DecisionEngine& decisions,
    EconomicActionStats& stats) {
    (void)weights;
    if (ctx.econ == nullptr || ctx.world == nullptr) return;

    const bool emergency_defense = threats.capital_in_danger && threats.own_total_strength < 15;
    const bool need_cuts = (plan.fiscal_state == FiscalState::Insolvent ||
                            plan.fiscal_state == FiscalState::Crisis ||
                            plan.fiscal_state == FiscalState::Austerity);

    // 1. Cancelar construcciones pendientes no esenciales en crisis/insolvencia (reembolso real 75%).
    if (need_cuts && ctx.pm != nullptr && ctx.config->allow_ai_building_management) {
        const std::uint16_t capital = ctx.capital_province(ctx.nation_id);
        for (const world::Province& p : ctx.world->provinces) {
            if (p.nation_id != ctx.nation_id) continue;
            const auto* ps = ctx.pm->province_state(p.id);
            if (ps == nullptr || !ctx.pm->has_active_construction(p.id)) continue;
            for (const auto& sl : ps->slots) {
                if (sl.state != province::BuildingState::UnderConstruction) continue;
                // En crisis severa, respetar únicamente Fortaleza en capital amenazada.
                if (sl.type == province::BuildingType::Fortress && p.id == capital && threats.capital_in_danger) {
                    continue;
                }
                if (plan.fiscal_state == FiscalState::Austerity && sl.type == province::BuildingType::Factory) {
                    continue;
                }
                if (ctx.pm->cancel_construction(ctx.nation_id, p.id, sl.parcel_index).is_ok()) {
                    ++stats.constructions_cancelled;
                    char det[128], act[160];
                    std::snprintf(det, sizeof(det), "Estado %s, bal %+lld$/d",
                                  fiscal_state_es(plan.fiscal_state), static_cast<long long>(plan.daily_balance));
                    std::snprintf(act, sizeof(act), "%s cancela obra de %s en %s (reembolso real).",
                                  ctx.nation_name(ctx.nation_id), province::building_name_es(sl.type),
                                  ctx.province_name(p.id));
                    decisions.record_detailed(ctx.nation_id, ctx.now, "Economía", 85, 2,
                                              "Suspensión de gasto no esencial",
                                              det, "Recuperar liquidez inmediata",
                                              act, "Continuar la obra agravaría el déficit");
                    break;
                }
            }
            if (stats.constructions_cancelled >= 2) break;
        }
    }

    // 2. Detener reclutamientos pendientes no prioritarios si no son sostenibles.
    if (ctx.mil != nullptr && (need_cuts || !plan.allow_recruitment) && !emergency_defense) {
        std::vector<std::uint32_t> cancel_ids;
        for (const military::ProductionOrder& ord : ctx.mil->production_orders()) {
            if (ord.nation_id != ctx.nation_id) continue;
            if (plan.fiscal_state == FiscalState::Crisis || plan.fiscal_state == FiscalState::Insolvent ||
                plan.cause_excess_mil_upkeep) {
                cancel_ids.push_back(ord.order_id);
                if (cancel_ids.size() >= 2U) break;
            }
        }
        for (const std::uint32_t oid : cancel_ids) {
            if (ctx.mil->cancel_production_order(oid, 75).is_ok()) {
                ++stats.recruits_cancelled;
                char det[128], act[160];
                std::snprintf(det, sizeof(det), "Mant. militar %d%%, estado %s",
                              plan.upkeep_to_income_pct, fiscal_state_es(plan.fiscal_state));
                std::snprintf(act, sizeof(act), "%s cancela reclutamiento pendiente #%u (reembolso 75%%).",
                              ctx.nation_name(ctx.nation_id), oid);
                decisions.record_detailed(ctx.nation_id, ctx.now, "Economía", 86, 2,
                                          "Solvencia antes que reclutamiento",
                                          det, "Evitar escalada de mantenimiento militar",
                                          act, "Mantener la orden compromete la caja nacional");
            }
        }
    }

    // 3. Apagar edificios cuyo mantenimiento no es rentable, que agotan combustible, o Cuarteles en déficit de grano.
    if (ctx.pm != nullptr && ctx.config->allow_ai_building_management) {
        const auto* ne_cur = ctx.econ->nation_economy(ctx.nation_id);
        const EnergyPoolStatus en_st = eval_energy_pool(ne_cur);
        const bool fuel_emergency = en_st.critical || (en_st.low && en_st.stock < 90);
        const bool grain_emergency = (ne_cur != nullptr) &&
            (ne_cur->resources[static_cast<std::size_t>(economy::ResourceId::Grain)].stock < 130 ||
             (ne_cur->resources[static_cast<std::size_t>(economy::ResourceId::Grain)].net_variation < 0 &&
              plan.deficit_food));
        if (plan.fiscal_state == FiscalState::Crisis || plan.fiscal_state == FiscalState::Insolvent ||
            fuel_emergency || grain_emergency ||
            (plan.fiscal_state == FiscalState::Austerity && plan.cause_excess_bld_upkeep)) {
            const std::uint16_t capital = ctx.capital_province(ctx.nation_id);
            std::int32_t disabled_now = 0;
            const std::size_t ic = static_cast<std::size_t>(economy::ResourceId::Coal);
            const std::size_t io = static_cast<std::size_t>(economy::ResourceId::Oil);
            const std::size_t ig = static_cast<std::size_t>(economy::ResourceId::Gas);
            const std::size_t igr = static_cast<std::size_t>(economy::ResourceId::Grain);
            const std::size_t im = static_cast<std::size_t>(economy::ResourceId::Money);
            // Prioridad de apagado: Barracas/Aeródromo/Reclutamiento inactivos, luego Fortaleza interior, luego Fábrica no energética.
            auto disable_pass = [&](province::BuildingType target_type, bool skip_border_or_cap, bool protect_energy_prov) {
                if (disabled_now >= 2) return;
                for (const world::Province& p : ctx.world->provinces) {
                    if (disabled_now >= 2) break;
                    if (p.nation_id != ctx.nation_id) continue;
                    if (skip_border_or_cap && p.id == capital && threats.capital_in_danger) continue;
                    if (protect_energy_prov && is_energy_province(ctx.econ->province_economy(p.id))) continue;
                    if (skip_border_or_cap && threats.active_war_fronts > 0) {
                        bool border = false;
                        for (const world::ProvinceNeighbor& nb : p.neighbors) {
                            if (nb.province_id < ctx.world->provinces.size() &&
                                ctx.world->provinces[nb.province_id].nation_id != ctx.nation_id) {
                                border = true;
                                break;
                            }
                        }
                        if (border) continue;
                    }
                    const auto* slot = ctx.pm->find_building_by_type(p.id, target_type);
                    if (slot == nullptr || slot->state != province::BuildingState::Operational) continue;
                    const auto upk = ctx.pm->slot_daily_upkeep(*slot);
                    const bool drains_energy = (upk[ic] + upk[io] + upk[ig]) > 0;
                    const bool drains_grain = upk[igr] > 0;
                    if (upk[im] <= 0 && !drains_energy && !drains_grain) {
                        continue;
                    }
                    if (grain_emergency && !drains_grain &&
                        !fuel_emergency &&
                        plan.fiscal_state != FiscalState::Crisis &&
                        plan.fiscal_state != FiscalState::Insolvent) {
                        continue;
                    }
                    if (fuel_emergency && !drains_energy &&
                        plan.fiscal_state != FiscalState::Crisis && plan.fiscal_state != FiscalState::Insolvent) {
                        continue;
                    }
                    if (ctx.pm->set_building_enabled(ctx.nation_id, p.id, slot->parcel_index, false).is_ok()) {
                        ++stats.buildings_disabled;
                        ++disabled_now;
                        char det[128], act[160];
                        std::snprintf(det, sizeof(det),
                                      fuel_emergency ? "Escasez combustible (stock %lld)"
                                                     : (grain_emergency ? "Déficit de grano en cuarteles" : "Mant. edificios %lld%% (%s)"),
                                      fuel_emergency ? static_cast<long long>(en_st.stock)
                                                     : static_cast<long long>(plan.building_upkeep_to_income_pct),
                                      fiscal_state_es(plan.fiscal_state));
                        std::snprintf(act, sizeof(act), "%s apaga %s Nv.%u en %s para ahorrar %s.",
                                      ctx.nation_name(ctx.nation_id), province::building_name_es(target_type),
                                      static_cast<unsigned int>(slot->level), ctx.province_name(p.id),
                                      fuel_emergency ? "combustible" : (grain_emergency ? "grano" : "mantenimiento"));
                        decisions.record_detailed(ctx.nation_id, ctx.now, "Economía", 83, 2,
                                                  fuel_emergency ? "Conservación energética prioritaria"
                                                                 : (grain_emergency ? "Ahorro de grano en cuarteles" : "Recorte de edificios no rentables"),
                                                  det,
                                                  fuel_emergency ? "Frenar consumo de carbón/petróleo/gas"
                                                                 : (grain_emergency ? "Evitar hambruna militar por cuarteles" : "Equilibrar presupuesto diario"),
                                                  act, "Mantenerlo encendido agrava el déficit");
                    }
                }
            };
            if (grain_emergency) {
                disable_pass(province::BuildingType::Barracks, false, false);
            }
            disable_pass(province::BuildingType::Aerodrome, true, false);
            disable_pass(province::BuildingType::Barracks, true, false);
            disable_pass(province::BuildingType::RecruitingOffice, true, false);
            if (fuel_emergency) {
                disable_pass(province::BuildingType::Factory, false, true);
            }
            if (plan.fiscal_state == FiscalState::Insolvent) {
                disable_pass(province::BuildingType::Fortress, true, false);
                disable_pass(province::BuildingType::Factory, true, true);
            }
        } else if ((plan.fiscal_state == FiscalState::Healthy || plan.fiscal_state == FiscalState::Recovering) &&
                   plan.daily_balance > 15 && !en_st.low) {
            const std::int32_t react = ctx.pm->reactivate_suspended_buildings(ctx.nation_id);
            stats.buildings_reactivated += react;
            // También encender 1 edificio apagado manualmente por la IA cuando ya es rentable.
            for (const world::Province& p : ctx.world->provinces) {
                if (p.nation_id != ctx.nation_id) continue;
                const auto* ps = ctx.pm->province_state(p.id);
                if (ps == nullptr) continue;
                bool done_one = false;
                for (const auto& sl : ps->slots) {
                    if (sl.state != province::BuildingState::Disabled) continue;
                    if (sl.type == province::BuildingType::Barracks && plan.deficit_food) continue;
                    const auto upk = ctx.pm->slot_daily_upkeep(sl);
                    const std::int64_t m_upk = upk[static_cast<std::size_t>(economy::ResourceId::Money)];
                    if (m_upk * 2LL <= plan.daily_balance) {
                        if (ctx.pm->set_building_enabled(ctx.nation_id, p.id, sl.parcel_index, true).is_ok()) {
                            ++stats.buildings_reactivated;
                            done_one = true;
                            break;
                        }
                    }
                }
                if (done_one) break;
            }
        }
    }

    // 4. Disolución segura de unidades sobrantes solo ante déficit persistente insostenible.
    execute_disband_surplus_if_needed(ctx, plan, threats, hyst, decisions, stats);
}

void EconomicAI::execute_construction_ai(
    const AIContext& ctx,
    const PersonalityWeights& weights,
    const EconomicPlan& plan,
    const ThreatReport& threats,
    DecisionEngine& decisions,
    EconomicActionStats& stats) {
    if (!ctx.config->allow_ai_building_management || ctx.pm == nullptr || ctx.econ == nullptr || ctx.world == nullptr) {
        return;
    }
    const auto* ne = ctx.econ->nation_economy(ctx.nation_id);
    if (ne == nullptr) return;
    const std::size_t idx_money = static_cast<std::size_t>(economy::ResourceId::Money);
    const std::size_t idx_coal = static_cast<std::size_t>(economy::ResourceId::Coal);
    const std::size_t idx_oil = static_cast<std::size_t>(economy::ResourceId::Oil);
    const std::size_t idx_gas = static_cast<std::size_t>(economy::ResourceId::Gas);
    const EnergyPoolStatus en_st = eval_energy_pool(ne);
    const bool fuel_crunch = en_st.low || (en_st.net < 0 && en_st.stock < 220);

    if (plan.fiscal_state == FiscalState::Insolvent || (plan.fiscal_state == FiscalState::Crisis && !fuel_crunch)) {
        return;
    }

    const std::uint16_t capital = ctx.capital_province(ctx.nation_id);
    const std::int64_t cash_floor = ctx.config->min_money_reserve +
        ((plan.fiscal_state == FiscalState::Austerity) ? 150LL : 40LL);

    struct BuildCandidate {
        enum class Action : std::uint8_t { BuildNew, Upgrade, Repair };
        Action action = Action::BuildNew;
        std::uint16_t province_id = world::kNoProvince;
        std::uint8_t parcel = 0;
        province::BuildingType type = province::BuildingType::Factory;
        std::int32_t score = 0;
        std::int64_t upkeep_money = 0;
        std::int64_t money_cost = 0;
        const char* reason = "";
    };

    auto make_cand = [](BuildCandidate::Action act, std::uint16_t pid, std::uint8_t prc,
                        province::BuildingType tp, std::int32_t sc, std::int64_t upk,
                        std::int64_t cost_m, const char* rsn) -> BuildCandidate {
        BuildCandidate c;
        c.action = act;
        c.province_id = pid;
        c.parcel = prc;
        c.type = tp;
        c.score = sc;
        c.upkeep_money = upk;
        c.money_cost = cost_m;
        c.reason = rsn;
        return c;
    };

    // Calcular mantenimiento ya comprometido en obras activas para no hundir el balance.
    std::int32_t active_constructions = 0;
    std::int64_t pending_build_upkeep = 0;
    for (const world::Province& p : ctx.world->provinces) {
        if (p.nation_id != ctx.nation_id) continue;
        const auto* ps = ctx.pm->province_state(p.id);
        if (ps == nullptr) continue;
        for (const auto& sl : ps->slots) {
            if (sl.state == province::BuildingState::UnderConstruction) {
                ++active_constructions;
                province::ProvinceBuildingSlot proj = sl;
                proj.level = std::max<std::uint8_t>(1U, static_cast<std::uint8_t>(sl.level + 1U));
                const auto u = ctx.pm->slot_daily_upkeep(proj);
                pending_build_upkeep += u[idx_money];
            }
        }
    }
    const std::int32_t max_concurrent_builds = std::clamp<std::int32_t>(
        static_cast<std::int32_t>(ne->province_count) / 3, 1, 4);
    const std::int64_t min_post_build_balance = std::max<std::int64_t>(6LL, ne->income / 10LL);

    auto real_upkeep_money = [&](province::BuildingType bt, std::uint8_t lvl) -> std::int64_t {
        province::ProvinceBuildingSlot dummy;
        dummy.type = bt;
        dummy.level = lvl;
        dummy.state = province::BuildingState::Operational;
        const auto u = ctx.pm->slot_daily_upkeep(dummy);
        return u[idx_money];
    };

    auto real_upkeep_energy = [&](province::BuildingType bt, std::uint8_t lvl) -> std::int64_t {
        province::ProvinceBuildingSlot dummy;
        dummy.type = bt;
        dummy.level = lvl;
        dummy.state = province::BuildingState::Operational;
        const auto u = ctx.pm->slot_daily_upkeep(dummy);
        return u[idx_coal] + u[idx_oil] + u[idx_gas];
    };

    auto affordable_with_floor = [&](const std::array<std::int64_t, economy::kResourceCount>& cost) -> bool {
        if (!ctx.econ->can_afford(ctx.nation_id, cost)) return false;
        return (ne->resources[idx_money].stock - cost[idx_money]) >= cash_floor;
    };

    auto upkeep_sustainable = [&](province::BuildingType bt, std::uint8_t target_lvl, bool energy_prov) -> bool {
        const std::int64_t add_u = real_upkeep_money(bt, target_lvl);
        const std::int64_t proj_bal = plan.daily_balance - pending_build_upkeep - add_u;
        const std::int64_t req_bal = (active_constructions == 0) ? 4LL : min_post_build_balance;
        if (proj_bal < req_bal && !(fuel_crunch && energy_prov && bt == province::BuildingType::Factory)) {
            return false;
        }
        // Evitar levantar infraestructura que consume combustible cuando la energía está en rojo.
        if (fuel_crunch && !energy_prov && bt != province::BuildingType::Fortress) {
            const std::int64_t add_e = real_upkeep_energy(bt, target_lvl);
            if (add_e > 0 && en_st.stock < 180) {
                return false;
            }
        }
        return true;
    };

    // Día de campaña (1-based) para la curva veterana de los Días 1–12 en modo equilibrado.
    const std::int64_t campaign_day = std::max<std::int64_t>(
        1LL, (ctx.now / simulation::kSecondsPerDay) + 1LL);

    std::int32_t actions_done = 0;
    while (actions_done < ctx.config->max_build_actions_per_eval) {
        BuildCandidate best = {};
        std::int32_t evaluated = 0;

        for (const world::Province& p : ctx.world->provinces) {
            if (p.nation_id != ctx.nation_id) continue;
            const auto* ps = ctx.pm->province_state(p.id);
            const auto* pe = ctx.econ->province_economy(p.id);
            if (ps == nullptr || pe == nullptr) continue;

            // No saturar una misma provincia con varias obras simultáneas.
            if (ctx.pm->has_active_construction(p.id)) continue;

            const bool energy_prov = is_energy_province(pe);
            bool is_border = false;
            bool touches_rival = false;
            for (const world::ProvinceNeighbor& nb : p.neighbors) {
                if (nb.province_id >= ctx.world->provinces.size()) continue;
                const std::uint8_t owner = ctx.world->provinces[nb.province_id].nation_id;
                if (owner != ctx.nation_id) {
                    is_border = true;
                    if (ctx.diplo != nullptr && ctx.diplo->is_at_war(ctx.nation_id, owner)) {
                        touches_rival = true;
                    }
                }
            }
            const bool is_cap = (p.id == capital);

            // A) Evaluar reparaciones prioritarias.
            for (const auto& sl : ps->slots) {
                if (sl.state != province::BuildingState::Damaged) continue;
                const auto rcost = ctx.pm->calculate_repair_cost(sl);
                if (!affordable_with_floor(rcost)) continue;
                ++evaluated;
                std::int32_t sc = 55;
                if (sl.type == province::BuildingType::Factory) {
                    sc += 25 + (pe->has_secondary_resource ? 15 : 0) + ((fuel_crunch && energy_prov) ? 35 : 0);
                }
                if (sl.type == province::BuildingType::Fortress && (is_cap || touches_rival)) sc += 30;
                if (sl.type == province::BuildingType::Railroad && !fuel_crunch) sc += 20;
                if (sc > best.score) {
                    best = make_cand(BuildCandidate::Action::Repair, p.id, sl.parcel_index, sl.type, sc,
                                     0, rcost[idx_money],
                                     (fuel_crunch && energy_prov) ? "Reparar producción energética" : "Reparación de infraestructura dañada");
                }
            }

            if ((plan.fiscal_state == FiscalState::Austerity && !(fuel_crunch && energy_prov)) ||
                (plan.fiscal_state == FiscalState::Crisis && !(fuel_crunch && energy_prov)) ||
                active_constructions >= max_concurrent_builds) {
                continue;
            }

            // B) Evaluar mejoras rentables (priorizando energía en crisis de combustible y cuarteles si sobra grano).
            const std::int64_t grain_stock_b = ne->resources[static_cast<std::size_t>(economy::ResourceId::Grain)].stock;
            const std::int64_t grain_net_b = ne->resources[static_cast<std::size_t>(economy::ResourceId::Grain)].net_variation;
            const std::int64_t oil_stock_b = ne->resources[idx_oil].stock;
            for (const auto& sl : ps->slots) {
                if (sl.state != province::BuildingState::Operational) continue;
                const std::uint8_t next_lvl = static_cast<std::uint8_t>(sl.level + 1U);
                if (sl.type == province::BuildingType::Factory && sl.level < 4U) {
                    if (fuel_crunch && !energy_prov && en_st.stock < 120) continue;
                    // Doctrina veterana #4: no subir fábricas de alto nivel en primera línea bajo fuego enemigo.
                    if (touches_rival && sl.level >= 2U && !(fuel_crunch && energy_prov)) continue;
                    const auto cost = ctx.pm->calculate_build_cost(sl.type, next_lvl);
                    if (!affordable_with_floor(cost) || !upkeep_sustainable(sl.type, next_lvl, energy_prov)) continue;
                    ++evaluated;
                    std::int32_t sc = 50 + (weights.economy - 100) / 3;
                    sc += pe->has_secondary_resource ? 28 : 8;
                    sc += static_cast<std::int32_t>(std::min<std::int64_t>(25LL, pe->base_production));
                    if (!touches_rival && campaign_day >= 6) sc += 14;
                    if (touches_rival) sc -= 28;
                    if (p.is_coastal && ctx.pm->building_level(p.id, province::BuildingType::Harbor) > 0U && sl.level < 3U) {
                        sc += 10; // Habilitar cruceros/acorazados/submarinos en puertos clave
                    }
                    if (ctx.pm->building_level(p.id, province::BuildingType::Railroad) > 0U && sl.level < 3U) {
                        sc += 8;  // Acercar Fábrica Nv 3 para Cañón Ferroviario
                    }
                    if (fuel_crunch && energy_prov) sc += 44;
                    else if (plan.deficit_iron || plan.deficit_food) sc += 14;
                    if (sc > best.score) {
                        best = make_cand(BuildCandidate::Action::Upgrade, p.id, sl.parcel_index, sl.type, sc,
                                         real_upkeep_money(sl.type, next_lvl), cost[idx_money],
                                         (fuel_crunch && energy_prov) ? "Ampliar producción de combustible" : "Mejora industrial en núcleo seguro");
                    }
                } else if (sl.type == province::BuildingType::Barracks && sl.level < 2U &&
                           !fuel_crunch && !plan.deficit_food && grain_stock_b >= 260 && grain_net_b >= 12 &&
                           (pe->has_secondary_resource || is_cap)) {
                    const auto cost = ctx.pm->calculate_build_cost(sl.type, next_lvl);
                    if (!affordable_with_floor(cost) || !upkeep_sustainable(sl.type, next_lvl, energy_prov)) continue;
                    ++evaluated;
                    const std::int32_t sc = 48 + (pe->has_secondary_resource ? 16 : 6) + (weights.military - 100) / 3;
                    if (sc > best.score) {
                        best = make_cand(BuildCandidate::Action::Upgrade, p.id, sl.parcel_index, sl.type, sc,
                                         real_upkeep_money(sl.type, next_lvl), cost[idx_money],
                                         "Ampliar Cuartel Nv 2 en núcleo con excedente de grano");
                    }
                } else if (sl.type == province::BuildingType::Fortress && sl.level < 3U && (is_cap || touches_rival || (p.is_coastal && threats.coastal_landing_threat))) {
                    const auto cost = ctx.pm->calculate_build_cost(sl.type, next_lvl);
                    if (!affordable_with_floor(cost) || !upkeep_sustainable(sl.type, next_lvl, energy_prov)) continue;
                    ++evaluated;
                    std::int32_t sc = 45 + (weights.defense - 100) / 3 + (is_cap ? 20 : 12) +
                                      (threats.total_threat_score / 4) +
                                      ((sl.level == 1U) ? 18 : 0) + // Nivel 2 oculta defensores (~80% mitigación)
                                      ((p.is_coastal && threats.coastal_landing_threat) ? 12 : 0) +
                                      ((threats.active_war_fronts > 0) ? 15 : 0);
                    if (sc > best.score) {
                        best = make_cand(BuildCandidate::Action::Upgrade, p.id, sl.parcel_index, sl.type, sc,
                                         real_upkeep_money(sl.type, next_lvl), cost[idx_money],
                                         (sl.level == 1U) ? "Fortaleza niv. 2 (puercoespín y ocultación)" : "Refuerzo defensivo en eje crítico");
                    }
                }
            }

            // C) Evaluar construcciones nuevas en parcelas libres (incluye Cuarteles y Aeródromos avanzados).
            const std::array<province::BuildingType, 7> types = {{
                province::BuildingType::Factory,
                province::BuildingType::Railroad,
                province::BuildingType::Harbor,
                province::BuildingType::Fortress,
                province::BuildingType::Barracks,
                province::BuildingType::RecruitingOffice,
                province::BuildingType::Aerodrome
            }};
            for (const auto bt : types) {
                if (fuel_crunch && !(bt == province::BuildingType::Factory && energy_prov) &&
                    !(bt == province::BuildingType::Fortress && (is_cap || touches_rival))) {
                    continue;
                }
                if (ctx.pm->find_building_by_type(p.id, bt) != nullptr) continue;
                std::uint8_t free_parcel = 0xFFU;
                for (std::uint8_t pi = 1U; pi < province::kMaxProvinceParcels; ++pi) {
                    if (ctx.pm->can_build_in_parcel(ctx.nation_id, p.id, pi, bt)) {
                        free_parcel = pi;
                        break;
                    }
                }
                if (free_parcel == 0xFFU) continue;
                if (ctx.pm->has_unnecessary_building_warning(ctx.nation_id, p.id, free_parcel, bt)) continue;

                const auto cost = ctx.pm->calculate_build_cost(bt, 1U);
                if (!affordable_with_floor(cost) || !upkeep_sustainable(bt, 1U, energy_prov)) continue;
                ++evaluated;

                std::int32_t sc = -1;
                const char* why = "Inversión estratégica";
                if (bt == province::BuildingType::Factory) {
                    if (energy_prov && fuel_crunch) {
                        sc = 92 + (pe->has_secondary_resource ? 20 : 6);
                        why = "Fábrica energética urgente (carbón/petróleo/gas)";
                    } else if (!touches_rival && (pe->has_secondary_resource || pe->base_production >= 14 || is_cap ||
                               (p.is_coastal && ctx.pm->building_level(p.id, province::BuildingType::Harbor) > 0U))) {
                        sc = 54 + (pe->has_secondary_resource ? 28 : 10) + (weights.economy - 100) / 3 +
                             ((threats.active_war_fronts == 0 && pe->has_secondary_resource) ? 12 : 0) +
                             ((campaign_day <= 2 && pe->has_secondary_resource) ? 14 : 0) +
                             ((campaign_day >= 6 && pe->has_secondary_resource) ? 10 : 0);
                        if (pe->primary_resource == plan.scarce_resource) sc += 18;
                        why = pe->has_secondary_resource ? "Fábrica segura en recurso doble" : "Fábrica en núcleo productivo";
                    }
                } else if (bt == province::BuildingType::Railroad) {
                    const bool coal_or_gas_double = pe->has_secondary_resource &&
                        (pe->primary_resource == economy::ResourceId::Coal ||
                         pe->primary_resource == economy::ResourceId::Gas ||
                         pe->secondary_resource == economy::ResourceId::Coal ||
                         pe->secondary_resource == economy::ResourceId::Gas);
                    const bool iron_or_wood_double = pe->has_secondary_resource &&
                        (pe->primary_resource == economy::ResourceId::Iron ||
                         pe->primary_resource == economy::ResourceId::Wood ||
                         pe->secondary_resource == economy::ResourceId::Iron ||
                         pe->secondary_resource == economy::ResourceId::Wood);
                    if (!fuel_crunch &&
                        (pe->has_secondary_resource || pe->base_production >= 15 || is_cap ||
                         ctx.pm->building_level(p.id, province::BuildingType::Factory) >= 2U)) {
                        sc = 48 + (pe->has_secondary_resource ? 20 : 6) + (is_cap ? 10 : 0) +
                             ((threats.active_war_fronts == 0 && pe->has_secondary_resource) ? 8 : 0);
                        // Curva veterana Días 3–5: doble Carbón/Gas primero (autofinancia ferrocarril), luego Hierro/Madera.
                        if (campaign_day >= 3) {
                            if (coal_or_gas_double) sc += 24;
                            else if (iron_or_wood_double) sc += 16;
                        }
                        why = coal_or_gas_double
                            ? "Ferrocarril en doble Carbón/Gas (autofinancia consumo)"
                            : "Ferrocarril para acelerar logística y producción";
                    }
                } else if (bt == province::BuildingType::Harbor) {
                    if (p.is_coastal && !fuel_crunch &&
                        (pe->has_secondary_resource || is_cap || pe->strategic_importance >= 5U)) {
                        sc = 46 + (is_cap ? 16 : 8) + (threats.coastal_landing_threat ? 12 : 0);
                        why = "Puerto en nodo costero estratégico";
                    }
                } else if (bt == province::BuildingType::Fortress) {
                    // Técnica del puercoespín: fortificar capital, puertos vulnerables y 1–2 cuellos de botella clave (~25 %).
                    std::int32_t my_forts = 0;
                    std::int32_t my_provs = 0;
                    for (const world::Province& mp : ctx.world->provinces) {
                        if (mp.nation_id != ctx.nation_id) continue;
                        ++my_provs;
                        if (ctx.pm->building_level(mp.id, province::BuildingType::Fortress) > 0U) ++my_forts;
                    }
                    const std::int32_t fort_cap = std::max(2, my_provs / 4);
                    const bool coastal_guard_fort = (p.is_coastal && threats.coastal_landing_threat &&
                                                     (pe->has_secondary_resource || pe->strategic_importance >= 5U));
                    const bool key_chokepoint = is_cap || coastal_guard_fort ||
                                                (touches_rival && (pe->has_secondary_resource || my_forts < fort_cap));
                    if (key_chokepoint && (is_cap || my_forts < fort_cap) &&
                        ((is_cap && threats.total_threat_score >= 20) || touches_rival || coastal_guard_fort ||
                         (is_border && threats.total_threat_score >= 42))) {
                        sc = 46 + (is_cap ? 18 : 10) + (weights.defense - 100) / 3 +
                             threats.total_threat_score / 4 +
                             (coastal_guard_fort ? 14 : 0) +
                             ((threats.active_war_fronts > 0) ? 15 : 6);
                        why = coastal_guard_fort
                            ? "Fortaleza costera para trampa de desembarco"
                            : "Fortaleza puercoespín en frontera o capital";
                    }
                } else if (bt == province::BuildingType::Barracks) {
                    // Doctrina veterana: Cuarteles en provincias de doble recurso solo si hay excedente real de grano.
                    std::int32_t my_bars = 0;
                    std::int32_t my_provs_b = 0;
                    for (const world::Province& mp : ctx.world->provinces) {
                        if (mp.nation_id != ctx.nation_id) continue;
                        ++my_provs_b;
                        if (ctx.pm->building_level(mp.id, province::BuildingType::Barracks) > 0U) ++my_bars;
                    }
                    const std::int32_t bar_cap = std::clamp(my_provs_b / 6, 1, 3);
                    if (!fuel_crunch && !plan.deficit_food && grain_stock_b >= 160 && grain_net_b >= 5 &&
                        my_bars < bar_cap && (pe->has_secondary_resource || is_cap)) {
                        sc = 47 + (pe->has_secondary_resource ? 18 : 6) + (weights.military - 100) / 3;
                        why = "Cuartel en doble recurso con superávit de grano";
                    }
                } else if (bt == province::BuildingType::RecruitingOffice) {
                    // Doctrina veterana Día 1: Oficinas de Reclutamiento en TODAS las provincias para no perder infantería pasiva.
                    if (plan.allow_recruitment && !fuel_crunch) {
                        sc = (campaign_day <= 2 ? 66 : 54) + (is_cap ? 12 : 0) +
                             (pe->has_secondary_resource ? 8 : 0) + (weights.military - 100) / 4;
                        why = is_cap ? "Oficina de reclutamiento en capital (Día 1)"
                                     : "Oficina de reclutamiento global (infantería pasiva)";
                    }
                } else if (bt == province::BuildingType::Aerodrome) {
                    // Salto de aeródromos (Leapfrogging): construir en núcleo Y en segunda línea cercana al frente.
                    std::int32_t my_air = 0;
                    std::int32_t my_provs_air = 0;
                    for (const world::Province& mp : ctx.world->provinces) {
                        if (mp.nation_id != ctx.nation_id) continue;
                        ++my_provs_air;
                        if (ctx.pm->building_level(mp.id, province::BuildingType::Aerodrome) > 0U) ++my_air;
                    }
                    const std::int32_t air_cap = std::clamp(my_provs_air / 5, 1, 5);
                    const bool has_fac2 = (ctx.pm->building_level(p.id, province::BuildingType::Factory) >= 2U);
                    bool near_active_front = false;
                    if (threats.active_war_fronts > 0 && !touches_rival) {
                        for (const world::Province& mp : ctx.world->provinces) {
                            if (mp.nation_id == ctx.nation_id || mp.nation_id >= kMaxAINations) continue;
                            if (ctx.diplo != nullptr && ctx.diplo->is_at_war(ctx.nation_id, mp.nation_id) &&
                                province_dist_px_local(*ctx.world, p.id, mp.id) <= 220.0f) {
                                near_active_front = true;
                                break;
                            }
                        }
                    }
                    const bool eligible_air_site = (has_fac2 && (is_cap || pe->has_secondary_resource)) ||
                                                   (near_active_front && ps->morale >= 65 && oil_stock_b >= 65);
                    if (!fuel_crunch && my_air < air_cap && eligible_air_site) {
                        sc = 50 + (is_cap ? 10 : 4) + (near_active_front ? 12 : 0) + (weights.military - 100) / 3;
                        why = near_active_front
                            ? "Aeródromo avanzado de segunda línea (salto aéreo)"
                            : "Aeródromo para superioridad aérea (Días 8–16)";
                    }
                }

                if (sc >= 46 && sc > best.score) {
                    best = make_cand(BuildCandidate::Action::BuildNew, p.id, free_parcel, bt, sc,
                                     real_upkeep_money(bt, 1U), cost[idx_money], why);
                }
            }
        }

        // Si ningún candidato supera el umbral de rentabilidad, decidir no construir nada.
        if (best.province_id == world::kNoProvince || best.score < 46) {
            break;
        }

        core::Error err = core::Error::ok();
        if (best.action == BuildCandidate::Action::Repair) {
            err = ctx.pm->repair_building(ctx.nation_id, best.province_id, best.parcel);
            if (err.is_ok()) ++stats.buildings_repaired;
        } else if (best.action == BuildCandidate::Action::Upgrade) {
            err = ctx.pm->upgrade_building(ctx.nation_id, best.province_id, best.parcel);
            if (err.is_ok()) {
                ++stats.buildings_upgraded;
                ++active_constructions;
                pending_build_upkeep += best.upkeep_money;
            }
        } else {
            err = ctx.pm->start_building(ctx.nation_id, best.province_id, best.parcel, best.type);
            if (err.is_ok()) {
                ++stats.buildings_built;
                ++active_constructions;
                pending_build_upkeep += best.upkeep_money;
            }
        }

        if (!err.is_ok()) {
            ++stats.errors;
            break;
        }
        ++actions_done;
        char det[128], act[160];
        std::snprintf(det, sizeof(det), "Bal %+lld$/d, caja %lld$, escaso: %s",
                      static_cast<long long>(plan.daily_balance),
                      static_cast<long long>(ne->resources[idx_money].stock),
                      economy::resource_name_es(plan.scarce_resource));
        std::snprintf(act, sizeof(act), "%s %s %s en %s (coste %lld$, punt. %d).",
                      ctx.nation_name(ctx.nation_id),
                      best.action == BuildCandidate::Action::Repair ? "repara" :
                      (best.action == BuildCandidate::Action::Upgrade ? "mejora" : "construye"),
                      province::building_name_es(best.type),
                      ctx.province_name(best.province_id),
                      static_cast<long long>(best.money_cost),
                      best.score);
        decisions.record_detailed(ctx.nation_id, ctx.now, "Construcción", best.score,
                                  std::max(1, evaluated), best.reason,
                                  det, "Inversión rentable con reserva de seguridad",
                                  act, "Candidatos con menor retorno o mayor riesgo descartados");
    }
}

bool EconomicAI::select_recruit_target(
    const AIContext& ctx,
    const PersonalityWeights& weights,
    const EconomicPlan& plan,
    const ThreatReport& threats,
    military::UnitType& out_type,
    std::uint16_t& out_province) const noexcept {
    out_type = military::UnitType::Infantry;
    out_province = world::kNoProvince;
    if (ctx.world == nullptr || ctx.econ == nullptr || ctx.mil == nullptr) return false;
    const auto* ne = ctx.econ->nation_economy(ctx.nation_id);
    if (ne == nullptr) return false;

    const std::int64_t oil = ne->resources[static_cast<std::size_t>(economy::ResourceId::Oil)].stock;
    const std::int64_t gas = ne->resources[static_cast<std::size_t>(economy::ResourceId::Gas)].stock;
    const std::int64_t iron = ne->resources[static_cast<std::size_t>(economy::ResourceId::Iron)].stock;
    const std::int64_t grain = ne->resources[static_cast<std::size_t>(economy::ResourceId::Grain)].stock;
    const std::int64_t fish = ne->resources[static_cast<std::size_t>(economy::ResourceId::Fish)].stock;
    const EnergyPoolStatus en_st = eval_energy_pool(ne);

    std::int32_t total_land = 0;
    std::int32_t inf_cnt = 0;
    std::int32_t cav_cnt = 0;
    std::int32_t ac_cnt = 0;
    std::int32_t art_cnt = 0;
    std::int32_t tank_cnt = 0;
    std::int32_t rg_cnt = 0;
    std::int32_t ftr_cnt = 0;
    std::int32_t bmb_cnt = 0;
    std::int32_t bal_cnt = 0;
    std::int32_t sub_cnt = 0;
    std::int32_t cru_cnt = 0;
    std::int32_t bb_cnt = 0;
    // NOTE: no se producen buques Transport. Los transports se generan solos
    // cuando una unidad terrestre se mueve a una isla (conversión automática
    // a barco cargado), así que la IA no gasta recursos en mantenimiento de
    // transports vacíos que nunca usará.

    for (const military::Army& a : ctx.mil->armies()) {
        if (!a.is_alive() || a.owner_nation != ctx.nation_id) continue;
        if (a.domain == military::UnitDomain::Naval) {
            for (const auto& ug : a.units) {
                if (ug.type == military::UnitType::Submarine) sub_cnt += ug.quantity;
                else if (ug.type == military::UnitType::Cruiser) cru_cnt += ug.quantity;
                else if (ug.type == military::UnitType::Battleship) bb_cnt += ug.quantity;
            }
        } else if (a.domain == military::UnitDomain::Air) {
            for (const auto& ug : a.units) {
                if (ug.type == military::UnitType::Fighter) ftr_cnt += ug.quantity;
                else if (ug.type == military::UnitType::Bomber) bmb_cnt += ug.quantity;
                else if (ug.type == military::UnitType::ObservationBalloon) bal_cnt += ug.quantity;
            }
        } else if (a.domain == military::UnitDomain::Land) {
            for (const auto& ug : a.units) {
                total_land += ug.quantity;
                if (ug.type == military::UnitType::Infantry) inf_cnt += ug.quantity;
                else if (ug.type == military::UnitType::Cavalry) cav_cnt += ug.quantity;
                else if (ug.type == military::UnitType::ArmoredCar) ac_cnt += ug.quantity;
                else if (ug.type == military::UnitType::Artillery) art_cnt += ug.quantity;
                else if (ug.type == military::UnitType::Tank) tank_cnt += ug.quantity;
                else if (ug.type == military::UnitType::RailroadGun) rg_cnt += ug.quantity;
            }
        }
    }

    // Incluir órdenes en producción para no duplicar pedidos antes de completarse.
    for (const military::ProductionOrder& ord : ctx.mil->production_orders()) {
        if (ord.nation_id != ctx.nation_id) continue;
        switch (ord.unit_type) {
            case military::UnitType::Infantry:           inf_cnt += ord.quantity; total_land += ord.quantity; break;
            case military::UnitType::Cavalry:            cav_cnt += ord.quantity; total_land += ord.quantity; break;
            case military::UnitType::ArmoredCar:         ac_cnt += ord.quantity; total_land += ord.quantity; break;
            case military::UnitType::Artillery:          art_cnt += ord.quantity; total_land += ord.quantity; break;
            case military::UnitType::Tank:               tank_cnt += ord.quantity; total_land += ord.quantity; break;
            case military::UnitType::RailroadGun:        rg_cnt += ord.quantity; total_land += ord.quantity; break;
            case military::UnitType::Submarine:          sub_cnt += ord.quantity; break;
            case military::UnitType::Cruiser:            cru_cnt += ord.quantity; break;
            case military::UnitType::Battleship:         bb_cnt += ord.quantity; break;
            case military::UnitType::Fighter:            ftr_cnt += ord.quantity; break;
            case military::UnitType::Bomber:             bmb_cnt += ord.quantity; break;
            case military::UnitType::ObservationBalloon: bal_cnt += ord.quantity; break;
            default: break;
        }
    }

    const std::uint32_t main_lm = compute_main_landmass_id(*ctx.world);
    bool has_island_enemy = false;
    bool has_coastal_enemy_or_rival = false;
    std::int32_t own_coastal_cnt = 0;
    for (const world::Province& pr : ctx.world->provinces) {
        if (pr.nation_id == ctx.nation_id && pr.is_coastal) ++own_coastal_cnt;
    }
    if (ctx.diplo != nullptr) {
        for (std::size_t j = 0; j < ctx.world->nations.size() && j < kMaxAINations; ++j) {
            if (j == ctx.nation_id) continue;
            const auto other = static_cast<std::uint8_t>(j);
            const auto& rel = ctx.diplo->relation(ctx.nation_id, other);
            if (rel.state == DiplomaticState::War) {
                has_coastal_enemy_or_rival = true;
                if (rel.shared_borders == 0U) has_island_enemy = true;
            } else if (rel.opinion <= -15) {
                has_coastal_enemy_or_rival = true;
            }
        }
        if (!has_island_enemy) {
            for (const world::Province& pr : ctx.world->provinces) {
                if (pr.nation_id != ctx.nation_id && pr.nation_id < kMaxAINations &&
                    ctx.diplo->is_at_war(ctx.nation_id, pr.nation_id) &&
                    is_real_island_province(*ctx.world, main_lm, pr.id)) {
                    has_island_enemy = true;
                    break;
                }
            }
        }
    }

    const std::uint16_t cap = ctx.capital_province(ctx.nation_id);
    const std::uint16_t pref_front = (threats.most_threatened_province != world::kNoProvince &&
                                      ctx.world->provinces[threats.most_threatened_province].nation_id == ctx.nation_id)
                                   ? threats.most_threatened_province
                                   : cap;

    auto find_best_prov_for = [&](military::UnitType ut) noexcept -> std::uint16_t {
        std::uint16_t best_pid = world::kNoProvince;
        std::int32_t best_sc = -999999;
        for (const world::Province& pr : ctx.world->provinces) {
            if (pr.nation_id != ctx.nation_id) continue;
            if (!nation_can_recruit_unit_at(ctx, pr.id, ut)) continue;
            std::int32_t sc = 0;
            std::int32_t morale = 80;
            bool recently_occupied = false;
            if (ctx.pm != nullptr) {
                const auto* ps = ctx.pm->province_state(pr.id);
                if (ps != nullptr) {
                    morale = ps->morale;
                    recently_occupied = (ps->recent_occupation_days >= 2);
                }
                sc += morale / 4;
                // Corrección quirúrgica (a): penalización NO lineal de moral baja, más dura
                // para infantería/caballería (calidad y ritmo) que para mecánicos (solo ritmo).
                if (ut == military::UnitType::Infantry || ut == military::UnitType::Cavalry) {
                    sc -= std::max(0, (70 - morale) * 2);
                    if (morale >= 75) sc += 10;
                } else {
                    sc -= std::max(0, 60 - morale);
                }
                // Corrección quirúrgica (b): no reclutar en provincias aún en shock de ocupación
                // mientras exista un núcleo estabilizado disponible.
                if (recently_occupied) sc -= 40;
                sc += static_cast<std::int32_t>(ctx.pm->building_level(pr.id, province::BuildingType::Factory)) * 12;
                if (ut == military::UnitType::Infantry || ut == military::UnitType::Cavalry) {
                    sc += static_cast<std::int32_t>(ctx.pm->building_level(pr.id, province::BuildingType::Barracks)) * 24;
                    if (ctx.econ != nullptr && ctx.econ->province_economy(pr.id) != nullptr &&
                        ctx.econ->province_economy(pr.id)->has_secondary_resource) {
                        sc += 22;
                    }
                }
            }
            // Corrección quirúrgica (c): el frente solo atrae reclutamiento si tiene moral segura (>=65),
            // igual que el filtro que ya se aplica para aeródromos avanzados.
            if (pr.id == pref_front) sc += (morale >= 65) ? 25 : 8;
            if (pr.id == cap) sc += 10;
            if (pref_front != world::kNoProvince) {
                const float d = province_dist_px_local(*ctx.world, pr.id, pref_front);
                sc -= static_cast<std::int32_t>(std::min(40.0f, d / 12.0f));
            }
            if (sc > best_sc) {
                best_sc = sc;
                best_pid = pr.id;
            }
        }
        return best_pid;
    };

    auto try_pick = [&](military::UnitType ut) noexcept -> bool {
        if (!ctx.mil->can_afford_units(ctx.nation_id, ut, 1)) return false;
        const std::uint16_t pid = find_best_prov_for(ut);
        if (pid == world::kNoProvince) return false;
        out_type = ut;
        out_province = pid;
        return true;
    };

    const bool infantry_base_ok = (total_land >= 8 && inf_cnt * 100 >= total_land * 58);

    // 1. Cobertura naval escalada con el tamaño del imperio (Submarinos + Cruceros + Acorazados)
    //    No se producen Transport: se generan solos al mover tropas a islas.
    if (own_coastal_cnt > 0 && !en_st.critical) {
        // Submarinos (Día 6+, Puerto + Fábrica Nv 1): patrulla costera antiradar / caza de convoyes.
        const std::int32_t sub_cap = std::clamp((has_island_enemy ? 3 : 1) + own_coastal_cnt / 5, 1, 10);
        if ((!en_st.low || oil >= 70) && sub_cnt < sub_cap &&
            (threats.coastal_landing_threat || has_coastal_enemy_or_rival || own_coastal_cnt >= 4) &&
            oil >= 45 && iron >= 60 && try_pick(military::UnitType::Submarine)) {
            return true;
        }
        // Cruceros Ligeros (Día 8+, Puerto + Fábrica Nv 2): escolta antiaérea y bombardeo ágil.
        const std::int32_t cru_cap = std::clamp((has_island_enemy ? 3 : 1) + own_coastal_cnt / 4, 1, 10);
        if ((!en_st.low || oil >= 100) && cru_cnt < cru_cap &&
            (has_island_enemy || threats.coastal_landing_threat || has_coastal_enemy_or_rival) &&
            oil >= 75 && iron >= 95 && try_pick(military::UnitType::Cruiser)) {
            return true;
        }
        // Acorazados (Día 14+, Puerto + Fábrica Nv 3): dominio marítimo y bombardeo pesado.
        const std::int32_t bb_cap = std::clamp((has_island_enemy ? 2 : 1) + own_coastal_cnt / 6, 1, 6);
        if (!en_st.low && bb_cnt < bb_cap && (has_island_enemy || (own_coastal_cnt >= 3 && has_coastal_enemy_or_rival)) &&
            oil >= 115 && iron >= 155 && try_pick(military::UnitType::Battleship)) {
            return true;
        }
    }

    // 2. Globo de observación temprano (contra niebla de guerra, fortalezas Nv2+ y defensa AA): 1–3 unidades.
    if (total_land >= 6 && !en_st.low && bal_cnt < std::clamp(total_land / 16, 1, 3) &&
        gas >= 12 && iron >= 25 && try_pick(military::UnitType::ObservationBalloon)) {
        return true;
    }

    // 3. Fuerza aérea y armas combinadas terrestres si la base de infantería está cubierta.
    if (infantry_base_ok && !en_st.low) {
        const std::int32_t ftr_cap = std::clamp(total_land / 10, 1, 10);
        if (total_land >= 14 && oil >= 75 && iron >= 85 && ftr_cnt < ftr_cap &&
            try_pick(military::UnitType::Fighter)) {
            return true;
        }
        const std::int32_t bmb_cap = std::clamp(total_land / 12, 1, 10);
        if (total_land >= 18 && oil >= 105 && iron >= 115 && bmb_cnt < bmb_cap &&
            try_pick(military::UnitType::Bomber)) {
            return true;
        }
        if (total_land >= 22 && oil >= 95 && iron >= 170 && rg_cnt < ((total_land >= 45) ? 2 : 1) &&
            try_pick(military::UnitType::RailroadGun)) {
            return true;
        }
        if (total_land >= 16 && oil >= 85 && iron >= 120 && tank_cnt < std::max(1, total_land / 11) &&
            try_pick(military::UnitType::Tank)) {
            return true;
        }
        if (total_land >= 10 && oil >= 45 && iron >= 65 && art_cnt < std::max(2, total_land / 6) &&
            try_pick(military::UnitType::Artillery)) {
            return true;
        }
        const std::int32_t ac_cap = (threats.total_threat_score >= 30 || threats.active_war_fronts > 0)
            ? std::max(3, total_land / 6)
            : std::max(2, total_land / 8);
        if (oil >= 28 && iron >= 40 && ac_cnt < ac_cap && try_pick(military::UnitType::ArmoredCar)) {
            return true;
        }
        if (!plan.deficit_food && grain >= 90 && fish >= 60 && cav_cnt < std::max(2, total_land / 10) &&
            try_pick(military::UnitType::Cavalry)) {
            return true;
        }
    }

    if (weights.military >= 120 && !en_st.low && oil >= 50 && iron >= 70 &&
        art_cnt < std::max(2, total_land / 6) && try_pick(military::UnitType::Artillery)) {
        return true;
    }
    return try_pick(military::UnitType::Infantry);
}

military::UnitType EconomicAI::pick_unit_type(
    const AIContext& ctx,
    const PersonalityWeights& weights,
    const ThreatReport& threats,
    std::uint16_t province_id) const noexcept {
    military::UnitType chosen = military::UnitType::Infantry;
    std::uint16_t dummy_pid = world::kNoProvince;
    const EconomicPlan empty_plan;
    if (select_recruit_target(ctx, weights, empty_plan, threats, chosen, dummy_pid) &&
        nation_can_recruit_unit_at(ctx, province_id, chosen)) {
        return chosen;
    }
    return military::UnitType::Infantry;
}

void EconomicAI::execute(
    const AIContext& ctx,
    const PersonalityWeights& weights,
    const EconomicPlan& plan,
    const ThreatReport& threats,
    DecisionEngine& decisions,
    std::int32_t& out_recruited,
    std::int32_t& out_errors) {
    SliderHysteresisState temp_hyst;
    EconomicActionStats stats;
    execute_full(ctx, weights, plan, threats, temp_hyst, decisions, stats);
    out_recruited += stats.recruited;
    out_errors += stats.errors;
}

void EconomicAI::execute_full(
    const AIContext& ctx,
    const PersonalityWeights& weights,
    const EconomicPlan& plan,
    const ThreatReport& threats,
    SliderHysteresisState& hyst,
    DecisionEngine& decisions,
    EconomicActionStats& out_stats) {
    if (ctx.world == nullptr || ctx.econ == nullptr || ctx.mil == nullptr || ctx.doctrine == nullptr) {
        return;
    }

    // Seguimiento de racha para FSM fiscal y detección de recuperaciones reales.
    const FiscalState prev_state = hyst.last_fiscal_state;
    if (plan.daily_balance < 0) {
        ++hyst.consecutive_negative_evals;
        hyst.consecutive_positive_evals = 0;
    } else {
        ++hyst.consecutive_positive_evals;
        hyst.consecutive_negative_evals = 0;
    }
    if ((prev_state == FiscalState::Austerity || prev_state == FiscalState::Crisis || prev_state == FiscalState::Insolvent) &&
        (plan.fiscal_state == FiscalState::Healthy || plan.fiscal_state == FiscalState::Recovering) &&
        plan.daily_balance >= 0) {
        ++out_stats.fiscal_recoveries;
    }
    if (plan.fiscal_state == prev_state) {
        ++hyst.fiscal_state_streak;
    } else {
        hyst.fiscal_state_streak = 1;
        hyst.last_fiscal_state = plan.fiscal_state;
    }

    // 1. Sliders de recursos, impuestos y racionamiento con histéresis.
    manage_sliders_with_hysteresis(ctx, plan, hyst, decisions, out_stats);

    // 2. Medidas reales de recuperación fiscal (cancelar obras/reclutamientos, apagar edificios, disolver excedente).
    execute_fiscal_recovery(ctx, weights, plan, threats, hyst, decisions, out_stats);

    // 3. Operaciones sostenibles en Mercado Mundial (vender excedentes / comprar déficits críticos).
    execute_market_operations(ctx, plan, decisions, out_stats);

    // 4. Construcción automática basada en ROI y necesidades nacionales (solo si hay solvencia).
    execute_construction_ai(ctx, weights, plan, threats, decisions, out_stats);

    // 5. Reclutamiento militar sostenible multi-provincia (elige provincia elegible por tecnología).
    const auto dc = build_doctrine_ctx(ctx, plan, threats, threats.power_ratio_pct >= 125);
    const DoctrineAdvice advice = ctx.doctrine->evaluate_context(DoctrineCategory::Economy, dc);
    const bool emergency_defense = threats.capital_in_danger && threats.own_total_strength < 15;
    const auto* ne_gate = ctx.econ->nation_economy(ctx.nation_id);
    const bool rich_empire_gate = (ne_gate != nullptr && ctx.own_province_count() >= 15 &&
                                   threats.active_war_fronts > 0 &&
                                   ne_gate->resources[static_cast<std::size_t>(economy::ResourceId::Money)].stock >= 4000 &&
                                   plan.fiscal_state != FiscalState::Insolvent &&
                                   plan.upkeep_to_income_pct < ctx.config->max_upkeep_to_income_pct + 5);
    if (!plan.allow_recruitment && !emergency_defense && !rich_empire_gate) {
        char det[128], buf[160];
        std::snprintf(det, sizeof(det), "Estado %s, bal %+lld$/d, mant. %d%%",
                      fiscal_state_es(plan.fiscal_state), static_cast<long long>(plan.daily_balance),
                      plan.upkeep_to_income_pct);
        std::snprintf(buf, sizeof(buf),
                      "%s frena reclutamiento por solvencia (mant. %d%%, escaso: %s).",
                      ctx.nation_name(ctx.nation_id),
                      plan.upkeep_to_income_pct,
                      economy::resource_name_es(plan.scarce_resource));
        decisions.record_detailed(ctx.nation_id, ctx.now, "Economía",
                                  60 + advice.total_modifier, 2,
                                  advice.primary_principle.empty() ? "Solvencia económica" : advice.primary_principle.c_str(),
                                  det, "Evitar expansión militar insostenible", buf,
                                  "Reclutar reduciría la previsión de liquidez a 30 días");
        return;
    }

    std::int32_t orders = 0;
    const auto* ne_now = ctx.econ->nation_economy(ctx.nation_id);
    const std::int32_t own_prov_rec = ctx.own_province_count();
    const bool rich_empire_war = (ne_now != nullptr && own_prov_rec >= 15 && threats.active_war_fronts > 0 &&
                                  ne_now->resources[static_cast<std::size_t>(economy::ResourceId::Money)].stock >= 4000 &&
                                  plan.fiscal_state != FiscalState::Insolvent &&
                                  plan.upkeep_to_income_pct < ctx.config->max_upkeep_to_income_pct + 5);
    const std::int32_t max_rec_orders = ctx.config->max_recruits_per_econ_eval +
                                        (rich_empire_war ? (own_prov_rec >= 30 ? 2 : 1) : 0);
    while (orders < max_rec_orders && ne_now != nullptr) {
        const EnergyPoolStatus en_st = eval_energy_pool(ne_now);
        if (!emergency_defense && en_st.low && en_st.net < 0 && !rich_empire_war) {
            // No seguir acumulando tropas mientras el combustible se hunde.
            break;
        }
        military::UnitType ut = military::UnitType::Infantry;
        std::uint16_t recruit_pid = world::kNoProvince;
        if (!select_recruit_target(ctx, weights, plan, threats, ut, recruit_pid)) {
            break;
        }
        const std::int32_t qty = (ut == military::UnitType::Infantry && !plan.deficit_food && !en_st.low)
                                     ? (rich_empire_war && own_prov_rec >= 30 ? 3 : 2)
                                     : 1;
        const std::int32_t final_qty = ctx.mil->can_afford_units(ctx.nation_id, ut, qty) ? qty : 1;
        if (!ctx.mil->can_afford_units(ctx.nation_id, ut, final_qty)) break;

        // Comprobar margen de caja y mantenimiento incremental real (dinero y energía).
        const auto ucost = ctx.mil->calculate_unit_cost(ut, final_qty);
        const std::size_t idx_money = static_cast<std::size_t>(economy::ResourceId::Money);
        const std::size_t idx_coal = static_cast<std::size_t>(economy::ResourceId::Coal);
        const std::size_t idx_oil = static_cast<std::size_t>(economy::ResourceId::Oil);
        const std::size_t idx_gas = static_cast<std::size_t>(economy::ResourceId::Gas);
        const auto& udef = military::unit_def(ctx.mil->config(), ut);
        const std::int64_t marginal_money_upkeep =
            static_cast<std::int64_t>(final_qty) * udef.upkeep_per_cycle[idx_money];
        const std::int64_t marginal_energy_upkeep =
            static_cast<std::int64_t>(final_qty) *
            (udef.upkeep_per_cycle[idx_coal] + udef.upkeep_per_cycle[idx_oil] + udef.upkeep_per_cycle[idx_gas]);
        if (!emergency_defense) {
            if ((ne_now->resources[idx_money].stock - ucost[idx_money]) < ctx.config->min_money_reserve) {
                break;
            }
            if (!rich_empire_war && ne_now->balance - marginal_money_upkeep < 0) {
                break;
            }
            if (marginal_energy_upkeep > 0 && en_st.low && !rich_empire_war) {
                break;
            }
        }

        const auto err = ctx.mil->order_unit_production(ctx.nation_id, recruit_pid, ut, final_qty);
        if (!err.is_ok()) {
            ++out_stats.errors;
            break;
        }
        out_stats.recruited += final_qty;
        ++orders;
        ne_now = ctx.econ->nation_economy(ctx.nation_id);

        char det[128], buf[160];
        std::snprintf(det, sizeof(det), "Bal %+lld$/d, mant. %d%% (+%lld$/d)",
                      static_cast<long long>(plan.daily_balance),
                      plan.upkeep_to_income_pct,
                      static_cast<long long>(marginal_money_upkeep));
        std::snprintf(buf, sizeof(buf),
                      "%s recluta %d %s en %s (mant. %d%%, saldo sostenible).",
                      ctx.nation_name(ctx.nation_id),
                      final_qty,
                      udef.name_es,
                      ctx.province_name(recruit_pid),
                      plan.upkeep_to_income_pct);
        decisions.record_detailed(ctx.nation_id, ctx.now, "Economía",
                                  75 + advice.total_modifier, 3,
                                  advice.primary_principle.empty() ? "Solvencia antes que reclutamiento" : advice.primary_principle.c_str(),
                                  det, "Reforzar defensa con sostenibilidad fiscal", buf,
                                  "Unidades más caras exceden presupuesto diario");
    }
}

// ============================================================================
// LogisticsAI (operaciones anfibias estrictamente marítimas)
// ============================================================================

bool LogisticsAI::validate_naval_crossing(
    const AIContext& ctx,
    std::uint32_t fleet_id,
    std::uint16_t dest_province,
    std::int32_t army_cargo_weight,
    std::vector<std::uint32_t>& out_route,
    std::int32_t& out_risk_pct) const noexcept {
    out_route.clear();
    out_risk_pct = 100;
    if (ctx.mil == nullptr || ctx.world == nullptr || ctx.intel == nullptr) return false;
    const military::Army* fleet = ctx.mil->find_army(fleet_id);
    if (fleet == nullptr || !fleet->is_alive() || fleet->domain != military::UnitDomain::Naval) {
        return false;
    }

    const std::int32_t cap = fleet->transport_capacity_total(ctx.mil->config());
    const std::int32_t used = fleet->cargo_used(ctx.mil->config());
    if (cap - used < army_cargo_weight) {
        return false;
    }

    float dist_px = 0.0f;
    std::int64_t travel_sec = 0;
    const auto err = ctx.mil->find_naval_route_to_province(fleet_id, dest_province, out_route, dist_px, travel_sec);
    if (!err.is_ok() || out_route.empty()) {
        return false;
    }
    if (!ctx.mil->naval_graph().validate_path(out_route)) {
        out_route.clear();
        return false;
    }

    // Estimación de riesgo basada en niebla de guerra (contactos navales enemigos conocidos,
    // ponderando proximidad al destino y si el convoy viaja con escolta propia).
    std::int32_t risk = 18;
    const military::Army* fleet_ptr = ctx.mil->find_army(fleet_id);
    bool self_escorted = false;
    if (fleet_ptr != nullptr) {
        for (const auto& ug : fleet_ptr->units) {
            if (ug.quantity > 0 &&
                (ug.type == military::UnitType::Cruiser ||
                 ug.type == military::UnitType::Battleship ||
                 ug.type == military::UnitType::Submarine)) {
                self_escorted = true;
                break;
            }
        }
    }
    const NationIntelView* view = ctx.intel->nation_view(ctx.nation_id);
    if (view != nullptr) {
        std::int32_t naval_threat = 0;
        const float dst_x = ctx.world->provinces[dest_province].center_x;
        const float dst_y = ctx.world->provinces[dest_province].center_y;
        for (const ObservedArmyContact& c : view->observed_contacts) {
            if (c.domain == military::UnitDomain::Naval &&
                ctx.diplo->is_at_war(ctx.nation_id, c.owner_nation)) {
                const military::Army* en = ctx.mil->find_army(c.army_id_hint);
                if (en != nullptr && en->is_alive()) {
                    float ex = 0.0f, ey = 0.0f;
                    ctx.mil->army_world_position(*en, ctx.now, ex, ey);
                    const float d = std::hypot(ex - dst_x, ey - dst_y);
                    const bool en_warship = [&]() {
                        for (const auto& eug : en->units) {
                            if (eug.quantity > 0 &&
                                (eug.type == military::UnitType::Cruiser ||
                                 eug.type == military::UnitType::Battleship ||
                                 eug.type == military::UnitType::Submarine)) {
                                return true;
                            }
                        }
                        return false;
                    }();
                    if (en_warship && d <= 90.0f) {
                        naval_threat += self_escorted ? 8 : 20;
                    } else if (d <= 140.0f) {
                        naval_threat += 8;
                    } else {
                        naval_threat += 4;
                    }
                } else {
                    naval_threat += 6;
                }
            }
        }
        risk += std::min(naval_threat, 48);
        const ProvinceIntel& pi = view->provinces[dest_province];
        if (pi.level != KnowledgeLevel::Unknown && pi.estimated_strength > 20) {
            risk += 22;
        }
    }
    if (dist_px > 420.0f) risk += 12;
    else if (dist_px > 240.0f) risk += 6;
    if (self_escorted) {
        risk -= 18;
    } else {
        // Doctrina naval: contar con escoltas propias en el teatro reduce moderadamente el riesgo.
        for (const military::Army& a : ctx.mil->armies()) {
            if (!a.is_alive() || a.owner_nation != ctx.nation_id || a.domain != military::UnitDomain::Naval) continue;
            bool has_escort = false;
            for (const auto& ug : a.units) {
                if (ug.type == military::UnitType::Cruiser ||
                    ug.type == military::UnitType::Battleship ||
                    ug.type == military::UnitType::Submarine) {
                    has_escort = true;
                    break;
                }
            }
            if (has_escort) {
                risk -= 8;
                break;
            }
        }
    }
    out_risk_pct = clamp_i32(risk, 5, 95);
    return true;
}

// BFS sobre el grafo de adyacencia de provincias: ruta terrestre más corta
// desde cualquier provincia de `from_nation` hasta cualquier provincia de
// `dest_nation`, evitando provincias de naciones en guerra con `mover`
// (no se puede cruzar un enemigo sin ROP; esa ruta se ataca directamente).
// Devuelve la ruta (provincias en orden) o false si no hay conexión segura.
static bool shortest_land_route_avoiding_enemies(
    const world::WorldMap& world,
    std::uint8_t from_nation,
    std::uint8_t dest_nation,
    std::uint8_t mover,
    const DiplomaticSystem& diplo,
    std::vector<std::uint16_t>& out_route) noexcept {
    out_route.clear();
    if (world.provinces.empty() || from_nation == dest_nation) return false;
    const std::size_t n = world.provinces.size();

    // Cola BFS con array plano (evita <queue>).
    std::vector<std::uint16_t> q;
    q.reserve(n);
    std::vector<std::int32_t> prev(n, -1);
    std::vector<char> visited(n, 0);

    for (std::size_t pid = 0U; pid < n; ++pid) {
        if (world.provinces[pid].nation_id == from_nation) {
            q.push_back(static_cast<std::uint16_t>(pid));
            visited[pid] = 1;
        }
    }
    if (q.empty()) return false;

    for (std::size_t qi = 0U; qi < q.size(); ++qi) {
        const std::uint16_t cur = q[qi];
        const std::uint8_t cur_nation = world.provinces[cur].nation_id;
        if (cur_nation == dest_nation) {
            for (std::uint16_t p = cur; p != world::kNoProvince;) {
                out_route.push_back(p);
                const std::int32_t pr = prev[p];
                p = (pr >= 0) ? static_cast<std::uint16_t>(pr) : world::kNoProvince;
            }
            std::reverse(out_route.begin(), out_route.end());
            return true;
        }
        for (const world::ProvinceNeighbor& nb : world.provinces[cur].neighbors) {
            if (nb.province_id >= n || visited[nb.province_id]) continue;
            const std::uint8_t nb_nation = world.provinces[nb.province_id].nation_id;
            // Bloquear provincias de naciones enemigas del mover (salvo el destino).
            if (nb_nation != dest_nation && diplo.is_at_war(mover, nb_nation)) continue;
            visited[nb.province_id] = 1;
            prev[nb.province_id] = static_cast<std::int32_t>(cur);
            q.push_back(nb.province_id);
        }
    }
    return false;
}

// ¿La nación `from_nid` rechazó una propuesta `kind` a `to_nid` en el último
// `window` segundos de mundo? (Consulta del historial de acuerdos.)
static bool recently_rejected_agreement(
    const DiplomaticSystem& diplo,
    std::uint8_t from_nid,
    std::uint8_t to_nid,
    DiplomaticProposalKind kind,
    simulation::WorldTime window,
    simulation::WorldTime now) noexcept {
    const std::size_t hist_cnt = diplo.agreement_history_count();
    const std::size_t scan = std::min<std::size_t>(hist_cnt, 48U);
    for (std::size_t hi = 0U; hi < scan; ++hi) {
        const auto* rec = diplo.recent_agreement(hi);
        if (rec == nullptr) break;
        if (rec->kind == kind &&
            rec->outcome == AgreementOutcome::Rejected &&
            rec->from_nation == from_nid &&
            rec->to_nation == to_nid &&
            (now - rec->resolved_time) < window) {
            return true;
        }
    }
    return false;
}

bool LogisticsAI::plan_and_execute_amphibious(
    const AIContext& ctx,
    const ThreatReport& threats,
    StrategicPlanner& planner,
    DecisionEngine& decisions,
    std::int32_t& out_amphibious_planned) {
    if (ctx.world == nullptr || ctx.mil == nullptr || ctx.diplo == nullptr) return false;

    // 1. Recolectar todas las flotas propias con capacidad de transporte disponibles (por ID para evitar UAF).
    std::vector<std::uint32_t> fleet_ids;
    for (const military::Army& a : ctx.mil->armies()) {
        if (!a.is_alive() || a.owner_nation != ctx.nation_id) continue;
        if (a.domain == military::UnitDomain::Naval &&
            a.transport_capacity_total(ctx.mil->config()) > 0 &&
            a.state != military::OperationalState::InCombat &&
            a.amphibious_state != military::AmphibiousState::Landing &&
            a.amphibious_state != military::AmphibiousState::PreparingLanding) {
            fleet_ids.push_back(a.id);
        }
    }
    const std::uint32_t main_lm = compute_main_landmass_id(*ctx.world);
    bool did_any_action = false;

    // 1b. Gestionar flotas de transporte ya existentes (incluyendo convoyes automáticos
    //     con tropas embarcadas o transportes de escenario/prueba).
    for (std::uint32_t fleet_id : fleet_ids) {
        const military::Army* fleet = ctx.mil->find_army(fleet_id);
        if (fleet == nullptr || !fleet->is_alive()) continue;
        const std::uint16_t fleet_loc = fleet->location_province;

        // Si ya lleva tropas embarcadas, SIEMPRE desembarcar, avanzar al objetivo o reasignar nuevo objetivo
        // (incluso si se encuentra detenida en alta mar con location_province == kNoProvince).
        if (fleet->is_carrying_troops()) {
            if (fleet->state == military::OperationalState::InTransit) continue;
            if (fleet->auto_disembark_pending && fleet->auto_disembark_province != world::kNoProvince) continue;

            // A) Si ya está atracada en una provincia costera enemiga en guerra, desembarcar de inmediato.
            if (fleet_loc != world::kNoProvince && fleet_loc < ctx.world->provinces.size() &&
                ctx.world->provinces[fleet_loc].is_coastal &&
                ctx.diplo->is_at_war(ctx.nation_id, ctx.world->provinces[fleet_loc].nation_id)) {
                const auto derr = ctx.mil->order_disembark(fleet_id, fleet_loc);
                if (derr.is_ok()) {
                    for (Campaign& c : planner.campaigns_mut()) {
                        if (c.is_amphibious && c.transport_fleet_id == fleet_id &&
                            c.status != CampaignStatus::Completed && c.status != CampaignStatus::Cancelled) {
                            c.target_province = fleet_loc;
                            c.target_nation = ctx.world->provinces[fleet_loc].nation_id;
                            c.status = CampaignStatus::Executing;
                        }
                    }
                    char buf[160];
                    std::snprintf(buf, sizeof(buf),
                                  "%s inicia desembarco anfibio en %s con flota #%u.",
                                  ctx.nation_name(ctx.nation_id),
                                  ctx.province_name(fleet_loc),
                                  fleet_id);
                    decisions.record_direct(ctx.nation_id, ctx.now, "Anfibio",
                                            84, 1, "Asalto directo en puerto enemigo", buf);
                    did_any_action = true;
                    continue;
                }
            }

            // B) Verificar si la campaña activa sigue siendo válida.
            bool handled_campaign = false;
            for (Campaign& c : planner.campaigns_mut()) {
                if (!c.is_amphibious || c.transport_fleet_id != fleet_id) continue;
                if (c.status == CampaignStatus::Completed || c.status == CampaignStatus::Cancelled) continue;

                const bool target_still_enemy = (c.target_province < ctx.world->provinces.size() &&
                                                 ctx.world->provinces[c.target_province].is_coastal &&
                                                 ctx.diplo->is_at_war(ctx.nation_id, ctx.world->provinces[c.target_province].nation_id));
                if (!target_still_enemy) {
                    c.status = CampaignStatus::Completed;
                    continue;
                }
                if (fleet_loc == c.target_province) {
                    if (ctx.mil->order_disembark(fleet_id, c.target_province).is_ok()) {
                        c.status = CampaignStatus::Executing;
                        did_any_action = true;
                        handled_campaign = true;
                        break;
                    }
                } else {
                    std::vector<std::uint32_t> nroute;
                    std::int32_t risk = 0;
                    if (validate_naval_crossing(ctx, fleet_id, c.target_province, 0, nroute, risk)) {
                        if (ctx.mil->issue_move_order(fleet_id, c.target_province).is_ok()) {
                            c.naval_route = nroute;
                            c.status = CampaignStatus::Executing;
                            did_any_action = true;
                            handled_campaign = true;
                            break;
                        }
                    } else {
                        c.status = CampaignStatus::Cancelled;
                    }
                }
            }
            if (handled_campaign) continue;

            // C) Flota embarcada sin campaña activa o cuyo objetivo se perdió: reasignar nueva isla/costa enemiga.
            const std::uint32_t fleet_comp = (fleet->naval_node_id != military::kInvalidNavalNode &&
                                              ctx.mil->naval_graph().node(fleet->naval_node_id) != nullptr)
                                                 ? ctx.mil->naval_graph().node(fleet->naval_node_id)->water_component
                                                 : 0U;
            float fl_x = 0.0f, fl_y = 0.0f;
            ctx.mil->army_world_position(*fleet, ctx.now, fl_x, fl_y);
            struct CoastalCand {
                std::uint16_t pid;
                std::uint8_t nid;
                float dist_sq;
                bool is_island;
            };
            std::vector<CoastalCand> rcands;
            rcands.reserve(32U);
            for (const world::Province& p : ctx.world->provinces) {
                if (!p.is_coastal || p.nation_id == ctx.nation_id || p.nation_id >= kMaxAINations) continue;
                if (!ctx.diplo->is_at_war(ctx.nation_id, p.nation_id)) continue;
                const auto& ports = ctx.mil->naval_graph().ports_for_province(p.id);
                if (ports.empty()) continue;
                bool comp_ok = (fleet_comp == 0U);
                if (!comp_ok) {
                    for (std::uint32_t pn : ports) {
                        if (const auto* nd = ctx.mil->naval_graph().node(pn)) {
                            if (nd->water_component == fleet_comp) { comp_ok = true; break; }
                        }
                    }
                }
                if (!comp_ok) continue;
                const float dx = p.center_x - fl_x;
                const float dy = p.center_y - fl_y;
                const bool is_isl = is_real_island_province(*ctx.world, main_lm, p.id);
                rcands.push_back({p.id, p.nation_id, dx * dx + dy * dy - (is_isl ? 32000.0f : 0.0f), is_isl});
            }
            std::sort(rcands.begin(), rcands.end(), [](const CoastalCand& a, const CoastalCand& b) {
                return a.dist_sq < b.dist_sq;
            });

            std::uint16_t retgt_pid = world::kNoProvince;
            std::uint8_t retgt_nid = world::kNoNation;
            std::int32_t retgt_score = 999999;
            std::vector<std::uint32_t> retgt_route;
            const std::size_t rlim = std::min<std::size_t>(rcands.size(), 20U);
            for (std::size_t ri = 0U; ri < rlim; ++ri) {
                std::vector<std::uint32_t> nroute;
                std::int32_t risk = 0;
                if (!validate_naval_crossing(ctx, fleet_id, rcands[ri].pid, 0, nroute, risk)) continue;
                const std::int32_t sc = risk + static_cast<std::int32_t>(nroute.size()) * 4 - (rcands[ri].is_island ? 34 : 0);
                if (sc < retgt_score) {
                    retgt_score = sc;
                    retgt_route = std::move(nroute);
                    retgt_pid = rcands[ri].pid;
                    retgt_nid = rcands[ri].nid;
                }
            }
            if (retgt_pid != world::kNoProvince) {
                const std::uint16_t origin_pid = (fleet_loc != world::kNoProvince) ? fleet_loc : retgt_pid;
                Campaign* camp = planner.create_or_update_campaign(
                    CampaignKind::AmphibiousInvasion, retgt_nid, retgt_pid, origin_pid,
                    std::max(1, fleet->cargo_used(ctx.mil->config())) * 5, 30, true, ctx.now,
                    "Flota embarcada redirigida a objetivo costero",
                    "Objetivo capturado o perdido",
                    "Evitar transportes varados con tropas a bordo");
                if (camp != nullptr) {
                    camp->transport_fleet_id = fleet_id;
                    camp->naval_route = retgt_route;
                    camp->embarked = true;
                    camp->status = CampaignStatus::Executing;
                }
                if (ctx.mil->issue_move_order(fleet_id, retgt_pid).is_ok()) {
                    did_any_action = true;
                    continue;
                }
            } else if (fleet_loc != world::kNoProvince && fleet_loc < ctx.world->provinces.size() &&
                       ctx.world->provinces[fleet_loc].nation_id == ctx.nation_id) {
                // No quedan enemigos costeros alcanzables: desembarcar en puerto amigo para liberar tropas.
                if (ctx.mil->order_disembark(fleet_id, fleet_loc).is_ok()) {
                    did_any_action = true;
                }
            }
            continue;
        }

        // Un transporte automático vacío no espera en puerto: el motor lo desmantela solo.
        if (fleet->is_auto_transport) continue;

        // 2. Flota vacía (escenarios/pruebas): buscar provincia costera/isla enemiga en guerra accesible por mar.
        //    Pre-filtrar por cuenca marítima (O(1)) y ordenar por distancia para evitar docenas de A* sobre 1478 nodos.
        if (fleet_loc == world::kNoProvince) continue;
        if (fleet->state == military::OperationalState::InTransit) continue;
        const std::uint32_t fleet_comp = (fleet->naval_node_id != military::kInvalidNavalNode &&
                                          ctx.mil->naval_graph().node(fleet->naval_node_id) != nullptr)
                                             ? ctx.mil->naval_graph().node(fleet->naval_node_id)->water_component
                                             : 0U;
        float fl_x = 0.0f, fl_y = 0.0f;
        ctx.mil->army_world_position(*fleet, ctx.now, fl_x, fl_y);
        struct EmptySeaCand {
            std::uint16_t pid;
            std::uint8_t nid;
            float dist_sq;
            bool is_island;
        };
        std::vector<EmptySeaCand> cands;
        cands.reserve(32U);
        for (const world::Province& p : ctx.world->provinces) {
            if (!p.is_coastal || p.nation_id == ctx.nation_id || p.nation_id >= kMaxAINations) continue;
            if (!ctx.diplo->is_at_war(ctx.nation_id, p.nation_id)) continue;
            const auto& ports = ctx.mil->naval_graph().ports_for_province(p.id);
            if (ports.empty()) continue;
            bool comp_ok = (fleet_comp == 0U);
            if (!comp_ok) {
                for (std::uint32_t pn : ports) {
                    if (const auto* nd = ctx.mil->naval_graph().node(pn)) {
                        if (nd->water_component == fleet_comp) { comp_ok = true; break; }
                    }
                }
            }
            if (!comp_ok) continue;
            const float dx = p.center_x - fl_x;
            const float dy = p.center_y - fl_y;
            const bool is_isl = is_real_island_province(*ctx.world, main_lm, p.id);
            cands.push_back({p.id, p.nation_id, dx * dx + dy * dy - (is_isl ? 32000.0f : 0.0f), is_isl});
        }
        if (cands.empty()) continue;
        std::sort(cands.begin(), cands.end(), [](const EmptySeaCand& a, const EmptySeaCand& b) {
            return a.dist_sq < b.dist_sq;
        });

        std::uint16_t target_pid = world::kNoProvince;
        std::uint8_t target_nid = world::kNoNation;
        std::int32_t best_risk = 999;
        std::int32_t best_score = 999999;
        std::vector<std::uint32_t> best_route;
        const std::size_t clim = std::min<std::size_t>(cands.size(), 20U);
        for (std::size_t ci = 0U; ci < clim; ++ci) {
            std::vector<std::uint32_t> nroute;
            std::int32_t risk = 0;
            if (!validate_naval_crossing(ctx, fleet_id, cands[ci].pid, 1, nroute, risk)) continue;
            const std::int32_t sc = risk + static_cast<std::int32_t>(nroute.size()) * 4 - (cands[ci].is_island ? 34 : 0);
            if (sc < best_score) {
                best_score = sc;
                best_risk = risk;
                best_route = std::move(nroute);
                target_pid = cands[ci].pid;
                target_nid = cands[ci].nid;
            }
        }
        if (target_pid == world::kNoProvince || best_risk >= 92) continue;

        // 3. Buscar ejército terrestre compatible en el puerto actual de la flota.
        //    Permitir embarque de excedentes desde puertos seguros/islas conquistadas (ej. Irlanda -> Gran Bretaña).
        const std::int32_t total_land_u = count_nation_land_units(ctx);
        const std::int32_t own_prov_cnt_amp = std::max<std::int32_t>(1, ctx.own_province_count());
        auto land_units_in_prov = [&](std::uint16_t pid) noexcept -> std::int32_t {
            std::int32_t sum = 0;
            for (const military::Army& ar : ctx.mil->armies()) {
                if (ar.is_alive() && ar.owner_nation == ctx.nation_id &&
                    ar.domain == military::UnitDomain::Land &&
                    ar.location_province == pid) {
                    sum += ar.total_quantity();
                }
            }
            return sum;
        };

        std::uint32_t passenger_id = military::kInvalidMilitaryId;
        std::int32_t passenger_weight = 0;
        const std::int32_t free_cap = fleet->transport_capacity_total(ctx.mil->config()) - fleet->cargo_used(ctx.mil->config());
        auto touches_war_prov = [&](std::uint16_t pid) noexcept -> bool {
            if (pid >= ctx.world->provinces.size()) return false;
            for (const world::ProvinceNeighbor& nb : ctx.world->provinces[pid].neighbors) {
                if (nb.province_id < ctx.world->provinces.size() &&
                    ctx.diplo->is_at_war(ctx.nation_id, ctx.world->provinces[nb.province_id].nation_id)) {
                    return true;
                }
            }
            return false;
        };
        const bool port_touches_war = touches_war_prov(fleet_loc);
        const std::int32_t base_floor = compute_province_garrison_floor(
            ctx, fleet_loc, world::kNoProvince, threats, total_land_u);
        const std::int32_t fleet_loc_floor = (!port_touches_war && own_prov_cnt_amp >= 3)
                                                 ? std::min<std::int32_t>(base_floor, 1)
                                                 : base_floor;
        const std::int32_t fleet_loc_units = land_units_in_prov(fleet_loc);

        std::vector<std::uint32_t> cand_ids;
        cand_ids.reserve(16U);
        for (const military::Army& a : ctx.mil->armies()) {
            if (!a.is_alive() || a.owner_nation != ctx.nation_id) continue;
            if (a.domain != military::UnitDomain::Land || a.location_province != fleet_loc) continue;
            if (a.state != military::OperationalState::Active) continue;
            if (a.delay_event_id != simulation::kInvalidEventId && a.delay_until_time > ctx.now) continue;
            cand_ids.push_back(a.id);
        }
        for (std::uint32_t cid : cand_ids) {
            const military::Army* a = ctx.mil->find_army(cid);
            if (a == nullptr || !a->is_alive()) continue;
            const std::int32_t aq = a->total_quantity();
            const std::int32_t max_spare_from_port = std::max<std::int32_t>(0, fleet_loc_units - fleet_loc_floor);
            std::int32_t w = 0;
            bool has_railgun = false;
            for (const auto& ug : a->units) {
                if (ug.type == military::UnitType::RailroadGun) { has_railgun = true; break; }
                w += ug.quantity * ctx.mil->config().units[static_cast<std::size_t>(ug.type)].cargo_weight;
            }
            if (has_railgun) continue;
            if (w > 0 && w <= free_cap && aq <= max_spare_from_port && aq >= 1) {
                passenger_id = a->id;
                passenger_weight = w;
                break;
            }
            if (max_spare_from_port >= 2 && free_cap > 0) {
                for (const auto& ug : a->units) {
                    const std::int32_t uw = ctx.mil->config().units[static_cast<std::size_t>(ug.type)].cargo_weight;
                    if (uw > 0 && free_cap >= uw && ug.quantity >= 2 &&
                        (ug.type == military::UnitType::Infantry ||
                         ug.type == military::UnitType::Cavalry ||
                         ug.type == military::UnitType::ArmoredCar)) {
                        const std::int32_t take_qty = std::min(
                            std::min(ug.quantity - 1, free_cap / uw),
                            max_spare_from_port);
                        if (take_qty >= 2) {
                            std::uint32_t det_id = military::kInvalidMilitaryId;
                            if (ctx.mil->split_army(a->id, ug.type, take_qty, det_id).is_ok() &&
                                det_id != military::kInvalidMilitaryId) {
                                passenger_id = det_id;
                                passenger_weight = take_qty * uw;
                                break;
                            }
                        }
                    }
                }
                if (passenger_id != military::kInvalidMilitaryId) break;
            }
        }
        if (passenger_id == military::kInvalidMilitaryId) {
            // A) Si el transporte está en un puerto sin excedentes, primero buscar otro puerto amigo
            //    en la misma cuenca marítima con >= 2 tropas libres y reubicar el transporte allí.
            std::uint16_t better_port = world::kNoProvince;
            std::int32_t best_port_spare = 1;
            for (const world::Province& pr : ctx.world->provinces) {
                if (pr.nation_id != ctx.nation_id || !pr.is_coastal || pr.id == fleet_loc) continue;
                const auto& pports = ctx.mil->naval_graph().ports_for_province(pr.id);
                if (pports.empty()) continue;
                bool comp_ok = (fleet_comp == 0U);
                if (!comp_ok) {
                    for (std::uint32_t pn : pports) {
                        if (const auto* nd = ctx.mil->naval_graph().node(pn)) {
                            if (nd->water_component == fleet_comp) { comp_ok = true; break; }
                        }
                    }
                }
                if (!comp_ok) continue;
                const std::int32_t u_here = land_units_in_prov(pr.id);
                const std::int32_t fl_here = touches_war_prov(pr.id)
                                                 ? compute_province_garrison_floor(ctx, pr.id, world::kNoProvince, threats, total_land_u)
                                                 : 1;
                const std::int32_t sp = u_here - fl_here;
                if (sp > best_port_spare) {
                    best_port_spare = sp;
                    better_port = pr.id;
                }
            }
            if (better_port != world::kNoProvince && ctx.mil->issue_move_order(fleet_id, better_port).is_ok()) {
                did_any_action = true;
                continue;
            }

            // B) Acercar excedentes ociosos al puerto (incluyendo islas conquistadas como Irlanda).
            std::vector<std::uint32_t> pull_ids;
            for (const military::Army& a : ctx.mil->armies()) {
                if (!a.is_alive() || a.owner_nation != ctx.nation_id) continue;
                if (a.domain != military::UnitDomain::Land || a.state != military::OperationalState::Active) continue;
                if (a.location_province == fleet_loc || a.location_province == world::kNoProvince) continue;
                if (a.delay_event_id != simulation::kInvalidEventId && a.delay_until_time > ctx.now) continue;
                pull_ids.push_back(a.id);
            }
            for (std::uint32_t pid_army : pull_ids) {
                const military::Army* a = ctx.mil->find_army(pid_army);
                if (a == nullptr || !a->is_alive()) continue;
                const std::uint16_t src_prov = a->location_province;
                if (touches_war_prov(src_prov)) continue;

                const std::int32_t src_units = land_units_in_prov(src_prov);
                const std::int32_t src_floor = (own_prov_cnt_amp >= 3)
                                                   ? std::min<std::int32_t>(1, compute_province_garrison_floor(ctx, src_prov, world::kNoProvince, threats, total_land_u))
                                                   : compute_province_garrison_floor(ctx, src_prov, world::kNoProvince, threats, total_land_u);
                const std::int32_t spare = src_units - src_floor;
                if (spare < 2) continue;

                std::uint32_t marcher_id = a->id;
                if (a->total_quantity() > spare) {
                    military::UnitType stype = military::UnitType::Infantry;
                    std::int32_t sqty = 0;
                    for (const auto& ug : a->units) {
                        if (ug.type == military::UnitType::RailroadGun) continue;
                        if (ug.type == military::UnitType::Infantry && ug.quantity >= 3) {
                            stype = ug.type;
                            sqty = ug.quantity;
                            break;
                        }
                        if (ug.quantity > sqty) {
                            stype = ug.type;
                            sqty = ug.quantity;
                        }
                    }
                    const std::int32_t split_q = std::min(spare, sqty - 1);
                    if (split_q < 2) continue;
                    std::uint32_t det_id = military::kInvalidMilitaryId;
                    if (!ctx.mil->split_army(a->id, stype, split_q, det_id).is_ok() ||
                        det_id == military::kInvalidMilitaryId) {
                        continue;
                    }
                    marcher_id = det_id;
                }

                std::vector<std::uint16_t> route;
                float dist = 0.0f;
                std::int64_t secs = 0;
                if (ctx.mil->find_route(marcher_id, fleet_loc, route, dist, secs).is_ok() && !route.empty()) {
                    if (ctx.mil->issue_move_order(marcher_id, fleet_loc).is_ok()) {
                        did_any_action = true;
                        break;
                    }
                }
            }
            continue;
        }

        const auto dc = build_doctrine_ctx(ctx, EconomicPlan{}, threats, true, false, true, best_risk >= 65);
        const auto adv = ctx.doctrine->evaluate_context(DoctrineCategory::Naval, dc);

        const auto eerr = ctx.mil->order_embark(passenger_id, fleet_id);
        if (!eerr.is_ok()) continue;

        Campaign* camp = planner.create_or_update_campaign(
            CampaignKind::AmphibiousInvasion, target_nid, target_pid, fleet_loc,
            passenger_weight * 5, best_risk, true, ctx.now,
            "Embarque completado y ruta marítima libre",
            "Superioridad naval rival o pérdida de transporte",
            "Cruce validado sobre grafo marítimo sin tierra");
        if (camp != nullptr) {
            camp->transport_fleet_id = fleet_id;
            camp->assigned_armies.push_back(passenger_id);
            camp->naval_route = best_route;
            camp->embarked = true;
            camp->status = CampaignStatus::Gathering;
        }
        if (ctx.mil->issue_move_order(fleet_id, target_pid).is_ok() && camp != nullptr) {
            camp->status = CampaignStatus::Executing;
        }
        ++out_amphibious_planned;
        did_any_action = true;

        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "%s embarca tropas en %s para invasión anfibia a %s (riesgo %d%%, ruta naval %u nod.).",
                      ctx.nation_name(ctx.nation_id),
                      ctx.province_name(fleet_loc),
                      ctx.province_name(target_pid),
                      best_risk,
                      static_cast<unsigned int>(best_route.size()));
        decisions.record_direct(ctx.nation_id, ctx.now, "Anfibio",
                                78 + adv.total_modifier, 2,
                                adv.primary_principle.empty() ? "Seguridad de convoyes anfibios" : adv.primary_principle.c_str(),
                                buf);
    }

    // 4. Embarque automático (sin buques de transporte manuales):
    //    Cuando estamos en guerra con enemigos costeros o insulares sin acceso terrestre directo,
    //    despachar fuerzas de asalto por tierra hacia puerto y cruzar por mar mediante convoy automático.
    const std::int32_t max_auto_amphib = (ctx.own_province_count() >= 12) ? 3 : 2;
    if (threats.active_war_fronts > 0 && out_amphibious_planned < max_auto_amphib) {
        const std::size_t total_p = ctx.world->provinces.size();
        const NationIntelView* aview = (ctx.intel != nullptr) ? ctx.intel->nation_view(ctx.nation_id) : nullptr;
        std::vector<char> targeted_prov(total_p, 0);
        std::int32_t active_convoys = 0;
        for (const military::Army& ar : ctx.mil->armies()) {
            if (!ar.is_alive() || ar.owner_nation != ctx.nation_id) continue;
            if (ar.domain == military::UnitDomain::Naval && (ar.is_carrying_troops() || ar.is_auto_transport)) {
                ++active_convoys;
                if (ar.auto_disembark_province < total_p) targeted_prov[ar.auto_disembark_province] = 1;
                if (ar.auto_disembark_final_province < total_p) targeted_prov[ar.auto_disembark_final_province] = 1;
            } else if (ar.domain == military::UnitDomain::Land && ar.auto_embark_pending) {
                ++active_convoys;
                if (ar.auto_embark_dest_province < total_p) targeted_prov[ar.auto_embark_dest_province] = 1;
                if (ar.destination_province < total_p) targeted_prov[ar.destination_province] = 1;
            }
        }
        for (const Campaign& cp : planner.campaigns()) {
            if (cp.is_amphibious && cp.status != CampaignStatus::Completed && cp.status != CampaignStatus::Cancelled) {
                if (cp.target_province < total_p) targeted_prov[cp.target_province] = 1;
            }
        }

        if (active_convoys < max_auto_amphib) {
            struct SeaTargetCand {
                std::uint16_t pid;
                std::uint8_t nid;
                std::int32_t est_def;
                std::int32_t score;
                bool is_island;
            };
            std::vector<SeaTargetCand> targets;
            targets.reserve(32U);
            for (const world::Province& pr : ctx.world->provinces) {
                if (!pr.is_coastal || pr.nation_id == ctx.nation_id || pr.nation_id >= kMaxAINations) continue;
                if (!ctx.diplo->is_at_war(ctx.nation_id, pr.nation_id)) continue;
                if (targeted_prov[pr.id]) continue;
                if (ctx.mil->naval_graph().primary_port_for_province(pr.id) == military::kInvalidNavalNode) continue;

                const bool is_isl = is_real_island_province(*ctx.world, main_lm, pr.id);
                std::int32_t est_def = 4;
                if (aview != nullptr && pr.id < aview->provinces.size()) {
                    const ProvinceIntel& pi = aview->provinces[pr.id];
                    if (pi.level != KnowledgeLevel::Unknown) {
                        est_def = std::max(0, pi.estimated_strength);
                    }
                }
                std::int32_t sc = is_isl ? 65 : 20;
                if (pr.id == ctx.capital_province(pr.nation_id)) sc += 25;
                sc -= est_def * 3;
                if (ctx.diplo->relation(ctx.nation_id, pr.nation_id).shared_borders == 0U) sc += 25;
                targets.push_back({pr.id, pr.nation_id, est_def, sc, is_isl});
            }
            if (!targets.empty()) {
                std::sort(targets.begin(), targets.end(), [](const SeaTargetCand& l, const SeaTargetCand& r) {
                    return l.score > r.score;
                });

                const std::int32_t total_land_u = count_nation_land_units(ctx);
                const std::int32_t own_prov_cnt = std::max<std::int32_t>(1, ctx.own_province_count());
                auto land_units_at = [&](std::uint16_t pid) noexcept -> std::int32_t {
                    std::int32_t sum = 0;
                    for (const military::Army& ar : ctx.mil->armies()) {
                        if (ar.is_alive() && ar.owner_nation == ctx.nation_id &&
                            ar.domain == military::UnitDomain::Land &&
                            ar.location_province == pid) {
                            sum += ar.total_quantity();
                        }
                    }
                    return sum;
                };
                auto touches_war_p = [&](std::uint16_t pid) noexcept -> bool {
                    if (pid >= ctx.world->provinces.size()) return false;
                    for (const world::ProvinceNeighbor& nb : ctx.world->provinces[pid].neighbors) {
                        if (nb.province_id < ctx.world->provinces.size() &&
                            ctx.diplo->is_at_war(ctx.nation_id, ctx.world->provinces[nb.province_id].nation_id)) {
                            return true;
                        }
                    }
                    return false;
                };

                struct SpareArmyCand {
                    std::uint32_t id;
                    std::uint16_t prov;
                    std::int32_t spare;
                    std::int32_t floor_keep;
                    bool is_coastal;
                };
                std::vector<SpareArmyCand> pool;
                pool.reserve(24U);
                for (const military::Army& ar : ctx.mil->armies()) {
                    if (!ar.is_alive() || ar.owner_nation != ctx.nation_id) continue;
                    if (ar.domain != military::UnitDomain::Land || ar.state != military::OperationalState::Active) continue;
                    if (ar.location_province == world::kNoProvince || ar.active_battle_id != military::kInvalidMilitaryId) continue;
                    if (ar.amphibious_state != military::AmphibiousState::None || ar.auto_embark_pending) continue;
                    if (ar.delay_event_id != simulation::kInvalidEventId && ar.delay_until_time > ctx.now) continue;
                    bool has_railgun = false;
                    bool has_frontline = false;
                    for (const auto& ug : ar.units) {
                        if (ug.type == military::UnitType::RailroadGun) { has_railgun = true; break; }
                        if (ug.quantity > 0 && ug.type != military::UnitType::Artillery) has_frontline = true;
                    }
                    if (has_railgun || !has_frontline) continue;
                    const std::uint16_t sp = ar.location_province;
                    if (touches_war_p(sp)) continue;
                    const std::int32_t base_fl = compute_province_garrison_floor(ctx, sp, world::kNoProvince, threats, total_land_u);
                    const std::int32_t fl = (own_prov_cnt >= 3) ? std::min<std::int32_t>(base_fl, 1) : base_fl;
                    const std::int32_t avail = land_units_at(sp) - fl;
                    if (avail >= 2) {
                        pool.push_back({ar.id, sp, std::min(avail, ar.total_quantity()), fl, ctx.world->provinces[sp].is_coastal});
                    }
                }
                std::sort(pool.begin(), pool.end(), [](const SpareArmyCand& l, const SpareArmyCand& r) {
                    if (l.is_coastal != r.is_coastal) return l.is_coastal > r.is_coastal;
                    return l.spare > r.spare;
                });

                const std::size_t tlim = std::min<std::size_t>(targets.size(), 8U);
                const std::size_t alim = std::min<std::size_t>(pool.size(), 10U);
                std::vector<char> army_used(pool.size(), 0);
                auto launch_amphib_cand = [&](std::size_t ai_idx, const SeaTargetCand& tgt, std::int32_t send_cap) -> bool {
                    const SpareArmyCand& ac = pool[ai_idx];
                    const military::Army* base_army = ctx.mil->find_army(ac.id);
                    if (base_army == nullptr || !base_army->is_alive()) return false;

                    // Solo cruzar por mar si no existe ruta terrestre directa.
                    std::vector<std::uint16_t> land_route;
                    float ldist = 0.0f;
                    std::int64_t lsec = 0;
                    if (ctx.mil->find_route(ac.id, tgt.pid, land_route, ldist, lsec).is_ok() && !land_route.empty()) {
                        return false;
                    }

                    std::uint16_t emb_p = world::kNoProvince, dis_p = world::kNoProvince, fin_p = world::kNoProvince;
                    std::uint32_t emb_n = military::kInvalidNavalNode, land_n = military::kInvalidNavalNode;
                    std::vector<std::uint16_t> cross_route;
                    std::int64_t total_sec = 0;
                    if (!ctx.mil->plan_auto_sea_crossing(*base_army, tgt.pid, emb_p, emb_n, land_n,
                                                         dis_p, fin_p, cross_route, total_sec)) {
                        return false;
                    }

                    std::uint32_t assault_id = ac.id;
                    const std::int32_t actual_send = std::min(ac.spare, send_cap);
                    if (actual_send < 2) return false;
                    if (base_army->total_quantity() > actual_send) {
                        military::UnitType stype = military::UnitType::Infantry;
                        std::int32_t sqty = 0;
                        for (const auto& ug : base_army->units) {
                            if (ug.type == military::UnitType::RailroadGun) continue;
                            if (ug.type == military::UnitType::Infantry && ug.quantity >= actual_send) {
                                stype = ug.type;
                                sqty = ug.quantity;
                                break;
                            }
                            if (ug.quantity > sqty) {
                                stype = ug.type;
                                sqty = ug.quantity;
                            }
                        }
                        const std::int32_t split_q = std::min(actual_send, sqty - 1);
                        if (split_q >= 2) {
                            std::uint32_t det_id = military::kInvalidMilitaryId;
                            if (ctx.mil->split_army(ac.id, stype, split_q, det_id).is_ok() &&
                                det_id != military::kInvalidMilitaryId) {
                                assault_id = det_id;
                            }
                        }
                    }

                    if (!ctx.mil->issue_move_order(assault_id, tgt.pid).is_ok()) return false;
                    Campaign* camp = planner.create_or_update_campaign(
                        CampaignKind::AmphibiousInvasion, tgt.nid, tgt.pid, emb_p,
                        actual_send * 5, 35, true, ctx.now,
                        "Embarque automático directo hacia objetivo marítimo",
                        "Fuerza interceptada en el mar",
                        "Cruce automático S1914 con convoy temporal");
                    if (camp != nullptr) {
                        camp->assigned_armies.push_back(assault_id);
                        camp->status = CampaignStatus::Executing;
                    }
                    army_used[ai_idx] = 1;
                    targeted_prov[tgt.pid] = 1;
                    ++out_amphibious_planned;
                    ++active_convoys;
                    did_any_action = true;
                    char buf[160];
                    std::snprintf(buf, sizeof(buf),
                                  "%s embarca automáticamente %d uds hacia %s (%s).",
                                  ctx.nation_name(ctx.nation_id),
                                  actual_send,
                                  ctx.province_name(tgt.pid),
                                  tgt.is_island ? "asalto insular" : "invasión costera");
                    decisions.record_direct(ctx.nation_id, ctx.now, "Anfibio", 82, 2,
                                            "Desembarco anfibio con embarque automático", buf);
                    return true;
                };

                bool has_friendly_warship = false;
                for (const military::Army& ar : ctx.mil->armies()) {
                    if (ar.is_alive() && ar.owner_nation == ctx.nation_id &&
                        ar.domain == military::UnitDomain::Naval &&
                        army_has_warship(ar)) {
                        has_friendly_warship = true;
                        break;
                    }
                }

                for (std::size_t ti = 0U; ti < tlim && out_amphibious_planned < max_auto_amphib && active_convoys < max_auto_amphib; ++ti) {
                    const SeaTargetCand& tgt = targets[ti];
                    const std::int32_t min_force = std::clamp<std::int32_t>(tgt.est_def + 2, 2, 8);
                    const std::int32_t single_req = has_friendly_warship
                        ? std::max<std::int32_t>(2, min_force - 1)
                        : min_force;
                    const std::int32_t desired_send = std::clamp<std::int32_t>(
                        std::max<std::int32_t>(min_force, tgt.est_def + 4), 2, 14);
                    bool launched = false;
                    for (std::size_t ai_idx = 0U; ai_idx < alim; ++ai_idx) {
                        if (army_used[ai_idx]) continue;
                        const SpareArmyCand& ac = pool[ai_idx];
                        if (ac.spare < single_req && !(tgt.est_def <= 1 && ac.spare >= 2)) continue;
                        if (launch_amphib_cand(ai_idx, tgt, desired_send)) {
                            launched = true;
                            break;
                        }
                    }
                    // Si ninguna pila aislada alcanza `min_force` (p. ej. fuerzas en 3-5 uds. frente a isla),
                    // coordinar hasta 3 destacamentos simultáneos que sumen suficiente poder de asalto.
                    const std::int32_t slots_left = max_auto_amphib - active_convoys;
                    if (!launched && slots_left >= 2) {
                        const std::int32_t coord_req = has_friendly_warship
                            ? std::max<std::int32_t>(2, min_force - 1)
                            : min_force;
                        std::vector<std::size_t> wave;
                        std::int32_t wave_sum = 0;
                        const std::size_t max_wave = static_cast<std::size_t>(std::min<std::int32_t>(slots_left, 3));
                        for (std::size_t ai_idx = 0U; ai_idx < alim && wave.size() < max_wave; ++ai_idx) {
                            if (army_used[ai_idx]) continue;
                            const SpareArmyCand& ac = pool[ai_idx];
                            if (ac.spare < 2) continue;
                            const military::Army* base_army = ctx.mil->find_army(ac.id);
                            if (base_army == nullptr || !base_army->is_alive()) continue;
                            std::vector<std::uint16_t> land_route;
                            float ldist = 0.0f;
                            std::int64_t lsec = 0;
                            if (ctx.mil->find_route(ac.id, tgt.pid, land_route, ldist, lsec).is_ok() && !land_route.empty()) {
                                continue;
                            }
                            std::uint16_t emb_p = world::kNoProvince, dis_p = world::kNoProvince, fin_p = world::kNoProvince;
                            std::uint32_t emb_n = military::kInvalidNavalNode, land_n = military::kInvalidNavalNode;
                            std::vector<std::uint16_t> cross_route;
                            std::int64_t total_sec = 0;
                            if (!ctx.mil->plan_auto_sea_crossing(*base_army, tgt.pid, emb_p, emb_n, land_n,
                                                                 dis_p, fin_p, cross_route, total_sec)) {
                                continue;
                            }
                            wave.push_back(ai_idx);
                            wave_sum += ac.spare;
                            if (wave_sum >= coord_req) break;
                        }
                        if (wave_sum >= coord_req && !wave.empty()) {
                            for (std::size_t w_idx : wave) {
                                if (active_convoys >= max_auto_amphib || out_amphibious_planned >= max_auto_amphib) break;
                                launch_amphib_cand(w_idx, tgt, desired_send);
                            }
                        }
                    }
                }
            }
        }
    }
    return did_any_action;
}

bool LogisticsAI::plan_sea_transit(
    const AIContext& ctx,
    const ThreatReport& threats,
    StrategicPlanner& planner,
    DecisionEngine& decisions,
    std::int32_t& out_transit_planned) {
    if (ctx.world == nullptr || ctx.mil == nullptr || ctx.diplo == nullptr) return false;
    (void)threats;
    if (out_transit_planned >= 1) return false;  // Un tránsito por evaluación.

    // Clasifica una nación respecto a mí: true = neutral bloqueante (sin tránsito).
    auto is_neutral_blocker = [&](std::uint8_t nid) noexcept -> bool {
        if (nid == ctx.nation_id) return false;
        if (ctx.diplo->is_at_war(ctx.nation_id, nid)) return false;
        if (ctx.diplo->can_transit(ctx.nation_id, nid)) return false;
        if (ctx.diplo->is_vassal_of(ctx.nation_id, nid) ||
            ctx.diplo->is_vassal_of(nid, ctx.nation_id)) {
            return false;
        }
        return true;
    };

    // La ruta terrestre segura más corta hasta `target_pid` cruza algún neutral?
    // Devuelve el primer bloqueador encontrado (o kNoNation).
    auto first_blocker_on_route = [&](std::uint16_t target_pid) noexcept -> std::uint8_t {
        std::vector<std::uint16_t> route;
        if (!shortest_land_route_avoiding_enemies(
                *ctx.world, ctx.nation_id, ctx.world->provinces[target_pid].nation_id,
                ctx.nation_id, *ctx.diplo, route)) {
            return world::kNoNation;
        }
        // La ruta empieza en mis provincias; recorrer hasta el destino.
        for (std::size_t i = 0U; i < route.size(); ++i) {
            const std::uint16_t pid = route[i];
            if (pid >= ctx.world->provinces.size()) continue;
            const std::uint8_t nid = ctx.world->provinces[pid].nation_id;
            if (nid == ctx.nation_id || nid == ctx.world->provinces[target_pid].nation_id) continue;
            if (is_neutral_blocker(nid)) return nid;
        }
        return world::kNoNation;
    };

    // Ejércitos comprometidos en alguna campaña: no tocarlos (embarcarlos
    // descarrilaría la campaña terrestre que los está usando).
    std::vector<char> army_in_campaign(ctx.mil->armies().size(), 0);
    for (const Campaign& c : planner.campaigns()) {
        if (c.status == CampaignStatus::Completed || c.status == CampaignStatus::Cancelled) continue;
        for (std::uint32_t aid : c.assigned_armies) {
            if (aid < army_in_campaign.size()) army_in_campaign[aid] = 1;
        }
    }
    auto is_free_army = [&](const military::Army& ar) {
        return ar.id < army_in_campaign.size() && !army_in_campaign[ar.id];
    };

    // --- Fase 1: completar tránsitos en curso. ------------------------
    // Una flota con tropas embarcadas atracada en una costa y sin plan de
    // desembarco automático: desembarcar aquí. Las flotas que navegan bajo el
    // plan automático del motor (auto_disembark_pending) ya se gestionan
    // solas al atracar.
    for (const military::Army& a : ctx.mil->armies()) {
        if (!a.is_alive() || a.owner_nation != ctx.nation_id) continue;
        if (a.domain != military::UnitDomain::Naval) continue;
        if (!a.is_carrying_troops()) continue;
        if (a.auto_disembark_pending) continue;
        const std::uint16_t docked = a.location_province;
        if (docked == world::kNoProvince || docked >= ctx.world->provinces.size()) continue;
        if (!ctx.world->provinces[docked].is_coastal) continue;
        if (a.amphibious_state == military::AmphibiousState::Landing) continue;
        if (ctx.mil->order_naval_disembark_at_province(a.id, docked).is_ok()) {
            ++out_transit_planned;
            char buf[160];
            std::snprintf(buf, sizeof(buf),
                          "%s desembarca tropas en %s tras tránsito por mar.",
                          ctx.nation_name(ctx.nation_id), ctx.province_name(docked));
            decisions.record_direct(ctx.nation_id, ctx.now, "Tránsito por mar", 80, 2,
                                    "Desembarque tras rodear por mar bloqueadores terrestres", buf);
            return true;
        }
    }

    // --- Fase 2: planificar un nuevo tránsito por mar. ----------------
    // Para una campaña con ruta terrestre bloqueada por un neutral, embarcar
    // un ejército LIBRE en el puerto de embarque y ordenar a la flota navegar
    // hasta una costa más allá del bloqueador con desembarco automático. No
    // se altera el estado de la campaña: la flota lleva la intención en su
    // propia orden de navegación.
    std::vector<std::uint32_t> fleet_ids;
    for (const military::Army& a : ctx.mil->armies()) {
        if (!a.is_alive() || a.owner_nation != ctx.nation_id) continue;
        if (a.domain == military::UnitDomain::Naval &&
            !a.is_auto_transport &&
            a.transport_capacity_total(ctx.mil->config()) > 0 &&
            a.state != military::OperationalState::InCombat &&
            a.amphibious_state != military::AmphibiousState::Landing &&
            a.amphibious_state != military::AmphibiousState::PreparingLanding) {
            fleet_ids.push_back(a.id);
        }
    }

    for (const Campaign& camp : planner.campaigns()) {
        if (camp.is_amphibious) continue;
        if (camp.status == CampaignStatus::Completed || camp.status == CampaignStatus::Cancelled) continue;
        const std::uint16_t target = camp.target_province;
        if (target == world::kNoProvince || target >= ctx.world->provinces.size()) continue;

        // Provincia de origen: la de la campaña o la mía más cercana al objetivo.
        std::uint16_t staging = camp.staging_province;
        if (staging == world::kNoProvince || staging >= ctx.world->provinces.size() ||
            ctx.world->provinces[staging].nation_id != ctx.nation_id) {
            // BFS desde el objetivo hacia atrás: primera provincia mía (más cercana).
            const std::size_t n = ctx.world->provinces.size();
            std::vector<std::int32_t> prev(n, -1);
            std::vector<char> visited(n, 0);
            std::vector<std::uint16_t> q;
            q.push_back(target);
            visited[target] = 1;
            staging = world::kNoProvince;
            for (std::size_t qi = 0U; qi < q.size() && staging == world::kNoProvince; ++qi) {
                const std::uint16_t cur = q[qi];
                for (const world::ProvinceNeighbor& nb : ctx.world->provinces[cur].neighbors) {
                    if (nb.province_id >= n || visited[nb.province_id]) continue;
                    const std::uint8_t nb_nation = ctx.world->provinces[nb.province_id].nation_id;
                    if (nb_nation != ctx.nation_id && ctx.diplo->is_at_war(ctx.nation_id, nb_nation)) continue;
                    visited[nb.province_id] = 1;
                    prev[nb.province_id] = static_cast<std::int32_t>(cur);
                    q.push_back(nb.province_id);
                    if (nb_nation == ctx.nation_id) {
                        staging = nb.province_id;
                        break;
                    }
                }
            }
        }
        if (staging == world::kNoProvince) continue;

        // ¿La ruta terrestre está bloqueada por un neutral?
        const std::uint8_t blocker = first_blocker_on_route(target);
        if (blocker == world::kNoNation) continue;

        // Ejército terrestre libre en el puerto de embarque (o listo para marchar al puerto).
        std::uint32_t passenger_id = military::kInvalidMilitaryId;
        for (const military::Army& ar : ctx.mil->armies()) {
            if (!ar.is_alive() || ar.owner_nation != ctx.nation_id ||
                ar.domain != military::UnitDomain::Land ||
                ar.state != military::OperationalState::Active ||
                ar.auto_embark_pending) {
                continue;
            }
            if (ar.location_province != staging && !ctx.world->provinces[staging].is_coastal) continue;
            if (!is_free_army(ar)) continue;
            passenger_id = ar.id;
            if (ar.location_province == staging) break;
        }
        if (passenger_id == military::kInvalidMilitaryId) continue;

        // Si existe flota de escenario/prueba atracada en el puerto, usarla; si no, embarque automático.
        std::uint32_t fleet_id = military::kInvalidMilitaryId;
        if (ctx.world->provinces[staging].is_coastal) {
            for (std::uint32_t fid : fleet_ids) {
                const military::Army* f = ctx.mil->find_army(fid);
                if (f != nullptr && f->is_alive() && f->location_province == staging) {
                    fleet_id = fid;
                    break;
                }
            }
        }
        if (fleet_id == military::kInvalidMilitaryId) {
            const military::Army* passenger = ctx.mil->find_army(passenger_id);
            if (passenger == nullptr || !passenger->is_alive()) continue;
            std::uint16_t emb_p = world::kNoProvince, dis_p = world::kNoProvince, fin_p = world::kNoProvince;
            std::uint32_t emb_n = military::kInvalidNavalNode, land_n = military::kInvalidNavalNode;
            std::vector<std::uint16_t> lroute;
            std::int64_t tsec = 0;
            if (ctx.mil->plan_auto_sea_crossing(*passenger, target, emb_p, emb_n, land_n,
                                                dis_p, fin_p, lroute, tsec) &&
                ctx.mil->issue_move_order(passenger_id, target).is_ok()) {
                ++out_transit_planned;
                char buf[192];
                std::snprintf(buf, sizeof(buf),
                              "%s evita bloqueador %s embarcando automáticamente hacia %s.",
                              ctx.nation_name(ctx.nation_id),
                              ctx.nation_name(blocker),
                              ctx.province_name(dis_p));
                decisions.record_direct(ctx.nation_id, ctx.now, "Tránsito por mar", 80, 2,
                                        "Rodeo marítimo automático alrededor de neutrales", buf);
                return true;
            }
            continue;
        }

        // Costa de desembarco más allá del bloqueador: costa del objetivo (si
        // estamos en guerra con esa nación) o costa accesible desde donde el
        // objetivo ya no requiere cruzar el neutral.
        const std::uint8_t target_nation = ctx.world->provinces[target].nation_id;
        const bool at_war_with_target = ctx.diplo->is_at_war(ctx.nation_id, target_nation);
        std::uint16_t disembark = world::kNoProvince;
        std::int32_t best_risk = 999;
        const std::size_t total_p = ctx.world->provinces.size();
        const std::size_t scan_lim = std::min<std::size_t>(total_p, 240U);
        for (std::size_t pid = 0U; pid < scan_lim; ++pid) {
            const world::Province& pr = ctx.world->provinces[pid];
            if (!pr.is_coastal) continue;
            if (at_war_with_target && pr.nation_id != target_nation) continue;
            if (!at_war_with_target && pr.nation_id == ctx.nation_id) continue;
            // Debe quedar más allá del bloqueador: desde allí, el objetivo no
            // debe requerir cruzar el bloqueador.
            if (first_blocker_on_route(static_cast<std::uint16_t>(pid)) != world::kNoNation) {
                continue;
            }
            std::vector<std::uint32_t> r;
            std::int32_t risk = 0;
            if (!validate_naval_crossing(ctx, fleet_id, static_cast<std::uint16_t>(pid), 0, r, risk)) {
                continue;
            }
            if (risk < best_risk) {
                best_risk = risk;
                disembark = static_cast<std::uint16_t>(pid);
            }
        }
        if (disembark == world::kNoProvince || best_risk >= 92) continue;

        // Embarcar y ordenar la navegación con desembarco automático.
        if (!ctx.mil->order_embark(passenger_id, fleet_id).is_ok()) continue;
        if (!ctx.mil->order_naval_disembark_at_province(fleet_id, disembark).is_ok()) continue;
        ++out_transit_planned;

        char buf[192];
        std::snprintf(buf, sizeof(buf),
                      "%s tramita tránsito por mar desde %s hacia %s (bloqueador %s, riesgo %d%%).",
                      ctx.nation_name(ctx.nation_id),
                      ctx.province_name(staging),
                      ctx.province_name(disembark),
                      ctx.nation_name(blocker),
                      best_risk);
        decisions.record_direct(ctx.nation_id, ctx.now, "Tránsito por mar", 80, 2,
                                "Rodar por mar alrededor de bloqueadores terrestres", buf);
        return true;
    }
    return false;
}
void LogisticsAI::execute_naval_warfare_and_patrols(
    const AIContext& ctx,
    const ThreatReport& threats,
    DecisionEngine& decisions,
    std::int32_t& out_orders) {
    if (ctx.world == nullptr || ctx.mil == nullptr || ctx.diplo == nullptr || ctx.intel == nullptr) return;

    struct NavalFleetMeta {
        std::uint32_t id = military::kInvalidMilitaryId;
        std::uint32_t node_id = military::kInvalidNavalNode;
        std::uint32_t water_comp = 0U;
        std::uint16_t loc_prov = world::kNoProvince;
        bool has_warship = false;
        bool has_sub = false;
        bool has_transport = false;
        bool carrying = false;
        bool active_idle = false;
        bool has_general = false;
        std::int32_t qty = 0;
        float bombard_range_px = 0.0f;
    };

    std::vector<NavalFleetMeta> fleets;
    for (const military::Army& a : ctx.mil->armies()) {
        if (!a.is_alive() || a.owner_nation != ctx.nation_id || a.domain != military::UnitDomain::Naval) continue;
        NavalFleetMeta m;
        m.id = a.id;
        m.node_id = a.naval_node_id;
        m.loc_prov = a.location_province;
        m.carrying = a.is_carrying_troops();
        m.has_general = (a.general_id != military::kInvalidGeneralId);
        m.qty = a.total_quantity();
        m.bombard_range_px = ctx.mil->army_bombard_range_px(a.id);
        m.active_idle = (a.state == military::OperationalState::Active &&
                         a.active_battle_id == military::kInvalidMilitaryId &&
                         a.amphibious_state != military::AmphibiousState::Landing &&
                         a.amphibious_state != military::AmphibiousState::PreparingLanding &&
                         a.amphibious_state != military::AmphibiousState::PreparingEmbark);
        if (m.node_id != military::kInvalidNavalNode) {
            if (const auto* nd = ctx.mil->naval_graph().node(m.node_id)) {
                m.water_comp = nd->water_component;
            }
        }
        for (const auto& ug : a.units) {
            if (ug.quantity <= 0) continue;
            if (ug.type == military::UnitType::Cruiser || ug.type == military::UnitType::Battleship) {
                m.has_warship = true;
            } else if (ug.type == military::UnitType::Submarine) {
                m.has_sub = true;
            } else if (ug.type == military::UnitType::Transport) {
                m.has_transport = true;
            }
        }
        fleets.push_back(m);
    }
    if (fleets.empty()) return;

    // 1. Fusionar escoltas de superficie (Crucero/Acorazado) ociosos con transportes sin escolta en el mismo nodo naval.
    std::vector<std::uint32_t> merged_away;
    for (const NavalFleetMeta& tr : fleets) {
        if (!tr.active_idle || !tr.has_transport || tr.has_warship || tr.node_id == military::kInvalidNavalNode) continue;
        for (const NavalFleetMeta& esc : fleets) {
            if (esc.id == tr.id || !esc.active_idle || !esc.has_warship || esc.carrying) continue;
            if (esc.node_id != tr.node_id) continue;
            if (tr.has_general && esc.has_general) continue;
            if (tr.qty + esc.qty > ctx.config->stack_split_threshold) continue;
            if (std::find(merged_away.begin(), merged_away.end(), esc.id) != merged_away.end()) continue;
            if (ctx.mil->merge_armies(tr.id, esc.id).is_ok()) {
                merged_away.push_back(esc.id);
                ++out_orders;
                break;
            }
        }
    }

    // Recopilar puertos costeros propios para patrulla costera (España/Reino Unido/Italia/Alemania).
    std::vector<std::uint16_t> own_ports;
    for (const world::Province& pr : ctx.world->provinces) {
        if (pr.nation_id != ctx.nation_id || !pr.is_coastal) continue;
        if (ctx.mil->naval_graph().primary_port_for_province(pr.id) != military::kInvalidNavalNode) {
            own_ports.push_back(pr.id);
        }
    }

    // Elegir puerto costero prioritario a vigilar (frente marítimo amenazado, capital costera o puerto doble).
    std::uint16_t sentry_port_pid = world::kNoProvince;
    std::int32_t sentry_port_score = -9999;
    const std::uint16_t cap_pid = ctx.capital_province(ctx.nation_id);
    for (std::uint16_t pid : own_ports) {
        std::int32_t sc = 10;
        if (pid == threats.most_threatened_province) sc += 55;
        if (pid == cap_pid) sc += 30;
        if (ctx.econ != nullptr) {
            if (const auto* pe = ctx.econ->province_economy(pid)) {
                if (pe->has_secondary_resource) sc += 20;
            }
        }
        if (sc > sentry_port_score) {
            sentry_port_score = sc;
            sentry_port_pid = pid;
        }
    }
    std::uint32_t sentry_offshore_node = military::kInvalidNavalNode;
    if (sentry_port_pid != world::kNoProvince) {
        const std::uint32_t pnode = ctx.mil->naval_graph().primary_port_for_province(sentry_port_pid);
        if (pnode != military::kInvalidNavalNode) {
            sentry_offshore_node = pnode;
            if (const auto* pnd = ctx.mil->naval_graph().node(pnode)) {
                for (const military::NavalEdge& ed : pnd->edges) {
                    if (const auto* nb_nd = ctx.mil->naval_graph().node(ed.to)) {
                        if (nb_nd->kind == military::NavalNodeKind::SeaZone) {
                            sentry_offshore_node = ed.to;
                            break;
                        }
                    }
                }
            }
        }
    }

    const NationIntelView* view = ctx.intel->nation_view(ctx.nation_id);
    bool assigned_homeland_sentry = false;
    if (sentry_offshore_node != military::kInvalidNavalNode) {
        for (const military::Army& a : ctx.mil->armies()) {
            if (!a.is_alive() || a.owner_nation != ctx.nation_id || a.domain != military::UnitDomain::Naval) continue;
            if (a.naval_node_id == sentry_offshore_node) {
                assigned_homeland_sentry = true;
                break;
            }
        }
    }

    for (const NavalFleetMeta& fl : fleets) {
        if (out_orders >= ctx.config->max_orders_per_military_eval) break;
        if (!fl.active_idle || fl.carrying) continue;
        if (std::find(merged_away.begin(), merged_away.end(), fl.id) != merged_away.end()) continue;
        if (!fl.has_warship && !fl.has_sub) continue;

        const military::Army* cur = ctx.mil->find_army(fl.id);
        if (cur == nullptr || !cur->is_alive() || cur->state != military::OperationalState::Active) continue;

        // 2. Patrulla costera defensiva (1 submarino o crucero vigilando aguas territoriales si hay riesgo o costa amplia).
        const bool need_coastal_sentry = !assigned_homeland_sentry &&
                                         sentry_offshore_node != military::kInvalidNavalNode &&
                                         (threats.coastal_landing_threat || own_ports.size() >= 2U);
        if (need_coastal_sentry && (fl.has_sub || (!fl.has_transport && fl.has_warship))) {
            const auto* s_nd = ctx.mil->naval_graph().node(sentry_offshore_node);
            if (s_nd != nullptr && (fl.water_comp == 0U || s_nd->water_component == fl.water_comp)) {
                if (ctx.mil->issue_naval_move_to_node(fl.id, sentry_offshore_node).is_ok()) {
                    assigned_homeland_sentry = true;
                    ++out_orders;
                    char buf[160];
                    std::snprintf(buf, sizeof(buf),
                                  "%s despliega patrulla naval protectora frente a %s.",
                                  ctx.nation_name(ctx.nation_id),
                                  ctx.province_name(sentry_port_pid));
                    decisions.record_direct(ctx.nation_id, ctx.now, "Anfibio", 78, 2,
                                            "Patrulla costera y alerta de desembarcos", buf);
                    continue;
                }
            }
        }

        // 3. Caza de flotas / convoyes enemigos observados en guerra (usando coordenadas reales, sin bucles ni saltos).
        if (view != nullptr && threats.active_war_fronts > 0) {
            std::uint32_t hunt_node = military::kInvalidNavalNode;
            float best_hunt_dist = 240.0f; // Evitar perseguir flotas a medio océano y cambiar de objetivo en bucle
            float fx = 0.0f, fy = 0.0f;
            ctx.mil->army_world_position(*cur, ctx.now, fx, fy);

            for (const ObservedArmyContact& c : view->observed_contacts) {
                if (c.domain != military::UnitDomain::Naval || !ctx.diplo->is_at_war(ctx.nation_id, c.owner_nation)) continue;
                const military::Army* en = ctx.mil->find_army(c.army_id_hint);
                if (en == nullptr || !en->is_alive() || en->naval_node_id == military::kInvalidNavalNode) continue;
                if (en->active_battle_id != military::kInvalidMilitaryId ||
                    en->state == military::OperationalState::OutOfCombat) continue;
                const auto* en_nd = ctx.mil->naval_graph().node(en->naval_node_id);
                if (en_nd == nullptr || (fl.water_comp != 0U && en_nd->water_component != fl.water_comp)) continue;
                float ex = 0.0f, ey = 0.0f;
                ctx.mil->army_world_position(*en, ctx.now, ex, ey);
                const float d = std::hypot(ex - fx, ey - fy);
                // Si ya estamos en rango de bombardeo de superficie, mantener posición y disparar.
                if (fl.bombard_range_px > 1.0f && d <= fl.bombard_range_px * 0.90f && fl.has_warship) {
                    hunt_node = military::kInvalidNavalNode;
                    best_hunt_dist = -1.0f;
                    break;
                }
                if (d < best_hunt_dist) {
                    best_hunt_dist = d;
                    hunt_node = en->naval_node_id;
                }
            }
            if (best_hunt_dist >= 0.0f && hunt_node != military::kInvalidNavalNode && hunt_node != fl.node_id) {
                if (ctx.mil->issue_naval_move_to_node(fl.id, hunt_node).is_ok()) {
                    ++out_orders;
                    continue;
                }
            }
        }

        // 4. Escoltar y concentrar buques de guerra con convoyes/transportes propios en guerra.
        if (fl.has_warship && !fl.has_transport) {
            bool escorting = false;
            for (int pass = 0; pass < 2 && !escorting; ++pass) {
                for (const NavalFleetMeta& tr : fleets) {
                    if (!tr.has_transport || tr.id == fl.id || tr.node_id == military::kInvalidNavalNode) continue;
                    const military::Army* tr_a = ctx.mil->find_army(tr.id);
                    const bool is_carrying = (tr_a != nullptr && tr_a->is_carrying_troops());
                    if (pass == 0 && !is_carrying) continue;
                    if (pass == 1 && is_carrying) continue;
                    const bool needs_mass_escort = (is_carrying && threats.active_war_fronts > 0);
                    if (tr.has_warship && !needs_mass_escort) continue;
                    if (fl.water_comp != 0U && tr.water_comp != 0U && fl.water_comp != tr.water_comp) continue;
                    if (tr.node_id != fl.node_id && ctx.mil->issue_naval_move_to_node(fl.id, tr.node_id).is_ok()) {
                        ++out_orders;
                        escorting = true;
                        break;
                    }
                }
            }
            if (escorting) continue;
        }

        // 4b. Bloqueo naval de puertos comerciales enemigos (máximo 1 buque por puerto; los buques de
        //     superficie priorizan bombardeo costero si ya existe bloqueo o si el enemigo defiende costa).
        if ((fl.has_warship || fl.has_sub) && !fl.has_transport && threats.active_war_fronts > 0) {
            float fx = 0.0f, fy = 0.0f;
            ctx.mil->army_world_position(*cur, ctx.now, fx, fy);
            std::uint32_t blk_node = military::kInvalidNavalNode;
            std::uint16_t blk_prov = world::kNoProvince;
            std::int32_t best_blk_score = -99999;

            // Contar acuerdos marítimos activos por nación enemiga para priorizar puertos comerciales valiosos.
            std::array<std::uint16_t, economy::kMaxMarketOnMapNations> enemy_sea_deals = {};
            if (ctx.market != nullptr) {
                for (const auto& ag : ctx.market->agreements()) {
                    if (!ag.is_open_contract()) continue;
                    const bool sea_ag = (ag.route_kind == economy::TradeRouteKind::Maritime ||
                                         ag.route_kind == economy::TradeRouteKind::Colonial ||
                                         ag.state == economy::ContractState::SuspendedBlockade);
                    if (!sea_ag) continue;
                    if (ag.actor_a < economy::kMaxMarketOnMapNations) ++enemy_sea_deals[ag.actor_a];
                    if (ag.actor_b < economy::kMaxMarketOnMapNations) ++enemy_sea_deals[ag.actor_b];
                }
            }

            // Saber si otra flota aliada/propia ya está bloqueando o yendo a bloquear un nodo.
            auto node_covered_by_ally = [&](std::uint32_t nd_id, bool only_lower_id) noexcept -> bool {
                for (const military::Army& other : ctx.mil->armies()) {
                    if (!other.is_alive() || other.id == fl.id || other.domain != military::UnitDomain::Naval) continue;
                    if (other.owner_nation != ctx.nation_id && !ctx.diplo->are_allied(ctx.nation_id, other.owner_nation)) continue;
                    if (only_lower_id && other.id > fl.id) continue;
                    if (other.naval_node_id == nd_id) return true;
                    if (!other.naval_route.empty() && other.naval_route.back() == nd_id) return true;
                }
                return false;
            };

            // Si un crucero/acorazado tiene costas enemigas guarnecidas por bombardear en su cuenca,
            // no quedar atascado indefinidamente en bloqueo pasivo cuando otro buque ya cubre o cuando hay costas.
            bool enemy_coast_has_garrison = false;
            if (fl.has_warship && !fl.has_sub && fl.bombard_range_px > 1.0f && view != nullptr) {
                for (const world::Province& pr : ctx.world->provinces) {
                    if (!pr.is_coastal || !ctx.diplo->is_at_war(ctx.nation_id, pr.nation_id)) continue;
                    if (pr.id < view->provinces.size() &&
                        view->provinces[pr.id].estimated_strength > 0) {
                        enemy_coast_has_garrison = true;
                        break;
                    }
                }
            }

            // Si ya estamos posicionados junto a un puerto enemigo bloqueable, mantener estación solo 1 buque por puerto.
            bool holding_blockade = false;
            for (const world::Province& pr : ctx.world->provinces) {
                if (!pr.is_coastal || pr.nation_id >= ctx.world->nations.size()) continue;
                if (!ctx.diplo->is_at_war(ctx.nation_id, pr.nation_id)) continue;
                const std::uint32_t e_port = ctx.mil->naval_graph().primary_port_for_province(pr.id);
                if (e_port == military::kInvalidNavalNode) continue;
                const auto* ep_nd = ctx.mil->naval_graph().node(e_port);
                if (ep_nd == nullptr || (fl.water_comp != 0U && ep_nd->water_component != fl.water_comp)) continue;

                std::uint32_t station_node = e_port;
                for (const military::NavalEdge& ed : ep_nd->edges) {
                    if (const auto* nb_nd = ctx.mil->naval_graph().node(ed.to)) {
                        if (nb_nd->kind == military::NavalNodeKind::SeaZone) {
                            station_node = ed.to;
                            break;
                        }
                    }
                }
                const bool other_holding = node_covered_by_ally(station_node, true) || node_covered_by_ally(e_port, true);
                if ((fl.node_id == e_port || fl.node_id == station_node) &&
                    !other_holding &&
                    (fl.has_sub || !enemy_coast_has_garrison)) {
                    holding_blockade = true;
                    break;
                }
                if (node_covered_by_ally(station_node, false) || node_covered_by_ally(e_port, false)) {
                    continue;
                }
                const float d_px = std::hypot(ep_nd->x - fx, ep_nd->y - fy);
                std::int32_t sc = 40;
                if (pr.nation_id < economy::kMaxMarketOnMapNations) {
                    sc += std::min<std::int32_t>(60, static_cast<std::int32_t>(enemy_sea_deals[pr.nation_id]) * 12);
                }
                if (ctx.pm != nullptr) {
                    sc += static_cast<std::int32_t>(ctx.pm->building_level(pr.id, province::BuildingType::Harbor)) * 18;
                }
                if (pr.id == ctx.capital_province(pr.nation_id)) sc += 25;
                if (ctx.market != nullptr && ctx.market->is_port_blockaded(pr.id)) sc -= 45;
                sc -= static_cast<std::int32_t>(d_px / 10.0f);

                // Evitar mandar un submarino o crucero aislado frente a una flota muy superior cerca del puerto.
                if (view != nullptr) {
                    std::int32_t local_en_nav = 0;
                    for (const ObservedArmyContact& c : view->observed_contacts) {
                        if (c.domain != military::UnitDomain::Naval ||
                            !ctx.diplo->is_at_war(ctx.nation_id, c.owner_nation)) {
                            continue;
                        }
                        const military::Army* en = ctx.mil->find_army(c.army_id_hint);
                        if (en == nullptr || !en->is_alive()) continue;
                        float ex = 0.0f, ey = 0.0f;
                        ctx.mil->army_world_position(*en, ctx.now, ex, ey);
                        if (std::hypot(ex - ep_nd->x, ey - ep_nd->y) <= 45.0f) {
                            local_en_nav += std::max(1, c.estimated_strength);
                        }
                    }
                    if (local_en_nav > std::max(1, cur->total_quantity()) * 3) {
                        sc -= 80;
                    }
                }
                if (sc > best_blk_score) {
                    best_blk_score = sc;
                    blk_node = station_node;
                    blk_prov = pr.id;
                }
            }
            if (holding_blockade) {
                continue;
            }
            if (blk_node != military::kInvalidNavalNode && best_blk_score > 0 && blk_node != fl.node_id &&
                (fl.has_sub || !enemy_coast_has_garrison)) {
                if (ctx.mil->issue_naval_move_to_node(fl.id, blk_node).is_ok()) {
                    ++out_orders;
                    char buf[160];
                    std::snprintf(buf, sizeof(buf),
                                  "%s despliega flota para bloquear el puerto comercial de %s.",
                                  ctx.nation_name(ctx.nation_id),
                                  ctx.province_name(blk_prov));
                    decisions.record_direct(ctx.nation_id, ctx.now, "Naval", 84, 2,
                                            "Bloqueo naval de puertos enemigos", buf);
                    continue;
                }
            }
        }

        // 5. Posicionamiento de Cruceros/Acorazados frente a costa enemiga ocupada para bombardeo naval.
        if (fl.has_warship && fl.bombard_range_px > 1.0f && threats.active_war_fronts > 0) {
            float fx = 0.0f, fy = 0.0f;
            ctx.mil->army_world_position(*cur, ctx.now, fx, fy);
            std::uint32_t shore_node = military::kInvalidNavalNode;
            std::uint16_t shore_prov = world::kNoProvince;
            float best_shore_d = 999999.0f;
            bool already_in_range = false;
            for (const world::Province& pr : ctx.world->provinces) {
                if (!pr.is_coastal || pr.nation_id == ctx.nation_id || pr.nation_id >= ctx.world->nations.size()) continue;
                if (!ctx.diplo->is_at_war(ctx.nation_id, pr.nation_id)) continue;
                const float d_pr = std::hypot(pr.center_x - fx, pr.center_y - fy);
                if (d_pr <= fl.bombard_range_px * 0.92f) {
                    already_in_range = true;
                    break;
                }
                const std::uint32_t e_port = ctx.mil->naval_graph().primary_port_for_province(pr.id);
                if (e_port == military::kInvalidNavalNode) continue;
                const auto* ep_nd = ctx.mil->naval_graph().node(e_port);
                if (ep_nd == nullptr || (fl.water_comp != 0U && ep_nd->water_component != fl.water_comp)) continue;
                std::uint32_t stand_node = e_port;
                for (const military::NavalEdge& ed : ep_nd->edges) {
                    if (const auto* nb_nd = ctx.mil->naval_graph().node(ed.to)) {
                        if (nb_nd->kind == military::NavalNodeKind::SeaZone &&
                            std::hypot(pr.center_x - nb_nd->x, pr.center_y - nb_nd->y) <= fl.bombard_range_px * 0.90f) {
                            stand_node = ed.to;
                            break;
                        }
                    }
                }
                if (d_pr < best_shore_d) {
                    best_shore_d = d_pr;
                    shore_node = stand_node;
                    shore_prov = pr.id;
                }
            }
            if (!already_in_range && shore_node != military::kInvalidNavalNode && shore_node != fl.node_id) {
                if (ctx.mil->issue_naval_move_to_node(fl.id, shore_node).is_ok()) {
                    ++out_orders;
                    char buf[160];
                    std::snprintf(buf, sizeof(buf),
                                  "%s acerca escuadra de artillería naval para bombardear %s.",
                                  ctx.nation_name(ctx.nation_id),
                                  ctx.province_name(shore_prov));
                    decisions.record_direct(ctx.nation_id, ctx.now, "Anfibio", 79, 2,
                                            "Superioridad y bombardeo naval", buf);
                }
            }
        }
    }
}

// ============================================================================
// TacticalAI
// ============================================================================

void TacticalAI::manage_combat_postures(
    const AIContext& ctx,
    const ThreatReport& threats,
    DecisionEngine& decisions) noexcept {
    if (ctx.mil == nullptr || ctx.world == nullptr) return;

    // Doctrina de veteranos de Supremacy 1914 / foros Bytro:
    //  - La posición defensiva y el fort dan ventaja (infantería/AC rinden más en defensa):
    //    mantener guarniciones y frentes atrincherados en Defensiva, sin salidas suicidas.
    //  - El comando de Ataque (attack-move) es necesario para fijar/enganchar y capturar;
    //    usarlo con superioridad o con pilas de caballería/blindados, no con tropas agotadas.
    //  - Rotar y pasar a Pasiva las pilas con moral/salud crítica o rodeadas para recuperarse
    //    en provincias de alta moral antes de volver al frente.
    std::int32_t logged = 0;
    std::int32_t atk_upgrades = 0;
    for (const std::uint32_t aid : ctx.mil->armies_of_nation(ctx.nation_id)) {
        const military::Army* a = ctx.mil->find_army(aid);
        if (a == nullptr || !a->is_alive() || a->domain == military::UnitDomain::Air) continue;

        std::int32_t max_hp = 0;
        std::int32_t offensive_qty = 0;
        for (const auto& ug : a->units) {
            if (ug.quantity <= 0) continue;
            max_hp += ug.quantity * military::unit_def(ctx.mil->config(), ug.type).max_hp;
            if (ug.type == military::UnitType::Cavalry || ug.type == military::UnitType::Tank ||
                ug.type == military::UnitType::ArmoredCar) {
                offensive_qty += ug.quantity;
            }
        }
        const std::int32_t hp_pct = (max_hp > 0) ? (a->total_hp() * 100) / max_hp : 100;
        const std::int32_t qty = std::max<std::int32_t>(1, a->total_quantity());
        const std::int32_t offensive_pct = (offensive_qty * 100) / qty;

        const std::uint16_t loc = a->location_province;
        const std::int32_t fort_lvl = (ctx.pm != nullptr && loc < ctx.world->provinces.size())
            ? ctx.pm->building_level(loc, province::BuildingType::Fortress) : 0;
        const auto* ps = (ctx.pm != nullptr && loc < ctx.world->provinces.size())
            ? ctx.pm->province_state(loc) : nullptr;
        const std::int32_t prov_morale = (ps != nullptr) ? ps->morale : 80;

        const bool hold_fort = a->garrison_mode || (fort_lvl > 0 && a->move_event_id == simulation::kInvalidEventId);
        const bool exhausted = a->morale < 40 || hp_pct < 45 ||
                               (a->isolated && !a->garrison_mode && fort_lvl == 0);
        const bool can_push = threats.active_war_fronts > 0 && a->morale >= 65 && hp_pct >= 70 &&
                              !a->isolated && a->in_supply_range;

        military::CombatPosture desired = military::CombatPosture::Defensive;
        if (exhausted && !hold_fort && a->active_battle_id == military::kInvalidMilitaryId) {
            desired = military::CombatPosture::Passive; // Retirada/recuperación sin enganchar combate
        } else if (hold_fort) {
            desired = military::CombatPosture::Defensive; // Fortaleza: ventaja defensiva
        } else if (a->attack_move || a->delayed_attack_move) {
            desired = military::CombatPosture::Offensive;
        } else if (can_push && (offensive_pct >= 35 || (a->move_event_id != simulation::kInvalidEventId &&
                                                       prov_morale >= 65))) {
            desired = military::CombatPosture::Offensive;
        }

        if (desired != a->posture) {
            (void)ctx.mil->set_combat_posture(aid, desired);
            ++posture_changes_;
            if (logged < 6) {
                decisions.record_direct(ctx.nation_id, ctx.now, "Posturas", 60,
                                        static_cast<std::int32_t>(desired),
                                        "S1914: defensa en fortaleza, ofensiva con superioridad, pasiva al recuperar",
                                        "Cambio de postura según doctrina de veteranos", "");
                ++logged;
            }
        }

        // Ascender una marcha simple hacia objetivo hostil a attack-move cuando la pila
        // tiene iniciativa ofensiva y no está defendiendo una plaza fuerte.
        if (atk_upgrades < 2 && !hold_fort && !exhausted && !a->attack_move &&
            a->delayed_attack_move == false && can_push &&
            a->active_battle_id == military::kInvalidMilitaryId &&
            a->amphibious_state == military::AmphibiousState::None &&
            a->delay_event_id == simulation::kInvalidEventId &&
            a->move_event_id != simulation::kInvalidEventId &&
            a->destination_province < ctx.world->provinces.size() &&
            ctx.world->provinces[a->destination_province].nation_id != ctx.nation_id &&
            offensive_pct >= 35) {
            if (ctx.mil->issue_attack_move_order(aid, a->destination_province).is_ok()) {
                ++attack_moves_ordered_;
                ++atk_upgrades;
                if (logged < 6) {
                    decisions.record_direct(ctx.nation_id, ctx.now, "Posturas", 72, 2,
                                            "S1914: attack-move solo con superioridad ofensiva",
                                            "Ascenso de marcha a orden de ataque", "");
                    ++logged;
                }
            }
        }
    }
}

void TacticalAI::execute(
    const AIContext& ctx,
    const ThreatReport& threats,
    DecisionEngine& decisions,
    std::int32_t& out_retreats,
    std::int32_t& out_errors) {
    (void)out_errors;
    if (ctx.mil == nullptr || ctx.world == nullptr) return;

    // 0. Doctrina de posturas de combate (antes de retiradas y maniobras).
    manage_combat_postures(ctx, threats, decisions);

    // 1. Retiradas tácticas en batallas claramente desfavorables o con moral crítica.
    for (const military::ActiveBattle& b : ctx.mil->active_battles()) {
        std::uint32_t my_army_id = military::kInvalidMilitaryId;
        std::uint32_t en_army_id = military::kInvalidMilitaryId;
        if (b.attacker_nation == ctx.nation_id) {
            my_army_id = b.attacker_army_id;
            en_army_id = b.defender_army_id;
        } else if (b.defender_nation == ctx.nation_id) {
            my_army_id = b.defender_army_id;
            en_army_id = b.attacker_army_id;
        } else {
            continue;
        }

        const military::Army* my_a = ctx.mil->find_army(my_army_id);
        const military::Army* en_a = ctx.mil->find_army(en_army_id);
        if (my_a == nullptr || en_a == nullptr || !my_a->is_alive()) continue;

        const std::int32_t my_p = army_power(*ctx.mil, *my_a, false);
        const std::int32_t en_p = army_power(*ctx.mil, *en_a, true);
        const bool has_general = (my_a->general_id != military::kInvalidGeneralId);
        const std::int32_t effective_retreat_pct = has_general
            ? std::min(90, ctx.config->retreat_power_ratio_pct + 15)
            : ctx.config->retreat_power_ratio_pct;
        const bool severely_outnumbered = (my_p * 100) < (en_p * effective_retreat_pct);
        const bool critical_morale = my_a->morale < (has_general ? 36 : 30);

        if (severely_outnumbered || critical_morale) {
            const auto err = ctx.mil->order_retreat(my_a->id);
            if (err.is_ok()) {
                ++out_retreats;
                char buf[160];
                std::snprintf(buf, sizeof(buf),
                              has_general
                                  ? "%s repliega pila con general en %s para evitar baja (fuerza %d vs %d, moral %d%%)."
                                  : "%s ordena retirada táctica en %s (fuerza %d vs %d, moral %d%%).",
                              ctx.nation_name(ctx.nation_id),
                              ctx.province_name(b.province_id),
                              my_p, en_p, my_a->morale);
                decisions.record_direct(ctx.nation_id, ctx.now, has_general ? "Generales" : "Táctica",
                                        has_general ? 90 : 84, 2,
                                        has_general
                                            ? "Supremacy 1914: Proteger héroe del cooldown"
                                            : "Retirada táctica ante desventaja severa",
                                        buf);
            }
        }
    }

    // 2. División equilibrada de pilas grandes (> umbral regla 20/50), protegiendo fuertes y escudo de infantería.
    auto is_siege_only_stack = [](const military::Army& ar) noexcept -> bool {
        bool has_ranged = false;
        for (const auto& ug : ar.units) {
            if (ug.quantity <= 0) continue;
            if (ug.type == military::UnitType::Artillery || ug.type == military::UnitType::RailroadGun) {
                has_ranged = true;
            } else {
                return false;
            }
        }
        return has_ranged;
    };
    auto has_ranged_units = [](const military::Army& ar) noexcept -> bool {
        for (const auto& ug : ar.units) {
            if (ug.quantity > 0 &&
                (ug.type == military::UnitType::Artillery || ug.type == military::UnitType::RailroadGun)) {
                return true;
            }
        }
        return false;
    };

    std::vector<std::uint32_t> my_ids = ctx.mil->armies_of_nation(ctx.nation_id);
    std::int32_t splits_done = 0;

    // 2a. Doctrina de Artillería (Supremacy 1914): separar SIEMPRE Artillería y Cañón Ferroviario
    //     en su propio regimiento dedicado a distancia, manteniendo la infantería como escudo ("meatshield").
    for (std::uint32_t aid : my_ids) {
        if (splits_done >= 4) break;
        const military::Army* a = ctx.mil->find_army(aid);
        if (a == nullptr || !a->is_alive() || a->domain != military::UnitDomain::Land) continue;
        if (a->state != military::OperationalState::Active ||
            a->active_battle_id != military::kInvalidMilitaryId ||
            a->amphibious_state != military::AmphibiousState::None) {
            continue;
        }
        if (a->delay_event_id != simulation::kInvalidEventId && a->delay_until_time > ctx.now) continue;

        std::int32_t art_q = 0;
        std::int32_t rg_q = 0;
        std::int32_t non_ranged_q = 0;
        for (const auto& ug : a->units) {
            if (ug.quantity <= 0) continue;
            if (ug.type == military::UnitType::Artillery) art_q += ug.quantity;
            else if (ug.type == military::UnitType::RailroadGun) rg_q += ug.quantity;
            else non_ranged_q += ug.quantity;
        }
        if (non_ranged_q > 0 && (art_q > 0 || rg_q > 0)) {
            const military::UnitType split_t = (art_q > 0)
                                                   ? military::UnitType::Artillery
                                                   : military::UnitType::RailroadGun;
            const std::int32_t split_q = (art_q > 0) ? art_q : rg_q;
            const std::uint16_t loc_prov = a->location_province;
            std::uint32_t art_id = military::kInvalidMilitaryId;
            if (ctx.mil->split_army(aid, split_t, split_q, art_id).is_ok() &&
                art_id != military::kInvalidMilitaryId) {
                ++splits_done;
                char buf[160];
                std::snprintf(buf, sizeof(buf),
                              "%s separa batería de %d %s en %s para disparar a distancia tras escudo de infantería.",
                              ctx.nation_name(ctx.nation_id), split_q,
                              (split_t == military::UnitType::Artillery) ? "artillería" : "cañón ferroviario",
                              ctx.province_name(loc_prov));
                decisions.record_direct(ctx.nation_id, ctx.now, "Táctica",
                                        80, 2, "Supremacy 1914: Artillería separada + meatshield", buf);
            }
        }
    }
    my_ids = ctx.mil->armies_of_nation(ctx.nation_id);

    for (std::uint32_t aid : my_ids) {
        if (splits_done >= 6) break;
        const military::Army* a = ctx.mil->find_army(aid);
        if (a == nullptr || !a->is_alive() || a->domain != military::UnitDomain::Land) continue;
        if (a->state != military::OperationalState::Active || a->location_province >= ctx.world->provinces.size()) continue;
        if (a->delay_event_id != simulation::kInvalidEventId && a->delay_until_time > ctx.now) continue;

        // No dividir defensores concentrados dentro de una fortaleza fronteriza bajo guerra activa.
        const std::int32_t fort_here = (ctx.pm != nullptr)
            ? static_cast<std::int32_t>(ctx.pm->building_level(a->location_province, province::BuildingType::Fortress))
            : 0;
        bool touches_war_here = false;
        if (fort_here >= 1 && ctx.diplo != nullptr) {
            for (const world::ProvinceNeighbor& nb : ctx.world->provinces[a->location_province].neighbors) {
                if (nb.province_id < ctx.world->provinces.size() &&
                    ctx.diplo->is_at_war(ctx.nation_id, ctx.world->provinces[nb.province_id].nation_id)) {
                    touches_war_here = true;
                    break;
                }
            }
        }
        if (touches_war_here) continue;

        const std::int32_t qty = a->total_quantity();
        const std::uint16_t loc_prov = a->location_province;
        if (qty >= ctx.config->stack_split_threshold && !a->units.empty()) {
            // Priorizar dividir exceso de Infantería conservando escudo para artillería/tanques/blindados.
            const bool keep_meatshield = has_ranged_units(*a);
            military::UnitType split_type = a->units[0].type;
            std::int32_t avail_qty = 0;
            for (const auto& ug : a->units) {
                if (ug.type == military::UnitType::Infantry && ug.quantity >= 12) {
                    split_type = military::UnitType::Infantry;
                    avail_qty = ug.quantity;
                    break;
                }
            }
            if (avail_qty == 0 && !keep_meatshield && a->units[0].quantity >= 12) {
                split_type = a->units[0].type;
                avail_qty = a->units[0].quantity;
            }
            const std::int32_t min_leave = keep_meatshield ? 8 : 6;
            const std::int32_t send_qty = std::min(avail_qty / 2, avail_qty - min_leave);
            if (avail_qty >= 12 && send_qty >= 6) {
                std::uint32_t new_id = military::kInvalidMilitaryId;
                const auto serr = ctx.mil->split_army(aid, split_type, send_qty, new_id);
                if (serr.is_ok()) {
                    ++splits_done;
                    char buf[160];
                    std::snprintf(buf, sizeof(buf),
                                  "%s divide pila de %d uds. en %s manteniendo escudo equilibrado (regla 20/50).",
                                  ctx.nation_name(ctx.nation_id), qty,
                                  ctx.province_name(loc_prov));
                    decisions.record_direct(ctx.nation_id, ctx.now, "Táctica",
                                            70, 2, "Control equilibrado de pila (regla 20/50)", buf);
                }
            }
        }
    }

    // 3. Fusión inteligente (anti-goteo y anti-Flower) respetando roles que deben mantenerse separados.
    std::int32_t merges_done = 0;
    const float max_merge_d = std::max(2.0f, ctx.mil->config().merge_max_distance_px);
    for (std::size_t i = 0; i < my_ids.size() && merges_done < 4; ++i) {
        const military::Army* a = ctx.mil->find_army(my_ids[i]);
        if (a == nullptr || !a->is_alive() || a->state != military::OperationalState::Active) continue;
        if (a->active_battle_id != military::kInvalidMilitaryId ||
            a->amphibious_state != military::AmphibiousState::None) {
            continue;
        }
        // Respetar columnas en pinza/sincronizadas (con retardo programado).
        if (a->delay_event_id != simulation::kInvalidEventId && a->delay_until_time > ctx.now) continue;
        if (a->location_province == world::kNoProvince || a->total_quantity() >= ctx.config->optimal_stack_target) continue;
        if (a->is_carrying_troops()) continue;

        const bool a_siege = is_siege_only_stack(*a);
        const bool a_low_morale_prov = (a->domain == military::UnitDomain::Land &&
                                        a->location_province < ctx.world->provinces.size() &&
                                        ctx.pm != nullptr &&
                                        ctx.pm->province_state(a->location_province) != nullptr &&
                                        ctx.pm->province_state(a->location_province)->morale < 35);
        // No absorber policía de guarnición en provincia con riesgo de revuelta (<35% moral).
        if (a_low_morale_prov && a->total_quantity() <= 3) continue;

        float ax_m = 0.0f, ay_m = 0.0f;
        ctx.mil->army_world_position(*a, ctx.now, ax_m, ay_m);
        for (std::size_t j = i + 1U; j < my_ids.size() && merges_done < 4; ++j) {
            const military::Army* b = ctx.mil->find_army(my_ids[j]);
            if (b == nullptr || !b->is_alive() || b->state != military::OperationalState::Active) continue;
            if (b->active_battle_id != military::kInvalidMilitaryId ||
                b->amphibious_state != military::AmphibiousState::None) {
                continue;
            }
            if (b->delay_event_id != simulation::kInvalidEventId && b->delay_until_time > ctx.now) continue;
            if (b->is_carrying_troops()) continue;
            if (a->general_id != military::kInvalidGeneralId &&
                b->general_id != military::kInvalidGeneralId) {
                continue;
            }
            // Doctrina Supremacy 1914: mantener baterías de Artillería / Cañón Ferroviario
            // estrictamente SEPARADAS de cualquier pila de infantería/caballería/blindados/tanques.
            // (Sí se permite fusionar baterías de artillería entre sí para concentrar fuego.)
            const bool b_siege = is_siege_only_stack(*b);
            if (a_siege != b_siege) continue;
            if (a->domain == military::UnitDomain::Land &&
                (has_ranged_units(*a) != has_ranged_units(*b))) continue;

            const bool same_spot = (a->domain == military::UnitDomain::Naval)
                                 ? (a->naval_node_id != military::kInvalidNavalNode && a->naval_node_id == b->naval_node_id)
                                 : (a->location_province == b->location_province);
            if (!same_spot || a->domain != b->domain ||
                a->total_quantity() + b->total_quantity() > ctx.config->stack_split_threshold) {
                continue;
            }
            float bx_m = 0.0f, by_m = 0.0f;
            ctx.mil->army_world_position(*b, ctx.now, bx_m, by_m);
            if (std::hypot(bx_m - ax_m, by_m - ay_m) > max_merge_d) {
                continue;
            }
            if (ctx.mil->merge_armies(a->id, b->id).is_ok()) {
                ++merges_done;
                // Refrescar puntero `a` en la siguiente iteración (no seguir usando `b`).
                a = ctx.mil->find_army(my_ids[i]);
                if (a == nullptr || !a->is_alive() || a->total_quantity() >= ctx.config->optimal_stack_target) {
                    break;
                }
            }
        }
    }

    // 4. Disciplina de marcha forzada, doctrina aérea (globo/caza/bombardero + reabastecimiento) y bombardeo en píxeles.
    const NationIntelView* tac_view = (ctx.intel != nullptr) ? ctx.intel->nation_view(ctx.nation_id) : nullptr;
    const std::uint16_t tac_cap = ctx.capital_province(ctx.nation_id);
    for (std::uint32_t aid : my_ids) {
        const military::Army* a = ctx.mil->find_army(aid);
        if (a == nullptr || !a->is_alive()) continue;

        // 4a. Disciplina de marcha forzada: apagarla si no está en tránsito o la moral baja de 50 %.
        if (a->domain == military::UnitDomain::Land && a->forced_march) {
            if (a->state != military::OperationalState::InTransit || a->morale < 50) {
                ctx.mil->set_forced_march(a->id, false);
            }
        }

        if (a->state != military::OperationalState::Active || a->active_battle_id != military::kInvalidMilitaryId) continue;

        // 4b. Doctrina aérea veterana:
        // - Globos de observación: jamás sobre territorio enemigo; avanzan a nuestra línea/costa o artillería.
        // - Cazas: Interceptación sobre frentes/capital/costa amenazada o Patrulla de supremacía.
        // - Bombarderos: Patrulla sobre concentraciones sin AA pesado; si no hay blanco en rango, rebase a aeródromo adelantado.
        if (a->domain == military::UnitDomain::Air && a->location_province != world::kNoProvince) {
            const bool is_balloon = ctx.mil->is_observation_balloon_only(*a);
            if (is_balloon) {
                std::uint16_t best_obs_prov = world::kNoProvince;
                std::int32_t best_obs_score = -9999;
                for (const world::Province& pr : ctx.world->provinces) {
                    if (pr.nation_id != ctx.nation_id) continue;
                    std::int32_t sc = 0;
                    for (const world::ProvinceNeighbor& nb : pr.neighbors) {
                        if (nb.province_id >= ctx.world->provinces.size()) continue;
                        const std::uint8_t own = ctx.world->provinces[nb.province_id].nation_id;
                        if (own != ctx.nation_id && own < ctx.world->nations.size()) {
                            if (ctx.diplo != nullptr && ctx.diplo->is_at_war(ctx.nation_id, own)) sc += 75;
                            else if (ctx.diplo != nullptr && ctx.diplo->relation(ctx.nation_id, own).opinion <= -10) sc += 30;
                        }
                    }
                    if (pr.is_coastal && threats.coastal_landing_threat) sc += 40;
                    if (pr.id == threats.most_threatened_province) sc += 45;
                    for (const military::Army& ar_f : ctx.mil->armies()) {
                        if (!ar_f.is_alive() || ar_f.owner_nation != ctx.nation_id || ar_f.location_province != pr.id) continue;
                        for (const auto& ug_f : ar_f.units) {
                            if (ug_f.type == military::UnitType::Artillery ||
                                ug_f.type == military::UnitType::RailroadGun) {
                                sc += 50;
                                break;
                            }
                        }
                    }
                    if (sc > best_obs_score) {
                        best_obs_score = sc;
                        best_obs_prov = pr.id;
                    }
                }
                if (best_obs_prov != world::kNoProvince && best_obs_prov != a->location_province) {
                    ctx.mil->issue_move_order(a->id, best_obs_prov);
                } else if (a->air_mission == military::AirMission::None) {
                    ctx.mil->issue_air_patrol_order(a->id, a->location_province, 120);
                }
                continue;
            }

            if (a->air_autonomy_pct <= ctx.mil->config().air_rtb_threshold_pct) {
                continue;
            }

            bool has_fighter = false;
            bool has_bomber = false;
            for (const auto& ug : a->units) {
                if (ug.quantity <= 0) continue;
                if (ug.type == military::UnitType::Fighter) has_fighter = true;
                if (ug.type == military::UnitType::Bomber) has_bomber = true;
            }

            auto rebase_forward_airfield = [&]() noexcept -> bool {
                if (ctx.pm == nullptr) return false;
                // Buscar la provincia enemiga más cercana (incluyendo islas como Gran Bretaña) para saltar hacia el frente.
                std::uint16_t war_ref = threats.most_threatened_province;
                if (war_ref == world::kNoProvince || !ctx.mil->is_province_in_air_range(a->id, war_ref)) {
                    float best_en_d = 999999.0f;
                    const std::uint32_t main_lm_air = compute_main_landmass_id(*ctx.world);
                    for (const world::Province& pr : ctx.world->provinces) {
                        if (pr.nation_id == ctx.nation_id || pr.nation_id >= ctx.world->nations.size()) continue;
                        if (ctx.diplo == nullptr || !ctx.diplo->is_at_war(ctx.nation_id, pr.nation_id)) continue;
                        float d_en = province_dist_px_local(*ctx.world, a->location_province, pr.id);
                        if (is_real_island_province(*ctx.world, main_lm_air, pr.id)) d_en *= 0.85f;
                        if (d_en < best_en_d) {
                            best_en_d = d_en;
                            war_ref = pr.id;
                        }
                    }
                }
                if (war_ref == world::kNoProvince) return false;
                const float cur_d = province_dist_px_local(*ctx.world, a->location_province, war_ref);
                std::uint16_t fwd_pid = world::kNoProvince;
                float best_d = cur_d - 16.0f;
                for (const world::Province& pr : ctx.world->provinces) {
                    if (pr.nation_id != ctx.nation_id || pr.id == a->location_province) continue;
                    if (ctx.pm->building_level(pr.id, province::BuildingType::Aerodrome) == 0U) continue;
                    const float d = province_dist_px_local(*ctx.world, pr.id, war_ref);
                    if (d < best_d && ctx.mil->is_province_in_air_range(a->id, pr.id)) {
                        best_d = d;
                        fwd_pid = pr.id;
                    }
                }
                if (fwd_pid != world::kNoProvince) {
                    return ctx.mil->issue_move_order(a->id, fwd_pid).is_ok();
                }
                return false;
            };

            if (has_fighter && (!has_bomber || threats.capital_in_danger)) {
                // Prioridad 1: Interceptación sobre frente amenazado, capital o costa amenazada dentro del alcance.
                std::uint16_t intercept_tgt = world::kNoProvince;
                std::int32_t intercept_sc = -9999;
                for (const world::Province& pr : ctx.world->provinces) {
                    if (pr.nation_id != ctx.nation_id) continue;
                    if (!ctx.mil->is_province_in_air_range(a->id, pr.id)) continue;
                    std::int32_t sc = 0;
                    if (pr.id == tac_cap && threats.capital_in_danger) sc += 90;
                    if (pr.id == threats.most_threatened_province) sc += 75;
                    if (pr.is_coastal && threats.coastal_landing_threat) sc += 50;
                    for (const world::ProvinceNeighbor& nb : pr.neighbors) {
                        if (nb.province_id < ctx.world->provinces.size()) {
                            const std::uint8_t own = ctx.world->provinces[nb.province_id].nation_id;
                            if (ctx.diplo != nullptr && ctx.diplo->is_at_war(ctx.nation_id, own)) {
                                sc += 40;
                                break;
                            }
                        }
                    }
                    if (sc > intercept_sc) {
                        intercept_sc = sc;
                        intercept_tgt = pr.id;
                    }
                }
                if (intercept_tgt != world::kNoProvince && intercept_sc >= 40) {
                    if (a->air_mission != military::AirMission::Intercept ||
                        a->air_mission_province != intercept_tgt) {
                        ctx.mil->issue_air_intercept_order(a->id, intercept_tgt);
                    }
                    continue;
                }
            }

            // Bombardeo táctico (y patrulla armada) sobre concentraciones enemigas, islas y puertos.
            const std::uint32_t main_lm_tgt = compute_main_landmass_id(*ctx.world);
            std::uint16_t best_air_tgt = world::kNoProvince;
            std::uint32_t best_air_army = military::kInvalidMilitaryId;
            std::int32_t best_air_sc = -9999;
            for (const world::Province& pr : ctx.world->provinces) {
                if (pr.nation_id == ctx.nation_id || pr.nation_id >= ctx.world->nations.size()) continue;
                if (ctx.diplo == nullptr || !ctx.diplo->is_at_war(ctx.nation_id, pr.nation_id)) continue;
                if (!ctx.mil->is_province_in_air_range(a->id, pr.id)) continue;

                std::int32_t sc = 24;
                if (is_real_island_province(*ctx.world, main_lm_tgt, pr.id)) sc += 18;
                std::uint32_t cand_army = military::kInvalidMilitaryId;
                if (tac_view != nullptr) {
                    const ProvinceIntel& pi = tac_view->provinces[pr.id];
                    if (pi.level != KnowledgeLevel::Unknown && pi.estimated_units > 0) {
                        sc += std::min(60, pi.estimated_units * 8);
                    }
                    // Penalizar defensas antiaéreas observadas (Cruceros / Blindados / Cazas / Globos).
                    for (const ObservedArmyContact& c : tac_view->observed_contacts) {
                        if (c.province_id != pr.id || c.confidence_pct < 40) continue;
                        if (const military::Army* en = ctx.mil->find_army(c.army_id_hint)) {
                            if (cand_army == military::kInvalidMilitaryId) cand_army = en->id;
                            if (has_bomber) {
                                for (const auto& ug_e : en->units) {
                                    if (ug_e.type == military::UnitType::Cruiser ||
                                        ug_e.type == military::UnitType::ArmoredCar ||
                                        ug_e.type == military::UnitType::Fighter ||
                                        ug_e.type == military::UnitType::ObservationBalloon) {
                                        sc -= has_fighter ? 24 : 38;
                                        break;
                                    }
                                }
                            }
                        }
                    }
                }
                if (ctx.pm != nullptr) {
                    if (ctx.pm->building_level(pr.id, province::BuildingType::Aerodrome) > 0U ||
                        ctx.pm->building_level(pr.id, province::BuildingType::Factory) > 0U ||
                        ctx.pm->building_level(pr.id, province::BuildingType::Harbor) > 0U) {
                        sc += 20;
                    }
                }
                if (sc > best_air_sc) {
                    best_air_sc = sc;
                    best_air_tgt = pr.id;
                    best_air_army = cand_army;
                }
            }
            if (best_air_tgt != world::kNoProvince) {
                if (a->air_mission != military::AirMission::Patrol ||
                    a->air_mission_province != best_air_tgt) {
                    ctx.mil->issue_air_patrol_order(a->id, best_air_tgt, 120);
                }
                if (has_bomber && !a->bombard_active &&
                    a->air_autonomy_pct > ctx.mil->config().air_rtb_threshold_pct) {
                    if (best_air_army != military::kInvalidMilitaryId) {
                        ctx.mil->issue_ranged_attack_army(a->id, best_air_army);
                    } else {
                        ctx.mil->issue_ranged_attack(a->id, best_air_tgt);
                    }
                }
            } else if (threats.active_war_fronts > 0) {
                rebase_forward_airfield();
            }
            continue;
        }

        // 4c. Bombardeo de largo alcance en píxeles (Artillería, Cañón Ferroviario, Crucero, Acorazado):
        //     cubre 1-2+ saltos respetando niebla de guerra y prioriza blancos navales/desembarcos.
        const float range_px = ctx.mil->army_bombard_range_px(a->id);
        if (range_px <= 1.0f || a->location_province == world::kNoProvince) continue;

        float ax = 0.0f, ay = 0.0f;
        ctx.mil->army_world_position(*a, ctx.now, ax, ay);

        std::uint32_t best_army_tgt = military::kInvalidMilitaryId;
        std::int32_t best_army_sc = -9999;
        if (tac_view != nullptr && a->domain == military::UnitDomain::Naval) {
            for (const ObservedArmyContact& c : tac_view->observed_contacts) {
                if (c.domain != military::UnitDomain::Naval) continue;
                if (ctx.diplo == nullptr || !ctx.diplo->is_at_war(ctx.nation_id, c.owner_nation)) continue;
                const military::Army* en = ctx.mil->find_army(c.army_id_hint);
                if (en == nullptr || !en->is_alive()) continue;
                float ex = 0.0f, ey = 0.0f;
                ctx.mil->army_world_position(*en, ctx.now, ex, ey);
                const float dist_px = std::hypot(ex - ax, ey - ay);
                if (dist_px > range_px) continue;
                if (ctx.mil->evaluate_ranged_bombard_strength(a->id, dist_px, en->location_province).effective_attack <= 0) {
                    continue;
                }
                const std::int32_t sc = 80 + std::min(60, c.estimated_units * 10);
                if (sc > best_army_sc) {
                    best_army_sc = sc;
                    best_army_tgt = en->id;
                }
            }
        }
        if (best_army_tgt != military::kInvalidMilitaryId) {
            ctx.mil->issue_ranged_attack_army(a->id, best_army_tgt);
            continue;
        }

        std::uint16_t best_prov_tgt = world::kNoProvince;
        std::int32_t best_prov_sc = -9999;
        for (const world::Province& pr : ctx.world->provinces) {
            if (pr.nation_id == ctx.nation_id || pr.nation_id >= ctx.world->nations.size()) continue;
            if (ctx.diplo == nullptr || !ctx.diplo->is_at_war(ctx.nation_id, pr.nation_id)) continue;
            const auto* pi = ctx.intel->province_intel(ctx.nation_id, pr.id);
            if (pi == nullptr || pi->level == KnowledgeLevel::Unknown || pi->estimated_units <= 0) continue;
            const float dist_px = std::hypot(pr.center_x - ax, pr.center_y - ay);
            if (dist_px > range_px) continue;
            if (ctx.mil->evaluate_ranged_bombard_strength(a->id, dist_px, pr.id).effective_attack <= 0) continue;
            std::int32_t sc = std::min(70, pi->estimated_units * 7);
            if (pr.is_coastal && a->domain == military::UnitDomain::Naval) sc += 25;
            if (ctx.pm != nullptr &&
                ctx.pm->building_level(pr.id, province::BuildingType::Fortress) > 0U) {
                sc += 18;
            }
            if (sc > best_prov_sc) {
                best_prov_sc = sc;
                best_prov_tgt = pr.id;
            }
        }
        if (best_prov_tgt != world::kNoProvince) {
            ctx.mil->issue_ranged_attack(a->id, best_prov_tgt);
        }
    }
}

// ============================================================================
// MilitaryAI
// ============================================================================

std::uint16_t MilitaryAI::find_key_defense_province(
    const AIContext& ctx,
    const ThreatReport& threats) const noexcept {
    if (threats.capital_in_danger) {
        return ctx.capital_province(ctx.nation_id);
    }
    if (threats.most_threatened_province != world::kNoProvince) {
        return threats.most_threatened_province;
    }
    return ctx.capital_province(ctx.nation_id);
}

namespace {

bool province_touches_war_enemy(const AIContext& ctx, std::uint16_t pid) noexcept {
    if (ctx.world == nullptr || ctx.diplo == nullptr || pid >= ctx.world->provinces.size()) return false;
    const world::Province& pr = ctx.world->provinces[pid];
    for (const world::ProvinceNeighbor& nb : pr.neighbors) {
        if (nb.province_id < ctx.world->provinces.size()) {
            const std::uint8_t other = ctx.world->provinces[nb.province_id].nation_id;
            if (other != ctx.nation_id && ctx.diplo->is_at_war(ctx.nation_id, other)) {
                return true;
            }
        }
    }
    return false;
}

bool province_touches_hostile_or_rival(const AIContext& ctx, std::uint16_t pid) noexcept {
    if (ctx.world == nullptr || ctx.diplo == nullptr || pid >= ctx.world->provinces.size()) return false;
    const world::Province& pr = ctx.world->provinces[pid];
    for (const world::ProvinceNeighbor& nb : pr.neighbors) {
        if (nb.province_id < ctx.world->provinces.size()) {
            const std::uint8_t other = ctx.world->provinces[nb.province_id].nation_id;
            if (other != ctx.nation_id && other != world::kNoNation) {
                const auto& rel = ctx.diplo->relation(ctx.nation_id, other);
                if (rel.state == DiplomaticState::War || rel.opinion < -10) {
                    return true;
                }
            }
        }
    }
    return false;
}

std::int32_t count_unit_qty(const military::Army& army, military::UnitType t) noexcept {
    std::int32_t qty = 0;
    for (const auto& ug : army.units) {
        if (ug.type == t) qty += ug.quantity;
    }
    return qty;
}

std::int32_t province_morale_safe(const AIContext& ctx, std::uint16_t pid) noexcept {
    if (ctx.pm == nullptr) return 80;
    const auto* ps = ctx.pm->province_state(pid);
    return (ps != nullptr) ? ps->morale : 80;
}

std::int32_t province_fort_level_safe(const AIContext& ctx, std::uint16_t pid) noexcept {
    if (ctx.pm == nullptr) return 0;
    return static_cast<std::int32_t>(ctx.pm->building_level(pid, province::BuildingType::Fortress));
}

bool has_skill_type(const military::GeneralSpec& spec, military::GeneralSkillType st) noexcept {
    for (const auto& sk : spec.skills) {
        if (sk.type == st) return true;
    }
    return false;
}

/// Valor estratégico intrínseco del general (para priorizar los 5 slots activos).
std::int32_t general_strategic_priority(
    const military::GeneralSpec& spec,
    const military::GeneralState& gs,
    const ThreatReport& threats,
    const PersonalityWeights& weights) noexcept {
    std::int32_t p = static_cast<std::int32_t>(spec.rarity) * 28 + (gs.level - 1) * 18;
    if (threats.active_war_fronts > 0) {
        if (has_skill_type(spec, military::GeneralSkillType::AttackPct)) p += 22;
        if (has_skill_type(spec, military::GeneralSkillType::ArtilleryRangePct)) p += 18;
        if (has_skill_type(spec, military::GeneralSkillType::SiegeFortMitigation)) p += 14;
        if (threats.capital_in_danger && has_skill_type(spec, military::GeneralSkillType::DefensePct)) p += 26;
    } else {
        if (has_skill_type(spec, military::GeneralSkillType::ReconVisionPct)) p += 16;
        if (has_skill_type(spec, military::GeneralSkillType::MoraleRecoveryPct)) p += 12;
        if (spec.specialty == military::GeneralSpecialty::Fortress && weights.defense >= 110) p += 14;
    }
    if (spec.specialty == military::GeneralSpecialty::Infantry) p += 15; // La infantería compone el grueso (guía Hank/Lawrence).
    if (spec.specialty == military::GeneralSpecialty::Cavalry && weights.expansion >= 115) p += 12;
    return p;
}

/// Evalúa la sinergia real entre un general y un ejército siguiendo las guías de Supremacy 1914:
/// - Nunca desperdiciar un héroe en 1-2 uds. o en un ejército de dominio/tipo incompatible.
/// - Multiplicar pilas principales (regla 20/50) y alinear especialidad con composición real.
/// - Héroes ofensivos en el frente; defensivos/fortaleza en fronteras amenazadas o fuertes.
/// - Navales en flotas de acorazados/cruceros/submarinos con puerto; aéreos en escuadrones aéreos.
std::int32_t score_general_for_army(
    const AIContext& ctx,
    const military::GeneralSpec& spec,
    const military::GeneralState& gs,
    const military::Army& army,
    const ThreatReport& threats,
    const PersonalityWeights& weights,
    std::uint16_t key_def,
    std::uint16_t capital) noexcept {
    if (!army.is_alive() || army.owner_nation != ctx.nation_id) return -10000;
    if (army.active_battle_id != military::kInvalidMilitaryId) return -10000;
    if (army.location_province == world::kNoProvince ||
        army.location_province >= ctx.world->provinces.size()) {
        return -10000;
    }
    const world::Province& pr = ctx.world->provinces[army.location_province];
    if (pr.nation_id != ctx.nation_id) return -10000;

    // 1. Dominio obligatorio (el motor requiere flota en puerto para Almirantes; Aviación prioriza aire).
    if (spec.specialty == military::GeneralSpecialty::Naval) {
        if (army.domain != military::UnitDomain::Naval) return -10000;
        if (!pr.is_coastal || ctx.mil->naval_graph().primary_port_for_province(army.location_province) == military::kInvalidNavalNode) {
            return -10000;
        }
    } else if (spec.specialty == military::GeneralSpecialty::Air) {
        if (army.domain == military::UnitDomain::Naval) return -10000;
    } else {
        if (army.domain != military::UnitDomain::Land) return -10000;
    }

    const std::int32_t qty = army.total_quantity();
    if (qty <= 0) return -10000;

    const std::int32_t inf_q = count_unit_qty(army, military::UnitType::Infantry);
    const std::int32_t cav_q = count_unit_qty(army, military::UnitType::Cavalry);
    const std::int32_t art_q = count_unit_qty(army, military::UnitType::Artillery);
    const std::int32_t ac_q  = count_unit_qty(army, military::UnitType::ArmoredCar);
    const std::int32_t tnk_q = count_unit_qty(army, military::UnitType::Tank);
    const std::int32_t sub_q = count_unit_qty(army, military::UnitType::Submarine);
    const std::int32_t cru_q = count_unit_qty(army, military::UnitType::Cruiser);
    const std::int32_t bb_q  = count_unit_qty(army, military::UnitType::Battleship);
    const std::int32_t ftr_q = count_unit_qty(army, military::UnitType::Fighter);
    const std::int32_t bmb_q = count_unit_qty(army, military::UnitType::Bomber);

    std::int32_t score = 0;

    // 2. Concentración en pilas potentes (regla 20/50 de Supremacy 1914: máx. 50 uds. infligen daño pleno).
    const std::int32_t eff_qty = std::min(qty, 50);
    score += eff_qty * 4;
    if (qty <= 2) {
        score -= 90; // Evitar desperdiciar héroe en destacamento diminuto vulnerable.
    } else if (qty >= 8 && qty <= 50) {
        score += 32; // Rango ideal de choque.
    } else if (qty > 55) {
        score -= 10; // Pila sobrecargada pierde eficiencia por exceso >50.
    }

    // 3. Emparejamiento estricto Especialidad <-> Composición del stack.
    switch (spec.specialty) {
        case military::GeneralSpecialty::Infantry: {
            const std::int32_t ratio = (inf_q * 100) / std::max(1, qty);
            score += (inf_q * 3) + (ratio / 2);
            if (ac_q > 0 || art_q > 0) score += 16; // Armas combinadas (guía Lawrence: infantería + AC/artillería).
            break;
        }
        case military::GeneralSpecialty::Artillery: {
            if (art_q > 0) {
                score += 95 + art_q * 18;
                if (inf_q + ac_q >= 3) score += 25; // Escolta de carne de cañón / antiaérea (guía Bruchmüller).
            } else {
                score -= 75; // No malgastar maestro de artillería sin cañones.
            }
            break;
        }
        case military::GeneralSpecialty::Armor: {
            if (tnk_q > 0 || ac_q > 0) {
                score += 75 + tnk_q * 24 + ac_q * 12;
                if (inf_q >= 4) score += 18; // Infantería absorbe bajas junto al blindado (guía Pershing).
            } else {
                score -= 60;
            }
            break;
        }
        case military::GeneralSpecialty::Cavalry: {
            if (cav_q > 0) {
                score += 80 + cav_q * 16 + ac_q * 8;
            } else if (ac_q > 0) {
                score += 20 + ac_q * 10; // Aceptable para vanguardia rápida si aún no hay caballería.
            } else {
                score -= 35;
            }
            break;
        }
        case military::GeneralSpecialty::Naval: {
            score += bb_q * 48 + cru_q * 30 + sub_q * 20 + qty * 6;
            if (bb_q + cru_q + sub_q == 0) {
                score -= 85; // Nunca poner a un almirante en un transporte solitario.
            }
            break;
        }
        case military::GeneralSpecialty::Air: {
            if (army.domain == military::UnitDomain::Air && (ftr_q + bmb_q) > 0) {
                score += 110 + ftr_q * 22 + bmb_q * 26;
            } else {
                // Solo usar un as aéreo en tierra como globo de reconocimiento si tiene ReconVisionPct.
                score += has_skill_type(spec, military::GeneralSkillType::ReconVisionPct) ? -25 : -90;
            }
            break;
        }
        case military::GeneralSpecialty::Fortress: {
            const std::int32_t fort_lv = province_fort_level_safe(ctx, army.location_province);
            score += fort_lv * 26;
            if (army.location_province == key_def) score += 55;
            if (army.location_province == capital && threats.capital_in_danger) score += 45;
            if (inf_q >= 6) score += 20;
            break;
        }
    }

    // 4. Ajuste por habilidades activas del general y estado táctico del ejército.
    const bool at_war_front = province_touches_war_enemy(ctx, army.location_province);
    const bool hot_border = province_touches_hostile_or_rival(ctx, army.location_province);

    if (has_skill_type(spec, military::GeneralSkillType::AttackPct)) {
        if (at_war_front) score += 35;
        else if (hot_border) score += 16;
        if (weights.expansion >= 120) score += 10;
    }
    if (has_skill_type(spec, military::GeneralSkillType::DefensePct)) {
        if (army.location_province == key_def) score += 35;
        if (army.location_province == capital) score += threats.capital_in_danger ? 40 : 12;
        if (at_war_front && threats.power_ratio_pct < 110) score += 20;
    }
    if (has_skill_type(spec, military::GeneralSkillType::SpeedPct)) {
        if (at_war_front || hot_border) score += 18;
    }
    if (has_skill_type(spec, military::GeneralSkillType::MoraleRecoveryPct)) {
        if (army.morale < 80) score += (80 - army.morale);
    }
    if (has_skill_type(spec, military::GeneralSkillType::ReconVisionPct)) {
        if (at_war_front || hot_border) score += 22;
    }
    if (has_skill_type(spec, military::GeneralSkillType::SiegeFortMitigation)) {
        if (at_war_front) score += 26;
    }
    if (has_skill_type(spec, military::GeneralSkillType::AntiSubmarinePct) && cru_q > 0) {
        score += 22;
    }

    // 5. Ubicación y moral provincial (regla de seguridad: no enviar héroes a provincias inestables).
    if (at_war_front) score += 22;
    else if (hot_border) score += 10;

    if (army.location_province == key_def && threats.total_threat_score >= 45) {
        score += 25;
    }
    const std::int32_t pmor = province_morale_safe(ctx, army.location_province);
    if (pmor < military::kGeneralDeployMinMorale) {
        return -10000;
    }
    score += (pmor - military::kGeneralDeployMinMorale) / 3;

    // 6. Pequeño bono para no romper un vínculo ya consolidado con XP.
    score += gs.level * 4;
    return score;
}

/// Comprueba que el ejército objetivo sea el más grande libre en esa provincia para su dominio,
/// ya que MilitarySystem::handle_general_ready elige la pila libre más numerosa al completar las 2h.
bool is_largest_free_army_in_province(
    const AIContext& ctx,
    const military::Army& candidate) noexcept {
    const std::int32_t cand_qty = candidate.total_quantity();
    for (const military::Army& a : ctx.mil->armies()) {
        if (!a.is_alive() || a.owner_nation != ctx.nation_id || a.id == candidate.id) continue;
        if (a.domain != candidate.domain || a.location_province != candidate.location_province) continue;
        if (a.general_id != military::kInvalidGeneralId || a.active_battle_id != military::kInvalidMilitaryId) continue;
        if (a.total_quantity() > cand_qty) return false;
    }
    return true;
}

} // namespace

void MilitaryAI::manage_generals(
    const AIContext& ctx,
    const PersonalityWeights& weights,
    const ThreatReport& threats,
    DecisionEngine& decisions,
    std::int32_t& out_errors) {
    if (ctx.world == nullptr || ctx.mil == nullptr) return;

    const auto gens = ctx.mil->generals_for_nation(ctx.nation_id);
    if (gens.empty()) return;

    const std::uint16_t key_def = find_key_defense_province(ctx, threats);
    const std::uint16_t capital = ctx.capital_province(ctx.nation_id);

    // 1. Cancelar movilizaciones obsoletas (provincia perdida, moral caída <65%, o sin flota libre para almirante).
    for (const military::GeneralState* gs : gens) {
        if (gs == nullptr || gs->status != military::GeneralStatus::Mobilizing) continue;
        const military::GeneralSpec* spec = military::find_general_spec(gs->general_id);
        if (spec == nullptr) continue;
        const std::uint16_t dpid = gs->deploy_province_id;
        bool invalid = (dpid >= ctx.world->provinces.size() ||
                        ctx.world->provinces[dpid].nation_id != ctx.nation_id ||
                        province_morale_safe(ctx, dpid) < military::kGeneralDeployMinMorale);
        if (!invalid && spec->specialty == military::GeneralSpecialty::Naval) {
            bool has_fleet = false;
            for (const military::Army& a : ctx.mil->armies()) {
                if (a.is_alive() && a.owner_nation == ctx.nation_id &&
                    a.domain == military::UnitDomain::Naval &&
                    a.location_province == dpid &&
                    a.general_id == military::kInvalidGeneralId &&
                    a.active_battle_id == military::kInvalidMilitaryId) {
                    has_fleet = true;
                    break;
                }
            }
            if (!has_fleet) invalid = true;
        }
        if (invalid) {
            if (ctx.mil->recall_general(ctx.nation_id, gs->general_id).is_ok()) {
                char buf[160];
                std::snprintf(buf, sizeof(buf),
                              "%s cancela movilización de %s hacia %s (objetivo ya no viable).",
                              ctx.nation_name(ctx.nation_id), spec->name, ctx.province_name(dpid));
                decisions.record_direct(ctx.nation_id, ctx.now, "Generales", 72, 1,
                                        "Supremacy 1914: Despliegue seguro de héroes", buf);
            }
        }
    }

    // 2. Reubicar generales desplegados en pilas casi destruidas o claramente subóptimas (sin combate).
    for (const military::GeneralState* gs : gens) {
        if (gs == nullptr || gs->status != military::GeneralStatus::Deployed) continue;
        const military::GeneralSpec* spec = military::find_general_spec(gs->general_id);
        const military::Army* cur = ctx.mil->find_army(gs->attached_army_id);
        if (spec == nullptr || cur == nullptr || !cur->is_alive()) continue;
        if (cur->active_battle_id != military::kInvalidMilitaryId) continue;

        const std::int32_t cur_qty = cur->total_quantity();
        const std::int32_t cur_score = score_general_for_army(ctx, *spec, *gs, *cur, threats, weights, key_def, capital);

        std::int32_t best_alt_score = -10000;
        for (const military::Army& a : ctx.mil->armies()) {
            if (!a.is_alive() || a.owner_nation != ctx.nation_id || a.id == cur->id) continue;
            if (a.general_id != military::kInvalidGeneralId) continue;
            if (a.active_battle_id != military::kInvalidMilitaryId) continue;
            if (!is_largest_free_army_in_province(ctx, a)) continue;
            const std::int32_t sc = score_general_for_army(ctx, *spec, *gs, a, threats, weights, key_def, capital);
            if (sc > best_alt_score) best_alt_score = sc;
        }

        const bool tiny_stack_rescue = (cur_qty <= 2 && best_alt_score >= 25);
        const bool major_upgrade = (cur_score < 20 && best_alt_score >= cur_score + 65);
        if (tiny_stack_rescue || major_upgrade) {
            if (ctx.mil->recall_general(ctx.nation_id, gs->general_id).is_ok()) {
                char buf[160];
                std::snprintf(buf, sizeof(buf),
                              "%s retira a %s de pila débil (%d uds.) para reasignarlo a mejor frente.",
                              ctx.nation_name(ctx.nation_id), spec->name, cur_qty);
                decisions.record_direct(ctx.nation_id, ctx.now, "Generales", 78, 2,
                                        "Supremacy 1914: Reasignación de héroe", buf);
            }
        }
    }

    // 3. Recolectar generales disponibles (Ready) ordenados por prioridad estratégica.
    struct ReadyGen {
        const military::GeneralState* gs = nullptr;
        const military::GeneralSpec* spec = nullptr;
        std::int32_t priority = 0;
    };
    std::vector<ReadyGen> ready;
    for (const military::GeneralState* gs : gens) {
        if (gs == nullptr || gs->status != military::GeneralStatus::Ready) continue;
        const military::GeneralSpec* spec = military::find_general_spec(gs->general_id);
        if (spec == nullptr) continue;
        ready.push_back({gs, spec, general_strategic_priority(*spec, *gs, threats, weights)});
    }
    if (ready.empty()) return;

    std::sort(ready.begin(), ready.end(), [](const ReadyGen& a, const ReadyGen& b) {
        return a.priority > b.priority;
    });

    // 4. Si se alcanzó el límite de 5 activos, evaluar si un general Ready muy superior debe reemplazar al peor desplegado.
    if (ctx.mil->active_general_count(ctx.nation_id) >= military::kMaxActiveGeneralsPerNation) {
        const ReadyGen& top_ready = ready.front();
        const military::GeneralState* worst_deployed = nullptr;
        const military::GeneralSpec* worst_spec = nullptr;
        std::int32_t worst_val = 100000;
        for (const military::GeneralState* gs : gens) {
            if (gs == nullptr || gs->status != military::GeneralStatus::Deployed) continue;
            const military::GeneralSpec* spec = military::find_general_spec(gs->general_id);
            const military::Army* cur = ctx.mil->find_army(gs->attached_army_id);
            if (spec == nullptr || cur == nullptr || !cur->is_alive()) continue;
            if (cur->active_battle_id != military::kInvalidMilitaryId) continue;
            const std::int32_t val = general_strategic_priority(*spec, *gs, threats, weights) +
                                     (cur->total_quantity() <= 2 ? -50 : 0);
            if (val < worst_val) {
                worst_val = val;
                worst_deployed = gs;
                worst_spec = spec;
            }
        }
        if (worst_deployed != nullptr && worst_spec != nullptr && top_ready.priority >= worst_val + 40) {
            // Confirmar que exista un ejército apto para el nuevo general antes de retirar al actual.
            bool has_target = false;
            for (const military::Army& a : ctx.mil->armies()) {
                if (!a.is_alive() || a.owner_nation != ctx.nation_id) continue;
                if (a.general_id != military::kInvalidGeneralId) continue;
                if (a.active_battle_id != military::kInvalidMilitaryId) continue;
                if (score_general_for_army(ctx, *top_ready.spec, *top_ready.gs, a, threats, weights, key_def, capital) >= 15) {
                    if (ctx.mil->can_deploy_general(ctx.nation_id, top_ready.gs->general_id, a.location_province, nullptr)) {
                        has_target = true;
                        break;
                    }
                }
            }
            if (has_target && ctx.mil->recall_general(ctx.nation_id, worst_deployed->general_id).is_ok()) {
                char buf[160];
                std::snprintf(buf, sizeof(buf),
                              "%s releva a %s para desplegar a %s (prioridad superior en el límite de 5).",
                              ctx.nation_name(ctx.nation_id), worst_spec->name, top_ready.spec->name);
                decisions.record_direct(ctx.nation_id, ctx.now, "Generales", 82, 2,
                                        "Supremacy 1914: Optimización de los 5 slots", buf);
            }
        }
    }

    // 5. Desplegar los mejores generales disponibles en sus ejércitos óptimos (máx. 2 por ciclo para estabilidad).
    std::int32_t active_count = ctx.mil->active_general_count(ctx.nation_id);
    std::int32_t deployed_this_cycle = 0;
    std::vector<std::uint16_t> reserved_provinces;
    reserved_provinces.reserve(4U);

    for (const ReadyGen& rg : ready) {
        if (active_count >= military::kMaxActiveGeneralsPerNation || deployed_this_cycle >= 2) break;

        const military::Army* best_army = nullptr;
        std::int32_t best_score = 0;

        for (const military::Army& a : ctx.mil->armies()) {
            if (!a.is_alive() || a.owner_nation != ctx.nation_id) continue;
            if (a.general_id != military::kInvalidGeneralId) continue;
            if (a.active_battle_id != military::kInvalidMilitaryId) continue;
            if (!is_largest_free_army_in_province(ctx, a)) continue;
            // Evitar enviar dos generales a la misma provincia en el mismo ciclo (regla de no-apilamiento).
            const bool already_reserved = std::find(reserved_provinces.begin(), reserved_provinces.end(),
                                                    a.location_province) != reserved_provinces.end();
            if (already_reserved) continue;

            const std::int32_t sc = score_general_for_army(ctx, *rg.spec, *rg.gs, a, threats, weights, key_def, capital);
            if (sc <= 0) continue; // Nunca desplegar si el emparejamiento es pobre o peligroso.
            if (sc > best_score) {
                if (ctx.mil->can_deploy_general(ctx.nation_id, rg.gs->general_id, a.location_province, nullptr)) {
                    best_score = sc;
                    best_army = &a;
                }
            }
        }

        if (best_army != nullptr) {
            const auto derr = ctx.mil->deploy_general(ctx.nation_id, rg.gs->general_id, best_army->location_province);
            if (derr.is_ok()) {
                ++active_count;
                ++deployed_this_cycle;
                reserved_provinces.push_back(best_army->location_province);
                char buf[160];
                std::snprintf(buf, sizeof(buf),
                              "%s despliega a %s (%s Nv%d) en %s con pila de %d uds. (sinergia %d).",
                              ctx.nation_name(ctx.nation_id),
                              rg.spec->name,
                              military::general_specialty_es(rg.spec->specialty),
                              rg.gs->level,
                              ctx.province_name(best_army->location_province),
                              best_army->total_quantity(),
                              best_score);
                decisions.record_direct(ctx.nation_id, ctx.now, "Generales",
                                        clamp_i32(60 + best_score / 4, 50, 99), 3,
                                        "Supremacy 1914: Concentración de héroe", buf);
            } else {
                ++out_errors;
            }
        }
    }
}

void MilitaryAI::execute(
    const AIContext& ctx,
    const PersonalityWeights& weights,
    const EconomicPlan& econ_plan,
    const ThreatReport& threats,
    StrategicPlanner& planner,
    LogisticsAI& logistics,
    DecisionEngine& decisions,
    std::int32_t& out_amph_planned,
    std::int32_t& out_errors) {
    if (ctx.world == nullptr || ctx.mil == nullptr || ctx.diplo == nullptr || ctx.intel == nullptr) return;

    // 0. Gestión doctrinal de Generales / Héroes (guías de Supremacy 1914).
    manage_generals(ctx, weights, threats, decisions, out_errors);

    std::int32_t cancelled = 0;
    planner.prune_and_validate(ctx, cancelled);

    const std::uint16_t key_def = find_key_defense_province(ctx, threats);
    const std::uint16_t capital = ctx.capital_province(ctx.nation_id);
    std::int32_t orders_issued = 0;

    // 0b. Guerra naval activa con presupuesto propio para que patrullas navales no bloqueen ofensivas terrestres.
    std::int32_t naval_orders_issued = 0;
    logistics.execute_naval_warfare_and_patrols(ctx, threats, decisions, naval_orders_issued);

    // 1. Mantener al menos una campaña defensiva si hay amenaza real o capital expuesta.
    if (key_def != world::kNoProvince && threats.total_threat_score >= 45) {
        planner.create_or_update_campaign(
            threats.capital_in_danger ? CampaignKind::IndustrialDefense : CampaignKind::BorderDefense,
            threats.primary_rival, key_def, key_def,
            std::max(15, threats.known_enemy_total_strength / 2),
            threats.total_threat_score, false, ctx.now,
            "Amenaza fronteriza detectada",
            "Reducción del peligro en la frontera",
            "Cobertura defensiva y reserva de capital");
    }

    // 2. Abortar marchas cuyo objetivo/tramo pasó a dueño neutral y listar ejércitos terrestres ociosos.
    std::vector<std::uint32_t> stale_neutral_moves;
    for (const military::Army& a : ctx.mil->armies()) {
        if (!a.is_alive() || a.owner_nation != ctx.nation_id || a.domain != military::UnitDomain::Land) continue;
        if (a.state != military::OperationalState::InTransit &&
            a.move_event_id == simulation::kInvalidEventId) {
            continue;
        }
        bool hits_neutral = false;
        if (a.destination_province < ctx.world->provinces.size()) {
            const std::uint8_t dst_own = ctx.world->provinces[a.destination_province].nation_id;
            if (dst_own < ctx.world->nations.size() &&
                !ctx.diplo->is_at_war(ctx.nation_id, dst_own) &&
                !ctx.mil->can_nation_transit(ctx.nation_id, dst_own)) {
                hits_neutral = true;
            }
        }
        if (!hits_neutral && a.route_index < a.route.size()) {
            const std::uint16_t next_pid = a.route[a.route_index];
            if (next_pid < ctx.world->provinces.size()) {
                const std::uint8_t hop_own = ctx.world->provinces[next_pid].nation_id;
                if (hop_own < ctx.world->nations.size() &&
                    !ctx.diplo->is_at_war(ctx.nation_id, hop_own) &&
                    !ctx.mil->can_nation_transit(ctx.nation_id, hop_own)) {
                    hits_neutral = true;
                }
            }
        }
        if (hits_neutral) stale_neutral_moves.push_back(a.id);
    }
    for (const std::uint32_t sid : stale_neutral_moves) {
        (void)ctx.mil->cancel_move_order(sid);
    }

    std::vector<std::uint32_t> idle_land_ids;
    for (const military::Army& a : ctx.mil->armies()) {
        if (a.is_alive() && a.owner_nation == ctx.nation_id &&
            a.domain == military::UnitDomain::Land &&
            a.state == military::OperationalState::Active &&
            a.location_province != world::kNoProvince &&
            !(a.delay_event_id != simulation::kInvalidEventId && a.delay_until_time > ctx.now)) {
            idle_land_ids.push_back(a.id);
        }
    }

    // 3. Evaluar ofensivas terrestres coordinadas en múltiples frentes (manteniendo piso mínimo de retaguardia/costa).
    const auto* my_col = (ctx.victory != nullptr && ctx.victory->is_initialized())
                       ? ctx.victory->nation_coalition(ctx.nation_id)
                       : nullptr;
    const std::uint8_t col_target = (my_col != nullptr) ? my_col->coordinated_target_nation : world::kNoNation;
    const std::int32_t total_land_units = count_nation_land_units(ctx);

    auto count_friendly_armies_in = [&](std::uint16_t pid) noexcept -> int {
        int cnt = 0;
        for (const military::Army& ar : ctx.mil->armies()) {
            if (ar.is_alive() && ar.owner_nation == ctx.nation_id &&
                ar.domain == military::UnitDomain::Land &&
                ar.location_province == pid && ar.state != military::OperationalState::InTransit) {
                ++cnt;
            }
        }
        return cnt;
    };

    auto count_friendly_units_in = [&](std::uint16_t pid) noexcept -> std::int32_t {
        std::int32_t cnt = 0;
        for (const military::Army& ar : ctx.mil->armies()) {
            if (ar.is_alive() && ar.owner_nation == ctx.nation_id &&
                ar.domain == military::UnitDomain::Land &&
                ar.location_province == pid) {
                cnt += ar.total_quantity();
            }
        }
        return cnt;
    };

    auto is_ranged_siege_only = [](const military::Army& ar) noexcept -> bool {
        if (ar.domain != military::UnitDomain::Land) return false;
        bool has_ranged = false;
        bool has_screen = false;
        for (const auto& ug : ar.units) {
            if (ug.quantity <= 0) continue;
            if (ug.type == military::UnitType::Artillery ||
                ug.type == military::UnitType::RailroadGun) {
                has_ranged = true;
            } else {
                has_screen = true;
            }
        }
        return has_ranged && !has_screen;
    };

    auto is_slow_siege_army = [](const military::Army& ar) noexcept -> bool {
        for (const auto& ug : ar.units) {
            if (ug.quantity > 0 &&
                (ug.type == military::UnitType::Artillery ||
                 ug.type == military::UnitType::RailroadGun)) {
                return true;
            }
        }
        return false;
    };

    auto army_has_railgun = [](const military::Army& ar) noexcept -> bool {
        for (const auto& ug : ar.units) {
            if (ug.quantity > 0 && ug.type == military::UnitType::RailroadGun) return true;
        }
        return false;
    };

    std::vector<std::int32_t> departed_from_prov(ctx.world->provinces.size(), 0);

    // Doctrina de frente único + reserva de retaguardia:
    std::uint8_t primary_front_enemy = world::kNoNation;
    std::int32_t best_front_score = -9999;
    const std::int32_t my_provs_mil = ctx.own_province_count();
    for (std::size_t j = 0; j < ctx.world->nations.size() && j < kMaxAINations; ++j) {
        const auto other = static_cast<std::uint8_t>(j);
        if (other == ctx.nation_id || !ctx.diplo->is_at_war(ctx.nation_id, other)) continue;
        const auto& rel_f = ctx.diplo->relation(ctx.nation_id, other);
        if (rel_f.shared_borders == 0U) continue;
        int e_provs = 0;
        for (const world::Province& pr : ctx.world->provinces) {
            if (pr.nation_id == other) ++e_provs;
        }
        if (e_provs == 0) continue;
        const std::int32_t fscore = (other == col_target ? 80 : 0) +
                                    (e_provs <= 3 ? 50 : std::max(0, 30 - e_provs)) +
                                    static_cast<std::int32_t>(std::min<std::uint32_t>(20U, rel_f.shared_borders * 5U));
        if (fscore > best_front_score) {
            best_front_score = fscore;
            primary_front_enemy = other;
        }
    }

    // Reserva móvil de retaguardia (capital o provincia interior detrás del frente).
    std::uint16_t rear_reserve_pid = capital;
    if (rear_reserve_pid == world::kNoProvince || ctx.world->provinces[rear_reserve_pid].nation_id != ctx.nation_id) {
        rear_reserve_pid = key_def;
    }
    const bool keep_rear_reserve = (my_provs_mil >= 6 && idle_land_ids.size() >= 4U &&
                                    rear_reserve_pid != world::kNoProvince &&
                                    !province_touches_war_enemy(ctx, rear_reserve_pid));
    std::uint32_t reserve_army_id = military::kInvalidMilitaryId;
    if (keep_rear_reserve) {
        std::int32_t best_res_score = -1;
        for (std::uint32_t aid : idle_land_ids) {
            const military::Army* ar = ctx.mil->find_army(aid);
            if (ar == nullptr || !ar->is_alive()) continue;
            // Nunca bloquear como reserva un ejército grande (>6 uds.) ni tropas en el frente activo.
            if (province_touches_war_enemy(ctx, ar->location_province)) continue;
            const std::int32_t aq = ar->total_quantity();
            if (aq > 6) continue;
            const std::int32_t res_score = (ar->location_province == rear_reserve_pid ? 150 : 60) +
                                           (aq >= 2 && aq <= 5 ? 30 : 0);
            if (res_score > best_res_score) {
                best_res_score = res_score;
                reserve_army_id = ar->id;
            }
        }
    }

    std::vector<std::uint32_t> used_army_ids;
    if (reserve_army_id != military::kInvalidMilitaryId) {
        used_army_ids.push_back(reserve_army_id);
    }
    // Precalcular objetivos de refuerzo de retaguardia/costa/frontera para reservar presupuesto defensivo antes de atacar.
    struct ReinfTarget {
        std::uint16_t pid = world::kNoProvince;
        std::int32_t priority = 0;
        std::int32_t needed_units = 2;
        bool urgent_breach = false;
        bool is_war_front = false;
    };
    std::vector<ReinfTarget> reinf_targets;
    std::int32_t reargap_count = 0;
    for (const world::Province& pr : ctx.world->provinces) {
        if (pr.nation_id != ctx.nation_id) continue;
        bool war_bdr = false;
        bool col_bdr = false;
        bool rival_bdr = false;
        bool neutral_bdr = false;
        bool untrusted_ally_bdr = false;
        for (const world::ProvinceNeighbor& nb : pr.neighbors) {
            if (nb.province_id >= ctx.world->provinces.size()) continue;
            const std::uint8_t own = ctx.world->provinces[nb.province_id].nation_id;
            if (own == ctx.nation_id || own >= ctx.world->nations.size()) continue;
            if (ctx.diplo->is_at_war(ctx.nation_id, own)) {
                war_bdr = true;
                if (own == col_target) col_bdr = true;
            } else {
                const auto& rel_nb = ctx.diplo->relation(ctx.nation_id, own);
                if (own == col_target || rel_nb.opinion <= -10) {
                    rival_bdr = true;
                } else if (rel_nb.state == DiplomaticState::Neutral) {
                    neutral_bdr = true;
                } else if (rel_nb.trust < 68) {
                    untrusted_ally_bdr = true;
                }
            }
        }

        const std::int32_t floor_req = compute_province_garrison_floor(
            ctx, pr.id, world::kNoProvince, threats, total_land_units);
        const std::int32_t units_here = count_friendly_units_in(pr.id);
        const bool below_floor = (units_here < floor_req);
        const bool low_morale_unguarded = (province_morale_safe(ctx, pr.id) < 35 && units_here == 0);
        const bool rear_empty = (pr.id == rear_reserve_pid && units_here < 3);
        if (!war_bdr && !below_floor && !rival_bdr && !untrusted_ally_bdr &&
            pr.id != key_def && !low_morale_unguarded && !rear_empty) {
            continue;
        }

        const std::int32_t fort_lvl = province_fort_level_safe(ctx, pr.id);
        const bool is_port = (pr.is_coastal &&
                              ctx.mil->naval_graph().primary_port_for_province(pr.id) != military::kInvalidNavalNode);
        std::int32_t prio = 0;
        bool urgent_breach = false;
        const std::int32_t deficit_u = std::max<std::int32_t>(1, floor_req - units_here);
        if (war_bdr) {
            prio = 100 + (col_bdr ? 35 : 0) + (pr.id == capital ? 40 : 0) - units_here * 6;
            if (units_here <= 1) {
                prio += 48;
                urgent_breach = true;
            }
        } else if (pr.is_coastal && below_floor) {
            prio = 94 + (threats.coastal_landing_threat ? 18 : 0) + (is_port ? 14 : 0) - units_here * 8;
            if (units_here == 0 && (threats.coastal_landing_threat || is_port)) {
                urgent_breach = true;
            }
        } else if (below_floor && (rival_bdr || neutral_bdr || untrusted_ally_bdr)) {
            prio = 86 + (rival_bdr ? 16 : 6) + (fort_lvl >= 1 ? 10 : 0) - units_here * 8;
        } else if (low_morale_unguarded) {
            prio = 88;
        } else if (rear_empty) {
            prio = 78 - units_here * 5;
        } else if (pr.id == key_def) {
            prio = 72 - units_here * 4;
        } else if (rival_bdr) {
            prio = ((units_here <= 1) ? (60 - units_here * 10) : (40 - units_here * 2)) +
                   ((fort_lvl >= 1) ? 15 : 0);
        } else if (untrusted_ally_bdr && units_here <= 1) {
            prio = 48;
        }
        if (prio > 20) {
            if (below_floor || urgent_breach) ++reargap_count;
            reinf_targets.push_back({pr.id, prio, std::clamp<std::int32_t>(deficit_u, 1, 5), urgent_breach, war_bdr});
        }
    }
    std::sort(reinf_targets.begin(), reinf_targets.end(),
              [](const ReinfTarget& l, const ReinfTarget& r) { return l.priority > r.priority; });

    const std::int32_t reserve_reinf_budget = std::min<std::int32_t>(4, reargap_count);
    const std::int32_t max_offense_orders = std::max<std::int32_t>(
        2, ctx.config->max_orders_per_military_eval - reserve_reinf_budget);

    const std::int32_t total_world_provs = std::max<std::int32_t>(1, static_cast<std::int32_t>(ctx.world->provinces.size()));
    std::int32_t bloc_provs = my_provs_mil;
    if (my_col != nullptr) {
        bloc_provs = 0;
        for (std::uint8_t m : my_col->members) {
            for (const world::Province& pr_b : ctx.world->provinces) {
                if (pr_b.nation_id == m) ++bloc_provs;
            }
        }
    }
    const bool dominant_bloc = (bloc_provs * 100 >= total_world_provs * 35);
    const bool crisis_can_finish = (econ_plan.fiscal_state == FiscalState::Insolvent || econ_plan.in_crisis);
    const bool econ_allows_offense = !idle_land_ids.empty();
    if (threats.active_war_fronts > 0 && econ_allows_offense &&
        orders_issued < max_offense_orders) {
        const NationIntelView* view = ctx.intel->nation_view(ctx.nation_id);
        const std::int32_t base_min_ratio = std::max(85, ctx.config->offensive_power_ratio_pct - 20);
        const std::int32_t min_atk_ratio = crisis_can_finish
                                             ? std::max(115, base_min_ratio)
                                             : (dominant_bloc ? 78 : base_min_ratio);

        // 2b. Predicción de movimiento e intercepción temprana (niebla de guerra respetada):
        //     Si una fuerza enemiga observada marcha hacia una provincia propia indefensa o débil,
        //     despachar la tropa libre más cercana para frenarla/defenderla (marcha forzada si urge).
        if (view != nullptr && !idle_land_ids.empty() && orders_issued < ctx.config->max_orders_per_military_eval) {
            struct IncomingThreat {
                std::uint16_t target_pid = world::kNoProvince;
                std::int32_t est_qty = 0;
                std::int64_t eta_sec = 0;
            };
            std::vector<IncomingThreat> incoming;
            incoming.reserve(8U);
            for (const ObservedArmyContact& oc : view->observed_contacts) {
                if (oc.domain != military::UnitDomain::Land ||
                    !ctx.diplo->is_at_war(ctx.nation_id, oc.owner_nation)) {
                    continue;
                }
                const military::Army* en = ctx.mil->find_army(oc.army_id_hint);
                if (en == nullptr || !en->is_alive() || en->state != military::OperationalState::InTransit) continue;
                std::uint16_t tgt_pid = world::kNoProvince;
                if (en->route_index < en->route.size()) {
                    tgt_pid = en->route[en->route_index];
                } else {
                    tgt_pid = en->destination_province;
                }
                if (tgt_pid >= ctx.world->provinces.size()) continue;
                if (ctx.world->provinces[tgt_pid].nation_id != ctx.nation_id) continue;
                const std::int32_t def_here = count_friendly_units_in(tgt_pid);
                const std::int32_t en_qty = std::max<std::int32_t>(1, en->total_quantity());
                if (def_here >= en_qty) continue;
                const std::int64_t eta = std::max<std::int64_t>(0, en->move_eta_time - ctx.now);
                incoming.push_back({tgt_pid, en_qty, eta});
            }
            std::sort(incoming.begin(), incoming.end(), [](const IncomingThreat& l, const IncomingThreat& r) {
                return l.eta_sec < r.eta_sec;
            });
            std::int32_t intercepts = 0;
            for (const IncomingThreat& inc : incoming) {
                if (intercepts >= 2 || orders_issued >= ctx.config->max_orders_per_military_eval) break;
                std::uint32_t best_id = military::kInvalidMilitaryId;
                float best_d = 999999.0f;
                for (std::uint32_t aid : idle_land_ids) {
                    if (std::find(used_army_ids.begin(), used_army_ids.end(), aid) != used_army_ids.end()) continue;
                    const military::Army* a = ctx.mil->find_army(aid);
                    if (a == nullptr || !a->is_alive() || a->state != military::OperationalState::Active) continue;
                    if (is_ranged_siege_only(*a)) continue;
                    if (a->location_province == inc.target_pid) continue;
                    const float d = province_dist_px_local(*ctx.world, a->location_province, inc.target_pid);
                    if (d < best_d && d <= 220.0f) {
                        std::vector<std::uint16_t> route;
                        float rdist = 0.0f;
                        std::int64_t rsec = 0;
                        if (ctx.mil->find_route(aid, inc.target_pid, route, rdist, rsec).is_ok() &&
                            !route.empty() && route.size() <= 3U) {
                            best_d = d;
                            best_id = aid;
                        }
                    }
                }
                if (best_id == military::kInvalidMilitaryId) continue;
                const military::Army* resp = ctx.mil->find_army(best_id);
                if (resp == nullptr || !resp->is_alive()) continue;
                const std::uint16_t src_p = resp->location_province;
                std::uint32_t move_id = best_id;
                const std::int32_t resp_q = resp->total_quantity();
                const bool leave_one = (resp_q >= 4 && province_touches_war_enemy(ctx, src_p));
                if (leave_one) {
                    military::UnitType st = military::UnitType::Infantry;
                    std::int32_t sq = 0;
                    for (const auto& ug : resp->units) {
                        if (ug.type == military::UnitType::Artillery || ug.type == military::UnitType::RailroadGun) continue;
                        if (ug.quantity > sq) { st = ug.type; sq = ug.quantity; }
                    }
                    const std::int32_t send_q = std::min(sq - 1, std::max<std::int32_t>(2, inc.est_qty));
                    if (send_q >= 1) {
                        std::uint32_t det_id = military::kInvalidMilitaryId;
                        if (ctx.mil->split_army(best_id, st, send_q, det_id).is_ok() &&
                            det_id != military::kInvalidMilitaryId) {
                            move_id = det_id;
                            used_army_ids.push_back(best_id);
                        }
                    }
                }
                const military::Army* mv = ctx.mil->find_army(move_id);
                if (mv != nullptr && ctx.mil->issue_move_order(move_id, inc.target_pid).is_ok()) {
                    departed_from_prov[src_p] += mv->total_quantity();
                    if (!is_slow_siege_army(*mv) && mv->morale >= 65) {
                        ctx.mil->set_forced_march(move_id, true);
                    }
                    used_army_ids.push_back(move_id);
                    ++orders_issued;
                    ++intercepts;
                    char buf[160];
                    std::snprintf(buf, sizeof(buf),
                                  "%s intercepta avance enemigo hacia %s desde %s para frenar la penetración.",
                                  ctx.nation_name(ctx.nation_id),
                                  ctx.province_name(inc.target_pid),
                                  ctx.province_name(src_p));
                    decisions.record_direct(ctx.nation_id, ctx.now, "Táctica", 88, 2,
                                            "Previsión de movimiento e intercepción", buf);
                }
            }
        }

        // 3a. Posicionamiento y "hit-and-run" de artillería / cañón ferroviario (guías Supremacy 1914):
        //     Mantener las piezas en su propia batería, a rango máximo y detrás de pantalla amiga;
        //     replegarlas si un ejército enemigo se acerca peligrosamente a cuerpo a cuerpo.
        for (std::uint32_t aid : idle_land_ids) {
            if (orders_issued >= max_offense_orders) break;
            if (std::find(used_army_ids.begin(), used_army_ids.end(), aid) != used_army_ids.end()) continue;
            const military::Army* ar = ctx.mil->find_army(aid);
            if (ar == nullptr || !ar->is_alive() || !is_ranged_siege_only(*ar)) continue;

            const float rng_px = ctx.mil->army_bombard_range_px(ar->id);
            float ax = 0.0f, ay = 0.0f;
            ctx.mil->army_world_position(*ar, ctx.now, ax, ay);
            const bool is_rg = army_has_railgun(*ar);

            // ¿Hay enemigo peligrosamente cerca sin escudo amigo en la provincia? -> Retroceder (kite).
            bool enemy_too_close = false;
            if (view != nullptr && rng_px > 4.0f) {
                const bool has_local_screen = (count_friendly_units_in(ar->location_province) > ar->total_quantity());
                for (const ObservedArmyContact& oc : view->observed_contacts) {
                    if (oc.domain != military::UnitDomain::Land ||
                        !ctx.diplo->is_at_war(ctx.nation_id, oc.owner_nation)) continue;
                    const military::Army* en = ctx.mil->find_army(oc.army_id_hint);
                    if (en == nullptr || !en->is_alive()) continue;
                    float ex = 0.0f, ey = 0.0f;
                    ctx.mil->army_world_position(*en, ctx.now, ex, ey);
                    const float ed = std::hypot(ex - ax, ey - ay);
                    if (!has_local_screen && ed <= rng_px * 0.42f) {
                        enemy_too_close = true;
                        break;
                    }
                }
            }
            if (enemy_too_close) {
                std::uint16_t safe_pid = world::kNoProvince;
                float best_safe_d = -1.0f;
                const auto& cur_pr = ctx.world->provinces[ar->location_province];
                for (const world::ProvinceNeighbor& nb : cur_pr.neighbors) {
                    if (nb.province_id >= ctx.world->provinces.size()) continue;
                    const auto& np = ctx.world->provinces[nb.province_id];
                    if (np.nation_id != ctx.nation_id) continue;
                    if (is_rg && !ctx.mil->is_railroad_operational_for(np.id, ctx.nation_id)) continue;
                    if (province_touches_war_enemy(ctx, np.id)) continue;
                    const float d = province_dist_px_local(*ctx.world, ar->location_province, np.id);
                    if (d > best_safe_d) {
                        best_safe_d = d;
                        safe_pid = np.id;
                    }
                }
                if (safe_pid != world::kNoProvince && ctx.mil->issue_move_order(ar->id, safe_pid).is_ok()) {
                    ++orders_issued;
                    used_army_ids.push_back(ar->id);
                    continue;
                }
            }

            bool enemy_in_range = false;
            for (const world::Province& ep : ctx.world->provinces) {
                if (ep.nation_id == ctx.nation_id || ep.nation_id >= ctx.world->nations.size()) continue;
                if (!ctx.diplo->is_at_war(ctx.nation_id, ep.nation_id)) continue;
                if (std::hypot(ep.center_x - ax, ep.center_y - ay) <= rng_px) {
                    enemy_in_range = true;
                    break;
                }
            }
            if (enemy_in_range) {
                used_army_ids.push_back(ar->id);
                continue;
            }
            std::uint16_t best_stand = world::kNoProvince;
            float best_sc = -999999.0f;
            for (const world::Province& fp : ctx.world->provinces) {
                if (fp.nation_id != ctx.nation_id || fp.id == ar->location_province) continue;
                if (is_rg && !ctx.mil->is_railroad_operational_for(fp.id, ctx.nation_id)) continue;
                if (!province_touches_war_enemy(ctx, fp.id) && !(fp.is_coastal && threats.coastal_landing_threat)) {
                    continue;
                }
                const float d = province_dist_px_local(*ctx.world, ar->location_province, fp.id);
                // Preferir provincias CON pantalla amiga protegiendo la artillería ("meatshield").
                const bool screened = (count_friendly_units_in(fp.id) >= 3);
                const float sc = (screened ? 120.0f : 0.0f) - d;
                if (sc > best_sc) {
                    std::vector<std::uint16_t> route;
                    float rdist = 0.0f;
                    std::int64_t rsec = 0;
                    if (ctx.mil->find_route(ar->id, fp.id, route, rdist, rsec).is_ok() && route.size() > 1U) {
                        best_sc = sc;
                        best_stand = fp.id;
                    }
                }
            }
            if (best_stand != world::kNoProvince && ctx.mil->issue_move_order(ar->id, best_stand).is_ok()) {
                ++orders_issued;
                used_army_ids.push_back(ar->id);
            } else {
                used_army_ids.push_back(ar->id);
            }
        }

        struct AtkCandidate {
            std::uint32_t army_id = military::kInvalidMilitaryId;
            std::uint16_t from_prov = world::kNoProvince;
            std::uint16_t to_prov = world::kNoProvince;
            std::uint8_t enemy = world::kNoNation;
            std::int32_t score = -999;
            std::int32_t est_def = 0;
            std::int32_t fort_lvl = 0;
        };
        std::vector<AtkCandidate> candidates;
        std::vector<AtkCandidate> all_links;
        candidates.reserve(idle_land_ids.size());
        all_links.reserve(idle_land_ids.size() * 2U);

        const std::int64_t hour_of_day = (ctx.now % simulation::kSecondsPerDay) / simulation::kSecondsPerHour;
        const bool near_day_change = (hour_of_day >= 18);
        auto army_has_siege = [](const military::Army& ar) noexcept -> bool {
            for (const auto& ug : ar.units) {
                if (ug.type == military::UnitType::Artillery ||
                    ug.type == military::UnitType::Tank ||
                    ug.type == military::UnitType::RailroadGun) {
                    return true;
                }
            }
            return false;
        };
        // Precalcular conteo de provincias por nación una sola vez (O(P)).
        std::array<int, kMaxAINations> enemy_prov_counts = {};
        for (const world::Province& pr : ctx.world->provinces) {
            if (pr.nation_id < kMaxAINations) ++enemy_prov_counts[pr.nation_id];
        }
        const std::int32_t mil_day = std::max<std::int32_t>(
            1, static_cast<std::int32_t>(ctx.now / simulation::kSecondsPerDay) + 1);
        const std::int32_t fog_default_def = std::clamp(5 + mil_day / 3, 6, 12);

        for (std::uint32_t aid : idle_land_ids) {
            if (std::find(used_army_ids.begin(), used_army_ids.end(), aid) != used_army_ids.end()) continue;
            const military::Army* a = ctx.mil->find_army(aid);
            if (a == nullptr || !a->is_alive() || is_ranged_siege_only(*a)) continue;
            if (a->location_province == capital && threats.capital_in_danger &&
                count_friendly_armies_in(capital) <= 1) {
                continue;
            }
            const std::int32_t my_atk = army_power(*ctx.mil, *a, true);
            const std::int32_t my_qty = a->total_quantity();
            const bool has_siege = army_has_siege(*a);
            const world::Province& cur_p = ctx.world->provinces[a->location_province];
            AtkCandidate best_for_army;
            for (const world::ProvinceNeighbor& nb : cur_p.neighbors) {
                const world::Province& np = ctx.world->provinces[nb.province_id];
                if (!ctx.diplo->is_at_war(ctx.nation_id, np.nation_id)) continue;
                const std::int32_t fort_lvl = (ctx.pm != nullptr)
                                            ? static_cast<std::int32_t>(ctx.pm->building_level(np.id, province::BuildingType::Fortress))
                                            : 0;
                const bool intel_known = (view != nullptr &&
                                          view->provinces[np.id].level != KnowledgeLevel::Unknown &&
                                          view->provinces[np.id].confidence_pct >= 50 &&
                                          fort_lvl < 2);
                const std::int32_t est_def = intel_known
                                           ? view->provinces[np.id].estimated_strength
                                           : std::max(view != nullptr ? view->provinces[np.id].estimated_strength : 0,
                                                      fog_default_def + (fort_lvl >= 2 ? 6 : 0));
                const bool is_holdout = (np.nation_id < kMaxAINations && enemy_prov_counts[np.nation_id] <= 3);
                // Detectar bolsas rodeadas o puertos tomados por el enemigo (ej. Prusia Oriental, Portugal sur, puerto alemán).
                std::int32_t own_adj_to_np = 0;
                std::int32_t enemy_adj_to_np = 0;
                for (const world::ProvinceNeighbor& enb : np.neighbors) {
                    if (enb.province_id >= ctx.world->provinces.size()) continue;
                    const std::uint8_t nown = ctx.world->provinces[enb.province_id].nation_id;
                    if (nown == ctx.nation_id) ++own_adj_to_np;
                    else if (nown == np.nation_id) ++enemy_adj_to_np;
                }
                const bool is_pocket = is_holdout || (enemy_adj_to_np == 0 && own_adj_to_np >= 1) || (own_adj_to_np >= 2 && enemy_adj_to_np <= 1);
                const bool is_captured_port = (np.is_coastal && own_adj_to_np >= 2);
                const std::int32_t effective_min_ratio = (is_pocket || is_captured_port || dominant_bloc)
                                                           ? std::min<std::int32_t>(min_atk_ratio, 80)
                                                           : min_atk_ratio;

                const std::int32_t ratio = (my_atk * 100) / std::max(1, est_def);
                const bool weak_target = (intel_known && est_def <= 6 && my_qty >= 2 && fort_lvl <= 1);
                const bool overwhelming_pocket = (is_pocket && my_qty >= 4 && ratio >= 80);
                // Evitar cargas ciegas / goteo contra fortalezas Nv2+ ocultas sin artillería o masa suficiente,
                // salvo al cerrar bolsas pequeñas o con dominio claro del mapa.
                if (!overwhelming_pocket && !dominant_bloc && est_def >= 8 && my_qty < 5 && !has_siege && ratio < 170) continue;
                if (!overwhelming_pocket && !is_holdout && fort_lvl >= 2 && !has_siege &&
                    (!intel_known || est_def > 3) && my_qty < 10 && ratio < 155) continue;

                if (ratio >= effective_min_ratio || weak_target || overwhelming_pocket) {
                    std::int32_t score = ratio + (weights.expansion - 100) / 2;
                    if (np.nation_id == primary_front_enemy) score += 35;
                    if (np.nation_id == col_target) score += 45;
                    if (my_col != nullptr && my_col->coordinated_target_province == np.id) score += 35;
                    if (is_pocket) score += 90;
                    if (is_captured_port) score += 75;
                    if (ctx.capital_province(np.nation_id) == np.id) {
                        score += 30 + (near_day_change ? 25 : 0);
                    }
                    if (ctx.econ != nullptr) {
                        if (const auto* pe = ctx.econ->province_economy(np.id)) {
                            if (pe->has_secondary_resource) {
                                score += 28;
                                if (pe->primary_resource == economy::ResourceId::Iron ||
                                    pe->primary_resource == economy::ResourceId::Wood ||
                                    pe->primary_resource == economy::ResourceId::Oil) {
                                    score += 14; // Snowball estratégico (Hierro/Madera/Petróleo doble)
                                }
                            }
                        }
                    }
                    if (is_holdout) score += 42;
                    if (fort_lvl >= 1 && has_siege) score += 22;
                    else if (fort_lvl >= 2 && !has_siege && !is_holdout) score -= (intel_known ? 30 : 45);
                    if (a->general_id != military::kInvalidGeneralId) {
                        if (const auto* gs = military::find_general_spec(a->general_id)) {
                            if (gs->specialty != military::GeneralSpecialty::Fortress &&
                                gs->specialty != military::GeneralSpecialty::Artillery) {
                                score += 18;
                            }
                        }
                    }
                    AtkCandidate link;
                    link.army_id = a->id;
                    link.from_prov = a->location_province;
                    link.to_prov = np.id;
                    link.enemy = np.nation_id;
                    link.score = score;
                    link.est_def = est_def;
                    link.fort_lvl = fort_lvl;
                    all_links.push_back(link);
                    if (score > best_for_army.score) {
                        best_for_army = link;
                    }
                }
            }
            if (best_for_army.army_id != military::kInvalidMilitaryId) {
                candidates.push_back(best_for_army);
            }
        }

        std::sort(candidates.begin(), candidates.end(),
                  [](const AtkCandidate& l, const AtkCandidate& r) { return l.score > r.score; });
        std::sort(all_links.begin(), all_links.end(),
                  [](const AtkCandidate& l, const AtkCandidate& r) { return l.score > r.score; });

        // 3b. Sincronización de llegada múltiple sobre blancos fortificados o defendidos (>=2 orígenes distintos).
        for (std::size_t si = 0; si < all_links.size(); ++si) {
            if (orders_issued >= max_offense_orders) break;
            const AtkCandidate& seed = all_links[si];
            if (std::find(used_army_ids.begin(), used_army_ids.end(), seed.army_id) != used_army_ids.end()) continue;
            if (seed.est_def < 5 && seed.fort_lvl == 0) continue;

            std::vector<std::uint32_t> sync_ids;
            std::vector<std::uint16_t> sync_origins;
            for (std::size_t sj = si; sj < all_links.size() && sync_ids.size() < 3U; ++sj) {
                const AtkCandidate& c2 = all_links[sj];
                if (c2.to_prov != seed.to_prov) continue;
                if (std::find(used_army_ids.begin(), used_army_ids.end(), c2.army_id) != used_army_ids.end()) continue;
                if (std::find(sync_origins.begin(), sync_origins.end(), c2.from_prov) != sync_origins.end()) continue;
                const military::Army* a2 = ctx.mil->find_army(c2.army_id);
                if (a2 == nullptr || !a2->is_alive() || a2->state != military::OperationalState::Active) continue;
                const std::int32_t floor_o = compute_province_garrison_floor(
                    ctx, c2.from_prov, c2.to_prov, threats, total_land_units);
                const std::int32_t cur_u = count_friendly_units_in(c2.from_prov) - departed_from_prov[c2.from_prov];
                if (cur_u - a2->total_quantity() >= floor_o) {
                    sync_ids.push_back(c2.army_id);
                    sync_origins.push_back(c2.from_prov);
                }
            }
            if (sync_ids.size() >= 2U) {
                if (ctx.mil->synchronize_armies_arrival(sync_ids, seed.to_prov, false).is_ok()) {
                    for (std::size_t k = 0; k < sync_ids.size(); ++k) {
                        if (const military::Army* sa = ctx.mil->find_army(sync_ids[k])) {
                            departed_from_prov[sync_origins[k]] += sa->total_quantity();
                        }
                        used_army_ids.push_back(sync_ids[k]);
                    }
                    ++orders_issued;
                    char buf[160];
                    std::snprintf(buf, sizeof(buf),
                                  "%s sincroniza %u columnas para golpe simultáneo en %s.",
                                  ctx.nation_name(ctx.nation_id),
                                  static_cast<unsigned int>(sync_ids.size()),
                                  ctx.province_name(seed.to_prov));
                    decisions.record_direct(ctx.nation_id, ctx.now, "Militar", 90, 2,
                                            "Sincronización simultánea de asalto", buf);
                }
            }
        }

        // 3c. Ofensivas individuales respetando siempre el piso mínimo de guarnición / frontera secundaria.
        for (const AtkCandidate& cand : candidates) {
            if (orders_issued >= max_offense_orders) break;
            if (std::find(used_army_ids.begin(), used_army_ids.end(), cand.army_id) != used_army_ids.end()) continue;
            const military::Army* cur_army = ctx.mil->find_army(cand.army_id);
            if (cur_army == nullptr || !cur_army->is_alive() ||
                cur_army->state != military::OperationalState::Active) {
                continue;
            }
            const std::int32_t target_enemy_provs = (cand.enemy < kMaxAINations) ? enemy_prov_counts[cand.enemy] : 99;
            const bool finishing_holdout = (target_enemy_provs <= 3) || dominant_bloc;
            const std::int32_t raw_floor_here = compute_province_garrison_floor(
                ctx, cand.from_prov, cand.to_prov, threats, total_land_units);
            const std::int32_t floor_here = (finishing_holdout && raw_floor_here > 1 && cand.score >= 160)
                                                ? 1
                                                : raw_floor_here;
            const std::int32_t avail_here = count_friendly_units_in(cand.from_prov) - departed_from_prov[cand.from_prov];
            const std::int32_t cur_qty = cur_army->total_quantity();
            const std::int32_t other_remaining = avail_here - cur_qty;
            const std::int32_t leave_needed = std::max<std::int32_t>(0, floor_here - other_remaining);

            std::uint32_t move_army_id = cur_army->id;
            if (leave_needed > 0) {
                // Elegir el tipo más numeroso/económico para dejar como guarnición (no bloquear pilas blindadas/mixtas).
                military::UnitType leave_type = military::UnitType::Infantry;
                std::int32_t leave_type_qty = 0;
                for (const auto& eg : cur_army->units) {
                    if (eg.type == military::UnitType::Artillery || eg.type == military::UnitType::RailroadGun) continue;
                    if (eg.type == military::UnitType::Infantry && eg.quantity > leave_needed) {
                        leave_type = military::UnitType::Infantry;
                        leave_type_qty = eg.quantity;
                        break;
                    }
                    if (eg.quantity > leave_type_qty) {
                        leave_type = eg.type;
                        leave_type_qty = eg.quantity;
                    }
                }
                const std::int32_t spearhead_qty = leave_type_qty - leave_needed;
                if (spearhead_qty >= 2) {
                    std::uint32_t spearhead_id = military::kInvalidMilitaryId;
                    if (ctx.mil->split_army(cur_army->id, leave_type,
                                            spearhead_qty, spearhead_id).is_ok() &&
                        spearhead_id != military::kInvalidMilitaryId) {
                        move_army_id = spearhead_id;
                        used_army_ids.push_back(cur_army->id);
                    } else {
                        continue;
                    }
                } else if (finishing_holdout && cur_qty > 1) {
                    // Si la pila es mixta (ej. 5 AC + 2 Cab + 1 Inf) contra una bolsa final o con superioridad >= 2x,
                    // separar 1 sola unidad para guarnición y enviar toda la fuerza móvil de golpe.
                    military::UnitType guard_type = military::UnitType::Infantry;
                    std::int32_t guard_qty = 0;
                    for (const auto& eg : cur_army->units) {
                        if (eg.type == military::UnitType::Artillery || eg.type == military::UnitType::RailroadGun) continue;
                        if (eg.type == military::UnitType::Infantry && eg.quantity >= 1) {
                            guard_type = military::UnitType::Infantry;
                            guard_qty = eg.quantity;
                            break;
                        }
                        if (eg.quantity > guard_qty) {
                            guard_type = eg.type;
                            guard_qty = eg.quantity;
                        }
                    }
                    if (guard_qty >= 1 && cur_qty >= 3) {
                        std::uint32_t guard_id = military::kInvalidMilitaryId;
                        if (ctx.mil->split_army(cur_army->id, guard_type, 1, guard_id).is_ok() &&
                            guard_id != military::kInvalidMilitaryId) {
                            used_army_ids.push_back(guard_id);
                            move_army_id = cur_army->id;
                        } else if (cand.score >= 220) {
                            move_army_id = cur_army->id;
                        } else {
                            continue;
                        }
                    } else if (cand.score < 220) {
                        continue;
                    }
                } else if (cand.score < 260) {
                    continue;
                }
            }

            const military::Army* mover = ctx.mil->find_army(move_army_id);
            if (mover == nullptr) continue;
            const std::int32_t mover_qty = mover->total_quantity();
            const std::int32_t mover_power = army_power(*ctx.mil, *mover, true);
            const auto merr = ctx.mil->issue_move_order(move_army_id, cand.to_prov);
            if (merr.is_ok()) {
                ++orders_issued;
                departed_from_prov[cand.from_prov] += mover_qty;
                used_army_ids.push_back(move_army_id);
                planner.create_or_update_campaign(
                    CampaignKind::ProvinceOffensive, cand.enemy, cand.to_prov, cand.from_prov,
                    mover_power, clamp_i32(100 - cand.score / 3, 10, 75), false, ctx.now,
                    (cand.enemy == col_target) ? "Objetivo común de coalición" : "Superioridad local confirmada",
                    "Pérdida de ventaja o pacto de paz",
                    "Avance por eje terrestre contiguo con retención de guarnición");

                const auto dc = build_doctrine_ctx(ctx, econ_plan, threats, true);
                const auto adv = ctx.doctrine->evaluate_context(DoctrineCategory::Offense, dc);
                char buf[160];
                std::snprintf(buf, sizeof(buf),
                              "%s avanza desde %s hacia %s%s (punt. %d).",
                              ctx.nation_name(ctx.nation_id),
                              ctx.province_name(cand.from_prov),
                              ctx.province_name(cand.to_prov),
                              (cand.enemy == col_target) ? " [objetivo coalición]" : "",
                              cand.score);
                decisions.record_direct(ctx.nation_id, ctx.now, "Militar",
                                        cand.score + adv.total_modifier, 3,
                                        adv.primary_principle.empty() ? "Superioridad local y concentración" : adv.primary_principle.c_str(),
                                        buf);
            } else {
                ++out_errors;
            }
        }
    }

    // 4. Refuerzo activo de retaguardia, costas, fronteras neutrales/rivales y frentes de guerra.
    //    Permitir que una gran pila de reserva divida varios destacamentos proporcionales (~2-4 uds.) en un mismo ciclo.
    if (!reinf_targets.empty() && orders_issued < ctx.config->max_orders_per_military_eval) {
        std::vector<bool> reinf_covered(reinf_targets.size(), false);
        for (std::uint32_t aid : idle_land_ids) {
            if (orders_issued >= ctx.config->max_orders_per_military_eval) break;
            if (std::find(used_army_ids.begin(), used_army_ids.end(), aid) != used_army_ids.end()) continue;

            std::int32_t splits_from_this_army = 0;
            while (orders_issued < ctx.config->max_orders_per_military_eval && splits_from_this_army < 3) {
                const military::Army* a = ctx.mil->find_army(aid);
                if (a == nullptr || !a->is_alive() || a->state != military::OperationalState::Active) break;
                if (is_ranged_siege_only(*a)) break;

                const std::uint16_t src_prov = a->location_province;
                const bool src_at_war_bdr = province_touches_war_enemy(ctx, src_prov);
                if (src_prov == capital && threats.capital_in_danger && count_friendly_armies_in(capital) <= 1) {
                    break;
                }

                const std::int32_t src_floor = compute_province_garrison_floor(
                    ctx, src_prov, world::kNoProvince, threats, total_land_units);
                const std::int32_t src_avail = count_friendly_units_in(src_prov) - departed_from_prov[src_prov];
                const std::int32_t a_qty = a->total_quantity();
                const std::int32_t spare_total = src_avail - src_floor;
                if (spare_total <= 0) break;
                if (src_at_war_bdr && spare_total < 4) break;

                std::size_t chosen_ti = reinf_targets.size();
                std::vector<std::uint16_t> best_route;
                for (std::size_t ti = 0; ti < reinf_targets.size(); ++ti) {
                    if (reinf_covered[ti]) continue;
                    const ReinfTarget& cand_t = reinf_targets[ti];
                    if (cand_t.pid == src_prov) continue;
                    if (src_at_war_bdr && cand_t.is_war_front) continue;
                    std::vector<std::uint16_t> route;
                    float dist = 0.0f;
                    std::int64_t secs = 0;
                    if (ctx.mil->find_route(aid, cand_t.pid, route, dist, secs).is_ok() && route.size() > 1U) {
                        chosen_ti = ti;
                        best_route = std::move(route);
                        break;
                    }
                }
                if (chosen_ti >= reinf_targets.size()) break;

                const ReinfTarget& rtgt = reinf_targets[chosen_ti];
                std::uint32_t send_id = aid;
                const bool split_only_garrison_need = (!rtgt.is_war_front && a_qty >= rtgt.needed_units + 3);
                const bool need_split = (src_avail - a_qty < src_floor) || split_only_garrison_need || src_at_war_bdr;
                if (need_split) {
                    std::int32_t inf_q = 0;
                    for (const auto& ug : a->units) {
                        if (ug.type == military::UnitType::Infantry) inf_q += ug.quantity;
                    }
                    const std::int32_t desired_q = split_only_garrison_need
                        ? rtgt.needed_units
                        : std::min<std::int32_t>(spare_total, std::max<std::int32_t>(rtgt.needed_units, 2));
                    const std::int32_t take_q = std::min(std::min(spare_total, desired_q), inf_q - 1);
                    if (take_q < 1) break;
                    std::uint32_t det_id = military::kInvalidMilitaryId;
                    if (!ctx.mil->split_army(aid, military::UnitType::Infantry, take_q, det_id).is_ok() ||
                        det_id == military::kInvalidMilitaryId) {
                        break;
                    }
                    send_id = det_id;
                    if (src_avail - a_qty < src_floor) {
                        used_army_ids.push_back(aid);
                    }
                }

                const military::Army* send_army = ctx.mil->find_army(send_id);
                if (send_army == nullptr || !send_army->is_alive()) break;
                const std::int32_t send_qty = send_army->total_quantity();
                const bool urgent = rtgt.urgent_breach;
                const bool slow_siege = is_slow_siege_army(*send_army);
                const std::uint16_t dest = rtgt.pid;

                if (ctx.mil->issue_move_order(send_id, dest).is_ok()) {
                    departed_from_prov[src_prov] += send_qty;
                    used_army_ids.push_back(send_id);
                    reinf_covered[chosen_ti] = true;
                    if (urgent && !slow_siege && send_army->morale >= 65 && best_route.size() <= 4U) {
                        ctx.mil->set_forced_march(send_id, true);
                    }
                    ++orders_issued;
                    ++splits_from_this_army;
                    const auto dc = build_doctrine_ctx(ctx, econ_plan, threats, false);
                    const auto adv = ctx.doctrine->evaluate_context(DoctrineCategory::Defense, dc);
                    char buf[160];
                    std::snprintf(buf, sizeof(buf),
                                  "%s refuerza %s desde %s para cubrir retaguardia, costa o frente.",
                                  ctx.nation_name(ctx.nation_id),
                                  ctx.province_name(dest),
                                  ctx.province_name(src_prov));
                    decisions.record_direct(ctx.nation_id, ctx.now, "Militar",
                                            76 + adv.total_modifier, 2,
                                            adv.primary_principle.empty() ? "Defensa en profundidad de la capital" : adv.primary_principle.c_str(),
                                            buf);
                    if (!need_split || send_id == aid) {
                        break; // Toda la pila se movió.
                    }
                } else {
                    break;
                }
            }
        }
    }

    // 4b. Despliegue ofensivo interior -> frente / puerto de embarque:
    //     Evita que ejércitos libres en la retaguardia permanezcan ociosos cuando hay guerra activa
    //     (ej. Alemania con tropas libres frente a un puerto tomado, Rusia detrás de Prusia Oriental,
    //     España tras el sur de Portugal o fuerzas en Irlanda esperando embarcar hacia Gran Bretaña).
    if (threats.active_war_fronts > 0 && orders_issued < ctx.config->max_orders_per_military_eval + 2) {
        std::vector<std::uint16_t> war_front_provs;
        war_front_provs.reserve(16U);
        std::vector<std::uint16_t> enemy_provs_list;
        enemy_provs_list.reserve(32U);
        std::vector<std::uint16_t> own_ports_list;
        own_ports_list.reserve(16U);
        bool has_overseas_war_enemy = false;
        for (const world::Province& pr : ctx.world->provinces) {
            if (pr.nation_id == ctx.nation_id) {
                if (province_touches_war_enemy(ctx, pr.id)) {
                    war_front_provs.push_back(pr.id);
                }
                if (pr.is_coastal &&
                    ctx.mil->naval_graph().primary_port_for_province(pr.id) != military::kInvalidNavalNode) {
                    own_ports_list.push_back(pr.id);
                }
            } else if (pr.nation_id < ctx.world->nations.size() &&
                       ctx.diplo->is_at_war(ctx.nation_id, pr.nation_id)) {
                enemy_provs_list.push_back(pr.id);
                if (pr.is_coastal && ctx.diplo->relation(ctx.nation_id, pr.nation_id).shared_borders == 0U) {
                    has_overseas_war_enemy = true;
                }
            }
        }
        std::int32_t fwd_moves = 0;
        for (std::uint32_t aid : idle_land_ids) {
            if (fwd_moves >= 4 || orders_issued >= ctx.config->max_orders_per_military_eval + 2) break;
            if (std::find(used_army_ids.begin(), used_army_ids.end(), aid) != used_army_ids.end()) continue;
            const military::Army* a = ctx.mil->find_army(aid);
            if (a == nullptr || !a->is_alive() || a->state != military::OperationalState::Active) continue;
            if (is_ranged_siege_only(*a)) continue;
            const std::uint16_t src_prov = a->location_province;
            if (province_touches_war_enemy(ctx, src_prov)) continue;

            const std::int32_t src_floor = std::min<std::int32_t>(
                dominant_bloc ? 1 : 2,
                compute_province_garrison_floor(ctx, src_prov, world::kNoProvince, threats, total_land_units));
            const std::int32_t src_avail = count_friendly_units_in(src_prov) - departed_from_prov[src_prov];
            const std::int32_t spare = src_avail - src_floor;
            if (spare < 2) continue;

            // Pre-ordenar por distancia euclidiana y probar A* solo en los 3 destinos más cercanos (rendimiento 1.6 GHz).
            struct GoalCand {
                std::uint16_t pid;
                float dist;
            };
            std::vector<GoalCand> gcands;
            gcands.reserve(war_front_provs.size());
            for (std::uint16_t fp : war_front_provs) {
                gcands.push_back({fp, province_dist_px_local(*ctx.world, src_prov, fp)});
            }
            std::sort(gcands.begin(), gcands.end(), [](const GoalCand& lhs, const GoalCand& rhs) {
                return lhs.dist < rhs.dist;
            });
            std::uint16_t goal_pid = world::kNoProvince;
            const std::size_t glim = std::min<std::size_t>(gcands.size(), 3U);
            for (std::size_t gi = 0U; gi < glim; ++gi) {
                std::vector<std::uint16_t> route;
                float rd = 0.0f;
                std::int64_t rs = 0;
                if (ctx.mil->find_route(aid, gcands[gi].pid, route, rd, rs).is_ok() && !route.empty()) {
                    goal_pid = gcands[gi].pid;
                    break;
                }
            }
            if (goal_pid == world::kNoProvince && !enemy_provs_list.empty()) {
                // Marcha expedicionaria por tierra a través de aliados / derecho de paso
                // cuando ninguna provincia propia linda con el enemigo (ej. Weimar/Italia vs Grecia).
                gcands.clear();
                for (std::uint16_t ep : enemy_provs_list) {
                    gcands.push_back({ep, province_dist_px_local(*ctx.world, src_prov, ep)});
                }
                std::sort(gcands.begin(), gcands.end(), [](const GoalCand& lhs, const GoalCand& rhs) {
                    return lhs.dist < rhs.dist;
                });
                const std::size_t elim = std::min<std::size_t>(gcands.size(), 6U);
                for (std::size_t ei = 0U; ei < elim; ++ei) {
                    std::vector<std::uint16_t> route;
                    float rd = 0.0f;
                    std::int64_t rs = 0;
                    if (ctx.mil->find_route(aid, gcands[ei].pid, route, rd, rs).is_ok() && !route.empty()) {
                        goal_pid = gcands[ei].pid;
                        break;
                    }
                }
            }
            if (goal_pid == world::kNoProvince && has_overseas_war_enemy) {
                // Concentrar fuerzas en el puerto propio más cercano al enemigo marítimo (para reunir masa de asalto).
                const bool src_is_port = std::find(own_ports_list.begin(), own_ports_list.end(), src_prov) != own_ports_list.end();
                const std::int32_t src_units_now = count_friendly_units_in(src_prov);
                gcands.clear();
                for (std::uint16_t op : own_ports_list) {
                    if (op == src_prov) continue;
                    const std::int32_t op_units = count_friendly_units_in(op);
                    if (src_is_port && (src_units_now >= 6 || op_units < src_units_now ||
                                        (op_units == src_units_now && op > src_prov))) {
                        continue;
                    }
                    float min_enemy_d = 999999.0f;
                    for (std::uint16_t ep : enemy_provs_list) {
                        min_enemy_d = std::min(min_enemy_d, province_dist_px_local(*ctx.world, op, ep));
                    }
                    const float self_d = province_dist_px_local(*ctx.world, src_prov, op);
                    const float staging_bonus = (count_friendly_units_in(op) >= 2) ? -60.0f : 0.0f;
                    gcands.push_back({op, min_enemy_d + self_d * 0.25f + staging_bonus});
                }
                std::sort(gcands.begin(), gcands.end(), [](const GoalCand& lhs, const GoalCand& rhs) {
                    return lhs.dist < rhs.dist;
                });
                const std::size_t plim = std::min<std::size_t>(gcands.size(), 4U);
                for (std::size_t pi = 0U; pi < plim; ++pi) {
                    std::vector<std::uint16_t> route;
                    float rd = 0.0f;
                    std::int64_t rs = 0;
                    if (ctx.mil->find_route(aid, gcands[pi].pid, route, rd, rs).is_ok() && !route.empty()) {
                        goal_pid = gcands[pi].pid;
                        break;
                    }
                }
            }
            if (goal_pid == world::kNoProvince) continue;

            std::uint32_t move_id = aid;
            if (a->total_quantity() > spare) {
                military::UnitType stype = military::UnitType::Infantry;
                std::int32_t sqty = 0;
                for (const auto& ug : a->units) {
                    if (ug.type == military::UnitType::Artillery || ug.type == military::UnitType::RailroadGun) continue;
                    if (ug.type == military::UnitType::Infantry && ug.quantity > src_floor) {
                        stype = ug.type;
                        sqty = ug.quantity;
                        break;
                    }
                    if (ug.quantity > sqty) {
                        stype = ug.type;
                        sqty = ug.quantity;
                    }
                }
                const std::int32_t send_q = std::min(spare, sqty - 1);
                if (send_q < 2) continue;
                std::uint32_t det_id = military::kInvalidMilitaryId;
                if (!ctx.mil->split_army(aid, stype, send_q, det_id).is_ok() ||
                    det_id == military::kInvalidMilitaryId) {
                    continue;
                }
                move_id = det_id;
            }
            const military::Army* m = ctx.mil->find_army(move_id);
            if (m != nullptr && ctx.mil->issue_move_order(move_id, goal_pid).is_ok()) {
                departed_from_prov[src_prov] += m->total_quantity();
                used_army_ids.push_back(move_id);
                ++orders_issued;
                ++fwd_moves;
            }
        }
        (void)enemy_provs_list;
    }

    // 5. Intentar planificación anfibia si hay guerra activa y flota disponible.
    if (threats.active_war_fronts > 0) {
        logistics.plan_and_execute_amphibious(ctx, threats, planner, decisions, out_amph_planned);
        // 5b. Tránsito por mar cuando la ruta terrestre a un objetivo está
        //     bloqueada por una nación neutral (sin derecho de paso).
        logistics.plan_sea_transit(ctx, threats, planner, decisions, out_amph_planned);
    }
}

// ============================================================================
// DiplomaticAI
// ============================================================================

void DiplomaticAI::try_right_of_passage(
    const AIContext& ctx,
    const PersonalityWeights& weights,
    const EconomicPlan& econ_plan,
    const ThreatReport& threats,
    DecisionEngine& decisions,
    std::int32_t& out_actions) {
    if (ctx.world == nullptr || ctx.diplo == nullptr || ctx.mil == nullptr) return;
    (void)weights;
    (void)threats;
    const std::size_t n_count = std::min(ctx.world->nations.size(), kMaxAINations);
    if (econ_plan.in_crisis) return;  // Sin capacidad de projectar fuerza.

    // Capacidad mínima para pedir paso (no pedir con una fuerza trivial).
    const std::int32_t my_strength = threats.own_total_strength;
    if (my_strength < 10) return;

    const victory::Coalition* my_col =
        (ctx.victory != nullptr && ctx.victory->is_initialized())
            ? ctx.victory->nation_coalition(ctx.nation_id) : nullptr;

    // Colector de frentes donde quiero participar: primero mis guerras activas
    // sin frontera directa, luego guerras activas de mis aliados/coalición.
    std::vector<std::uint8_t> front_enemies;
    front_enemies.reserve(16U);
    for (std::size_t j = 0U; j < n_count; ++j) {
        const auto other = static_cast<std::uint8_t>(j);
        if (other != ctx.nation_id && ctx.diplo->is_at_war(ctx.nation_id, other)) {
            front_enemies.push_back(other);
        }
    }
    for (std::size_t j = 0U; j < n_count; ++j) {
        const auto other = static_cast<std::uint8_t>(j);
        if (other == ctx.nation_id) continue;
        const auto& rel = ctx.diplo->relation(ctx.nation_id, other);
        const bool same_col = (my_col != nullptr &&
                               std::find(my_col->members.begin(), my_col->members.end(),
                                         other) != my_col->members.end());
        const bool is_ally = (rel.state == DiplomaticState::Alliance) || same_col;
        if (!is_ally) continue;
        for (std::size_t k = 0U; k < n_count; ++k) {
            const auto enemy = static_cast<std::uint8_t>(k);
            if (enemy == ctx.nation_id || enemy == other) continue;
            if (ctx.diplo->is_at_war(other, enemy) &&
                std::find(front_enemies.begin(), front_enemies.end(), enemy) == front_enemies.end()) {
                front_enemies.push_back(enemy);
            }
        }
    }
    if (front_enemies.empty()) return;

    // Para cada frente, buscar la ruta terrestre segura más corta hacia el
    // enemigo y detectar el primer bloqueador neutral (incluyendo No Agresión).
    std::uint8_t best_blocker = world::kNoNation;
    std::uint8_t best_enemy = world::kNoNation;
    std::size_t best_route_len = 0U;
    std::vector<std::uint16_t> best_route;

    for (std::uint8_t enemy : front_enemies) {
        std::vector<std::uint16_t> route;
        if (!shortest_land_route_avoiding_enemies(
                *ctx.world, ctx.nation_id, enemy, ctx.nation_id, *ctx.diplo, route)) {
            continue;
        }
        for (std::uint16_t pid : route) {
            if (pid >= ctx.world->provinces.size()) continue;
            const std::uint8_t nid = ctx.world->provinces[pid].nation_id;
            if (nid == ctx.nation_id || nid == enemy) continue;
            if (ctx.diplo->is_at_war(ctx.nation_id, nid)) continue;
            if (ctx.diplo->can_transit(ctx.nation_id, nid)) {
                continue;  // Ya permite tránsito militar efectivo (Paso o Alianza).
            }
            if (ctx.diplo->is_vassal_of(ctx.nation_id, nid) ||
                ctx.diplo->is_vassal_of(nid, ctx.nation_id)) {
                continue;
            }
            const std::size_t route_len = route.size();
            if (best_blocker == world::kNoNation || route_len < best_route_len) {
                best_blocker = nid;
                best_enemy = enemy;
                best_route_len = route_len;
                best_route = route;
            }
            break;
        }
        if (best_blocker != world::kNoNation && best_route_len <= 12U) break;
    }

    if (best_blocker == world::kNoNation) return;

    // Ya tengo derecho de paso concedido: nada que pedir.
    if (ctx.diplo->can_transit(ctx.nation_id, best_blocker)) return;
    // En guerra con el bloqueador: no se pide paso, se ataca.
    if (ctx.diplo->is_at_war(ctx.nation_id, best_blocker)) return;
    // Cooldown y rechazos recientes.
    if (ctx.diplo->is_on_cooldown(ctx.nation_id, best_blocker, ctx.now)) return;
    if (recently_rejected_agreement(*ctx.diplo, ctx.nation_id, best_blocker,
                                    DiplomaticProposalKind::RightOfPassage,
                                    10 * simulation::kSecondsPerDay, ctx.now)) {
        return;  // Rechazado recientemente: la opción de fuerza se evalúa en la guerra.
    }
    // Ya hay una propuesta pendiente con ese bloqueador.
    bool pending_rop = false;
    for (const DiplomaticProposal& pr : ctx.diplo->pending_proposals_from(ctx.nation_id)) {
        if (pr.active && pr.to_nation == best_blocker) {
            pending_rop = true;
            break;
        }
    }
    if (pending_rop) return;

    char reason_buf[160];
    std::snprintf(reason_buf, sizeof(reason_buf),
                  "tránsito militar para reforzar el frente contra %s",
                  ctx.nation_name(best_enemy));
    if (!ctx.diplo->propose_agreement(
            ctx.nation_id, best_blocker, DiplomaticProposalKind::RightOfPassage,
            reason_buf)) {
        return;
    }
    ++out_actions;
    char buf[192];
    std::snprintf(buf, sizeof(buf),
                  "%s solicita derecho de paso a %s para alcanzar el frente contra %s "
                  "(ruta terrestre bloqueada).",
                  ctx.nation_name(ctx.nation_id),
                  ctx.nation_name(best_blocker),
                  ctx.nation_name(best_enemy));
    decisions.record_direct(ctx.nation_id, ctx.now, "Derecho de paso", 78, 2,
                            "Transito diplomático para reforzar frentes", buf);
}

void DiplomaticAI::execute(
    const AIContext& ctx,
    const PersonalityWeights& weights,
    const EconomicPlan& econ_plan,
    const ThreatReport& threats,
    DecisionEngine& decisions,
    std::int32_t& out_actions) {
    if (ctx.world == nullptr || ctx.diplo == nullptr || ctx.intel == nullptr || ctx.doctrine == nullptr) return;

    const std::size_t n_count = std::min(ctx.world->nations.size(), kMaxAINations);
    const NationIntelView* view = ctx.intel->nation_view(ctx.nation_id);

    std::array<std::int32_t, kMaxAINations> prov_counts = {};
    std::array<bool, kMaxAINations> nation_coastal = {};
    std::int32_t own_bld_count = 0;
    for (const world::Province& pr : ctx.world->provinces) {
        if (pr.nation_id < n_count) {
            ++prov_counts[pr.nation_id];
            if (pr.is_coastal) nation_coastal[pr.nation_id] = true;
            if (pr.nation_id == ctx.nation_id && ctx.pm != nullptr) {
                own_bld_count += ctx.pm->operational_building_count(pr.id);
            }
        }
    }
    const std::int32_t own_land_units = count_nation_land_units(ctx);
    std::int32_t own_naval_units = 0;
    if (ctx.mil != nullptr) {
        for (const military::Army& ar : ctx.mil->armies()) {
            if (ar.is_alive() && ar.owner_nation == ctx.nation_id &&
                ar.domain == military::UnitDomain::Naval) {
                own_naval_units += ar.total_quantity();
            }
        }
    }

    const std::size_t hist_cnt_all = ctx.diplo->agreement_history_count();
    const std::size_t hist_scan_all = std::min<std::size_t>(hist_cnt_all, 48U);
    auto recently_rejected_kind = [&](std::uint8_t to_nid, DiplomaticProposalKind kind,
                                      simulation::WorldTime window) noexcept -> bool {
        for (std::size_t hi = 0U; hi < hist_scan_all; ++hi) {
            const auto* rec = ctx.diplo->recent_agreement(hi);
            if (rec == nullptr) break;
            if (rec->kind == kind &&
                rec->outcome == AgreementOutcome::Rejected &&
                rec->from_nation == ctx.nation_id &&
                rec->to_nation == to_nid &&
                (ctx.now - rec->resolved_time) < window) {
                return true;
            }
        }
        return false;
    };

    auto is_nation_alive = [&](std::uint8_t nid) noexcept -> bool {
        return nid < n_count && prov_counts[nid] > 0;
    };
    auto prov_count_of = [&](std::uint8_t nid) noexcept -> std::int32_t {
        return (nid < n_count) ? prov_counts[nid] : 0;
    };
    auto est_str_of = [&](std::uint8_t nid) noexcept -> std::int32_t {
        if (view != nullptr && nid < kMaxAINations && view->nations[nid].estimated_total_strength > 0) {
            return view->nations[nid].estimated_total_strength;
        }
        return std::max(4, prov_count_of(nid) * 4);
    };
    std::int32_t alive_nations_cnt = 0;
    std::int32_t total_active_wars = 0;
    std::int32_t live_border_wars = 0;
    std::int32_t active_war_enemy_str = 0;
    for (std::size_t j = 0; j < n_count; ++j) {
        const auto other = static_cast<std::uint8_t>(j);
        if (!is_nation_alive(other)) continue;
        ++alive_nations_cnt;
        if (other != ctx.nation_id && ctx.diplo->is_at_war(ctx.nation_id, other)) {
            ++total_active_wars;
            active_war_enemy_str += est_str_of(other);
            if (ctx.diplo->relation(ctx.nation_id, other).shared_borders > 0U) {
                ++live_border_wars;
            }
        }
    }
    auto holds_needed_or_double_res = [&](std::uint8_t nid) noexcept -> bool {
        if (ctx.econ == nullptr) return false;
        for (const world::Province& pr : ctx.world->provinces) {
            if (pr.nation_id != nid) continue;
            if (const auto* pe = ctx.econ->province_economy(pr.id)) {
                if (pe->has_secondary_resource) return true;
                if ((econ_plan.deficit_oil || econ_plan.deficit_coal || econ_plan.deficit_gas ||
                     econ_plan.deficit_iron || econ_plan.deficit_food) &&
                    pe->primary_resource == econ_plan.scarce_resource) {
                    return true;
                }
            }
        }
        return false;
    };
    const std::int32_t my_provs_dip = prov_count_of(ctx.nation_id);
    const bool imperial_mindset = (weights.expansion >= 105 || weights.military >= 110 || weights.opportunism >= 115);
    auto is_weak_border_prey = [&](std::uint8_t other) noexcept -> bool {
        const auto& r = ctx.diplo->relation(ctx.nation_id, other);
        if (r.shared_borders == 0U || my_provs_dip < 4) return false;
        const std::int32_t op = prov_count_of(other);
        const std::int32_t ostr = est_str_of(other);
        return (op * 3 < my_provs_dip) || (threats.own_total_strength >= 24 && ostr * 3 < threats.own_total_strength);
    };
    auto is_regional_partner = [&](std::uint8_t other) noexcept -> bool {
        // Aliado regional complementario: comparte enemigo/rival o aporta frente distinto sin ser presa pequeña vecina.
        if (ctx.diplo->share_common_enemy(ctx.nation_id, other)) return true;
        const auto& r = ctx.diplo->relation(ctx.nation_id, other);
        const std::int32_t op = prov_count_of(other);
        if (r.shared_borders == 0U && op >= 3) return true; // Estilo Alemania + Noruega / Etiopía
        return (op * 2 >= my_provs_dip); // Paridad de fuerza entre potencias
    };

    // 1. Responder propuestas entrantes evaluando términos explícitos, paridad y doctrina veterana.
    const auto incoming = ctx.diplo->pending_proposals_for(ctx.nation_id);
    for (const DiplomaticProposal& pr : incoming) {
        const auto& rel = ctx.diplo->relation(ctx.nation_id, pr.from_nation);
        const std::int32_t other_pop = ctx.diplo->global_popularity(pr.from_nation);
        const bool common_enemy = ctx.diplo->share_common_enemy(ctx.nation_id, pr.from_nation);

        if (pr.kind == DiplomaticProposalKind::CallToArms) {
            const std::uint8_t enemy = pr.call_target_nation;
            const auto& my_meta_cta = ctx.diplo->political_meta(ctx.nation_id);
            const bool valid_call = (enemy < n_count) &&
                                    is_nation_alive(enemy) &&
                                    ctx.diplo->is_at_war(pr.from_nation, enemy) &&
                                    !ctx.diplo->is_at_war(ctx.nation_id, enemy) &&
                                    !ctx.diplo->is_at_war(ctx.nation_id, pr.from_nation) &&
                                    !ctx.diplo->is_vassal_of(ctx.nation_id, enemy) &&
                                    !(my_meta_cta.restricted_offensive_war && !pr.call_is_defensive &&
                                      my_meta_cta.suzerain_nation != pr.from_nation);
            if (!valid_call) {
                ctx.diplo->reject_proposal(pr.proposal_id, "llamada a las armas inválida");
                ++out_actions;
                continue;
            }
            const auto& rel_enemy = ctx.diplo->relation(ctx.nation_id, enemy);
            const victory::Coalition* cta_my_col = (ctx.victory != nullptr && ctx.victory->is_initialized())
                ? ctx.victory->nation_coalition(ctx.nation_id) : nullptr;
            const victory::Coalition* cta_from_col = (ctx.victory != nullptr && ctx.victory->is_initialized())
                ? ctx.victory->nation_coalition(pr.from_nation) : nullptr;
            const bool same_coalition_cta = (cta_my_col != nullptr && cta_my_col == cta_from_col);
            const bool allied_req = (rel.state == DiplomaticState::Alliance);
            const bool enemy_allied = ctx.diplo->are_allied(ctx.nation_id, enemy);
            const bool is_vassal_req = ctx.diplo->is_vassal_of(ctx.nation_id, pr.from_nation);
            const bool cta_endgame_sweep = (alive_nations_cnt <= 8);
            const std::int32_t max_wars_cta = cta_endgame_sweep ? 4 : (same_coalition_cta && pr.call_is_defensive ? 2 : 1);

            const bool theater_reach = (rel_enemy.shared_borders > 0U) ||
                                       (nation_coastal[ctx.nation_id] && nation_coastal[enemy]);
            const std::uint32_t enemy_war_cnt_cta = ctx.diplo->count_active_wars(enemy);

            // Evaluación estratégica a largo plazo:
            // 1) Balance total de bloques (nuestra coalición/alianza vs agresor + sus aliados/coalición).
            std::int32_t our_bloc_str = est_str_of(ctx.nation_id);
            if (same_coalition_cta && cta_my_col != nullptr) {
                our_bloc_str = 0;
                for (std::uint8_t m : cta_my_col->members) {
                    if (is_nation_alive(m) && !ctx.diplo->is_at_war(m, pr.from_nation)) {
                        our_bloc_str += est_str_of(m);
                    }
                }
            } else {
                our_bloc_str += est_str_of(pr.from_nation);
            }
            const victory::Coalition* enemy_col = (ctx.victory != nullptr && ctx.victory->is_initialized())
                ? ctx.victory->nation_coalition(enemy) : nullptr;
            std::int32_t enemy_bloc_str = est_str_of(enemy);
            if (enemy_col != nullptr) {
                enemy_bloc_str = 0;
                for (std::uint8_t m : enemy_col->members) {
                    if (is_nation_alive(m)) enemy_bloc_str += est_str_of(m);
                }
            } else {
                for (std::size_t ei = 0; ei < n_count; ++ei) {
                    const auto ea = static_cast<std::uint8_t>(ei);
                    if (ea != enemy && is_nation_alive(ea) && ctx.diplo->is_at_war(pr.from_nation, ea)) {
                        enemy_bloc_str += est_str_of(ea);
                    }
                }
            }
            const std::int32_t my_str_cta = std::max(1, est_str_of(ctx.nation_id));
            const std::int32_t req_str_cta = std::max(1, est_str_of(pr.from_nation));
            const std::int32_t en_str_cta = std::max(1, est_str_of(enemy));
            const std::int32_t bloc_ratio_pct = (our_bloc_str * 100) / std::max(1, enemy_bloc_str);

            // 2) Riesgo de dominó / amenaza futura si cae nuestro aliado o socio de coalición.
            const bool req_is_shield = (req_str_cta * 100 >= my_str_cta * 80) ||
                                       (same_coalition_cta && cta_my_col != nullptr &&
                                        cta_my_col->leader_nation == pr.from_nation);
            const bool enemy_dangerous = (en_str_cta * 100 >= my_str_cta * 75) ||
                                         (ctx.diplo->global_popularity(enemy) < 50) ||
                                         (rel_enemy.shared_borders > 0U);
            const bool high_domino_risk = pr.call_is_defensive && (req_is_shield || enemy_dangerous);

            bool hard_reject_cta = enemy_allied;
            if (!is_vassal_req) {
                if (!pr.call_is_defensive && !same_coalition_cta && ctx.now < 9 * simulation::kSecondsPerDay) {
                    hard_reject_cta = true;
                }
                if (!cta_endgame_sweep) {
                    if (!same_coalition_cta && !allied_req) {
                        hard_reject_cta = true;
                    }
                    // Solo rechazar de plano guerras ajenas sin vínculo de coalición.
                    if (!same_coalition_cta && total_active_wars >= max_wars_cta) {
                        hard_reject_cta = true;
                    }
                    if (!same_coalition_cta && !theater_reach) {
                        hard_reject_cta = true;
                    }
                    if (!same_coalition_cta &&
                        (enemy_war_cnt_cta >= 3U ||
                         (enemy_war_cnt_cta >= 2U &&
                          (!pr.call_is_defensive || rel_enemy.shared_borders == 0U || total_active_wars > 0)))) {
                        hard_reject_cta = true;
                    }
                    // Defensa de coalición: solo rechazar automáticamente si es literalmente suicida.
                    if (same_coalition_cta && pr.call_is_defensive) {
                        if (econ_plan.fiscal_state == FiscalState::Insolvent && threats.capital_in_danger) {
                            hard_reject_cta = true;
                        }
                        if (total_active_wars >= 3) {
                            hard_reject_cta = true;
                        }
                    } else if (!pr.call_is_defensive) {
                        if (econ_plan.in_crisis || threats.capital_in_danger) {
                            hard_reject_cta = true;
                        }
                        if (!same_coalition_cta && (my_provs_dip <= 5 || weights.expansion < 80) &&
                            rel_enemy.shared_borders == 0U) {
                            hard_reject_cta = true;
                        }
                    }
                }
            }

            std::int32_t cta_score = rel.opinion / 4 + (rel.trust - 50) / 3;
            cta_score += pr.call_is_defensive ? 24 : 4;
            if (same_coalition_cta) {
                // Coste a largo plazo de traicionar a la coalición (perder escudo, reputación y bloqueo mutuo).
                cta_score += pr.call_is_defensive ? 30 : 14;
            }
            if (allied_req) cta_score += 14;
            if (enemy_allied) cta_score -= 120;

            // Balance de fuerzas del bloque a largo plazo.
            if (bloc_ratio_pct >= 135) cta_score += 24;
            else if (bloc_ratio_pct >= 95) cta_score += 12;
            else if (bloc_ratio_pct >= 70) cta_score -= 6;
            else if (bloc_ratio_pct >= 50) cta_score -= 22;
            else cta_score -= 36;

            // Valor del aliado como escudo / efecto dominó futuro.
            if (high_domino_risk) cta_score += (req_is_shield && enemy_dangerous) ? 24 : 14;

            // Rivalidad / afinidad previa con el enemigo.
            if (rel_enemy.opinion >= 25) cta_score -= 32;
            else if (rel_enemy.opinion <= -15) cta_score += 16;

            // Proyección geográfica (no impide a miembros navales/distantes honrar su coalición).
            if (rel_enemy.shared_borders > 0U) cta_score += 16;
            else if (theater_reach) cta_score += 6;
            else if (!pr.call_is_defensive) cta_score -= 28;
            else cta_score -= 6;

            // Sostenibilidad económica y de múltiples frentes.
            if (econ_plan.fiscal_state == FiscalState::Insolvent) cta_score -= 48;
            else if (econ_plan.in_crisis) cta_score -= 22;
            if (threats.capital_in_danger) cta_score -= 26;
            if (total_active_wars > 0) {
                cta_score -= static_cast<std::int32_t>(total_active_wars) *
                             (same_coalition_cta && pr.call_is_defensive ? 18 : 42);
            }

            if (weights.diplomacy >= 110) cta_score += 12;
            if (weights.opportunism >= 120 && pr.call_is_defensive &&
                (!same_coalition_cta || bloc_ratio_pct < 75)) {
                cta_score -= 16;
            }
            if (is_vassal_req) cta_score += 65;

            const std::int32_t cta_threshold = pr.call_is_defensive ? (same_coalition_cta ? 14 : 20) : 28;
            const bool accept_cta = !hard_reject_cta && (cta_score >= cta_threshold);
            if (accept_cta) {
                ctx.diplo->accept_proposal(pr.proposal_id,
                                           pr.call_is_defensive ? "defensa mutua de coalición" : "campaña conjunta");
            } else {
                ctx.diplo->reject_proposal(pr.proposal_id, "prioridades estratégicas propias");
            }
            ++out_actions;
            char buf[200];
            std::snprintf(buf, sizeof(buf),
                          "%s %s llamada de %s vs %s (punt. %d | bloque %d%% | %s%s).",
                          ctx.nation_name(ctx.nation_id),
                          accept_cta ? "acepta" : "rechaza",
                          ctx.nation_name(pr.from_nation),
                          ctx.nation_name(enemy),
                          cta_score,
                          bloc_ratio_pct,
                          same_coalition_cta ? "coalición" : "aliado",
                          high_domino_risk ? ", riesgo dominó" : "");
            decisions.record_direct(ctx.nation_id, ctx.now, "Diplomacia", cta_score, 3,
                                    pr.call_is_defensive ? "Evaluación estratégica de llamada defensiva"
                                                         : "Evaluación estratégica de llamada ofensiva", buf);
            continue;
        }

        const bool forms_alliance = (pr.kind == DiplomaticProposalKind::Alliance) ||
                                    (pr.kind == DiplomaticProposalKind::BilateralOffer &&
                                     pr.has_explicit_terms && pr.terms.has_state_change &&
                                     pr.terms.new_state == DiplomaticState::Alliance);
        if (forms_alliance) {
            const victory::Coalition* pr_my_col = (ctx.victory != nullptr && ctx.victory->is_initialized())
                ? ctx.victory->nation_coalition(ctx.nation_id) : nullptr;
            const victory::Coalition* pr_from_col = (ctx.victory != nullptr && ctx.victory->is_initialized())
                ? ctx.victory->nation_coalition(pr.from_nation) : nullptr;
            const bool conflict_col = ((pr_my_col != nullptr) != (pr_from_col != nullptr)) ||
                                      (pr_my_col != nullptr && pr_my_col != pr_from_col);
            const bool too_many_allies = (pr_my_col == nullptr && ctx.diplo->count_allies(ctx.nation_id) >= 2U);
            if (conflict_col || too_many_allies) {
                ctx.diplo->reject_proposal(pr.proposal_id,
                                           conflict_col ? "incompatible con bloque de coalición" : "límite de aliados alcanzado");
                ++out_actions;
                continue;
            }
        }

        std::int32_t score = (weights.diplomacy - 100) / 2 + rel.opinion / 2 + (rel.trust - 50) / 2;
        if (common_enemy) score += 25;
        if (other_pop < 25) score -= 25;
        if (threats.two_front_risk) score += 30;
        if (pr.kind == DiplomaticProposalKind::Peace && econ_plan.in_crisis) score += 35;

        const bool friendly_pact = (pr.kind == DiplomaticProposalKind::Alliance ||
                                    pr.kind == DiplomaticProposalKind::NonAggression);
        const bool is_rop_prop = (pr.kind == DiplomaticProposalKind::RightOfPassage);
        if (is_rop_prop) {
            if (rel.state == DiplomaticState::NonAggression) score += 12;
            if (rel.opinion >= 0 && rel.trust >= 45) score += 6;
            // Rechazar paso si el solicitante combate contra alguno de nuestros aliados.
            for (std::size_t ai_idx = 0U; ai_idx < n_count; ++ai_idx) {
                const auto ally_n = static_cast<std::uint8_t>(ai_idx);
                if (ally_n == ctx.nation_id || ally_n == pr.from_nation) continue;
                if (ctx.diplo->are_allied(ctx.nation_id, ally_n) &&
                    ctx.diplo->is_at_war(pr.from_nation, ally_n)) {
                    score -= 60;
                    break;
                }
            }
        }
        // Doctrina veterana: una potencia imperial no mete a un vecino diminuto (ej. Bélgica/Luxemburgo)
        // en su alianza si es expansión natural o posee recursos necesarios.
        if (friendly_pact && is_weak_border_prey(pr.from_nation)) {
            if (imperial_mindset) score -= 45;
            if (holds_needed_or_double_res(pr.from_nation)) score -= 40;
        } else if (friendly_pact && is_regional_partner(pr.from_nation)) {
            score += 18;
        }

        bool terms_valid = true;
        if (pr.has_explicit_terms) {
            terms_valid = ctx.diplo->validate_offer_terms(pr.from_nation, pr.to_nation, pr.terms);
            std::int64_t net_value = 0;
            for (std::size_t ri = 0; ri < economy::kResourceCount; ++ri) {
                const std::int64_t unit_w = (ri == static_cast<std::size_t>(economy::ResourceId::Money)) ? 1 : 2;
                net_value += (pr.terms.give_resources[ri] - pr.terms.receive_resources[ri]) * unit_w;
            }
            // Las provincias tienen alto valor estratégico: la IA no regala territorio sin compensación clara.
            net_value += static_cast<std::int64_t>(pr.terms.give_provinces.size()) * 900;
            net_value -= static_cast<std::int64_t>(pr.terms.receive_provinces.size()) * 1100;
            if (pr.terms.grant_rop_from_to) net_value += 120;
            if (pr.terms.grant_rop_to_from) net_value -= 90;
            if (pr.terms.grant_vision_from_to) net_value += 100;
            if (pr.terms.grant_vision_to_from) net_value -= 80;
            if (pr.terms.grant_intel_from_to) net_value += 120;
            if (pr.terms.grant_intel_to_from) net_value -= 100;
            if (pr.terms.lift_embargo_from_to) net_value += 150;
            if (pr.terms.lift_embargo_to_from) net_value -= 60;
            const std::int64_t clamped_mod = std::max<std::int64_t>(-120, std::min<std::int64_t>(120, net_value / 20));
            score += static_cast<std::int32_t>(clamped_mod);
            if (!pr.terms.receive_provinces.empty() && net_value < -150) {
                score -= 60;
            }
            if (ctx.diplo->is_vassal_of(ctx.nation_id, pr.from_nation) && terms_valid) {
                score += 80;
            }
        }

        const std::int32_t accept_threshold =
            ((friendly_pact || is_rop_prop) && (common_enemy || threats.total_threat_score >= 25))
                ? 0
                : ((friendly_pact || is_rop_prop) ? 4 : 10);
        const bool accept = terms_valid && (score >= accept_threshold);
        if (accept) {
            ctx.diplo->accept_proposal(pr.proposal_id, common_enemy ? "enemigo común" : "interés estratégico");
        } else {
            ctx.diplo->reject_proposal(pr.proposal_id, terms_valid ? "condiciones desfavorables" : "términos inválidos");
        }
        ++out_actions;

        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "%s %s %s #%u de %s (punt. %d, conf. %d%%).",
                      ctx.nation_name(ctx.nation_id),
                      accept ? "acepta" : "rechaza",
                      proposal_kind_es(pr.kind),
                      pr.proposal_id,
                      ctx.nation_name(pr.from_nation),
                      score, rel.trust);
        decisions.record_direct(ctx.nation_id, ctx.now, "Diplomacia", score, 2,
                                common_enemy ? "Alianzas ante amenaza común" : "Evaluación bilateral", buf);
    }

    if (out_actions >= ctx.config->max_diplomatic_actions_per_eval) return;

    // 2. Proponer paz solo si estamos perdiendo gravemente contra enemigos ACTIVOS o en insolvencia.
    const bool clearly_losing = (active_war_enemy_str > 0 &&
                                 threats.own_total_strength * 100 < active_war_enemy_str * 65);
    if (live_border_wars > 0 &&
        (econ_plan.fiscal_state == FiscalState::Insolvent || (clearly_losing && live_border_wars >= 2))) {
        for (std::size_t j = 0; j < n_count; ++j) {
            if (j == ctx.nation_id) continue;
            const auto other = static_cast<std::uint8_t>(j);
            if (!is_nation_alive(other)) continue;
            if (ctx.diplo->is_on_cooldown(ctx.nation_id, other, ctx.now)) continue;
            if (recently_rejected_kind(other, DiplomaticProposalKind::Peace, 3 * simulation::kSecondsPerDay)) continue;
            if (ctx.diplo->is_at_war(ctx.nation_id, other)) {
                ctx.diplo->propose_agreement(ctx.nation_id, other, DiplomaticProposalKind::Peace,
                                             "evitar colapso prolongado");
                ++out_actions;
                char buf[160];
                std::snprintf(buf, sizeof(buf),
                              "%s propone tratado de paz a %s para aliviar presión crítica.",
                              ctx.nation_name(ctx.nation_id), ctx.nation_name(other));
                decisions.record_direct(ctx.nation_id, ctx.now, "Diplomacia", 82, 2,
                                        "Evitar colapso en múltiples frentes", buf);
                break;
            }
        }
    }

    // 2b. Gestión autónoma de Coaliciones (responder invitaciones, crear bloques e invitar aliados).
    if (ctx.victory != nullptr && ctx.victory->is_initialized() && !ctx.victory->has_ended()) {
        const auto& my_meta = ctx.diplo->political_meta(ctx.nation_id);
        const bool is_subordinate = (my_meta.suzerain_nation != world::kNoNation);

        // Responder invitaciones pendientes de coalición.
        const auto invs = ctx.victory->pending_invitations_for(ctx.nation_id);
        for (const auto& inv : invs) {
            const auto& rel = ctx.diplo->relation(ctx.nation_id, inv.inviter_nation);
            const auto* col = ctx.victory->find_coalition(inv.coalition_id);
            bool rival_in_col = false;
            bool war_in_col = false;
            if (col != nullptr) {
                for (std::uint8_t m : col->members) {
                    if (ctx.diplo->is_at_war(ctx.nation_id, m)) war_in_col = true;
                    if (ctx.diplo->relation(ctx.nation_id, m).opinion < -25) rival_in_col = true;
                }
            }
            const bool common = ctx.diplo->share_common_enemy(ctx.nation_id, inv.inviter_nation);
            const bool weak_inviter_prey = is_weak_border_prey(inv.inviter_nation) &&
                                           (imperial_mindset || holds_needed_or_double_res(inv.inviter_nation));
            const bool natural_bond = common || (rel.opinion >= 5) ||
                                      (rel.state == DiplomaticState::Alliance) ||
                                      (rel.state == DiplomaticState::NonAggression);
            const bool accept_col = !is_subordinate && !war_in_col && !rival_in_col && !weak_inviter_prey &&
                                    (natural_bond || (threats.total_threat_score >= 30 && rel.opinion >= -5));
            if (accept_col) {
                if (ctx.victory->accept_invitation(inv.invitation_id, ctx.nation_id).is_ok()) {
                    ++out_actions;
                    char buf[160];
                    std::snprintf(buf, sizeof(buf),
                                  "%s se une a la coalición %s liderada por %s.",
                                  ctx.nation_name(ctx.nation_id),
                                  (col != nullptr) ? col->name : "regional",
                                  ctx.nation_name(inv.inviter_nation));
                    decisions.record_direct(ctx.nation_id, ctx.now, "Coalición", 82, 2,
                                            "Equilibrio de poder y bloques", buf);
                    break;
                }
            } else {
                ctx.victory->reject_invitation(inv.invitation_id, ctx.nation_id);
            }
        }

        const auto* my_col = ctx.victory->nation_coalition(ctx.nation_id);
        const std::size_t active_col_cnt = ctx.victory->active_coalitions().size();
        const std::int32_t my_provs = ctx.own_province_count();
        if (my_col == nullptr && !is_subordinate && active_col_cnt < 4U &&
            out_actions < ctx.config->max_diplomatic_actions_per_eval) {
            // Solo potencias regionales (>= 5 provincias) o con aliados fundan grandes bloques.
            const bool can_lead_bloc = (my_provs >= 5) || (ctx.diplo->count_allies(ctx.nation_id) > 0U && my_provs >= 3);
            bool has_bitter_rival = false;
            for (std::size_t j = 0; j < n_count; ++j) {
                if (j == ctx.nation_id) continue;
                if (ctx.diplo->relation(ctx.nation_id, static_cast<std::uint8_t>(j)).opinion <= -20) {
                    has_bitter_rival = true;
                    break;
                }
            }
            const char* cname = pick_coalition_name_for_nation(ctx.nation_name(ctx.nation_id));
            bool friendly_col_open = false;
            bool cname_taken = false;
            for (const auto* acol : ctx.victory->active_coalitions()) {
                if (acol == nullptr) continue;
                if (cname != nullptr && std::strcmp(acol->name, cname) == 0) {
                    cname_taken = true;
                }
                if (acol->members.size() < ctx.victory->config().max_coalition_members &&
                    !ctx.diplo->is_at_war(ctx.nation_id, acol->leader_nation)) {
                    const auto& lrel = ctx.diplo->relation(ctx.nation_id, acol->leader_nation);
                    if (lrel.opinion >= 20 || lrel.state == DiplomaticState::Alliance ||
                        (cname != nullptr && std::strcmp(acol->name, cname) == 0 && lrel.opinion >= 0)) {
                        friendly_col_open = true;
                    }
                }
            }
            const bool want_bloc = can_lead_bloc && !friendly_col_open &&
                                   ((ctx.diplo->count_allies(ctx.nation_id) > 0U &&
                                     ctx.now >= 3 * simulation::kSecondsPerDay) ||
                                    (ctx.now >= 5 * simulation::kSecondsPerDay && has_bitter_rival && my_provs >= 6) ||
                                    (ctx.now >= 6 * simulation::kSecondsPerDay && my_provs >= 7));
            if (want_bloc) {
                std::uint32_t new_cid = 0U;
                if (ctx.victory->create_coalition(ctx.nation_id, cname_taken ? nullptr : cname, &new_cid).is_ok()) {
                    my_col = ctx.victory->find_coalition(new_cid);
                    ++out_actions;
                    char buf[160];
                    std::snprintf(buf, sizeof(buf),
                                  "%s funda la coalición %s para contrarrestar bloques rivales.",
                                  ctx.nation_name(ctx.nation_id),
                                  (my_col != nullptr) ? my_col->name : "estratégica");
                    decisions.record_direct(ctx.nation_id, ctx.now, "Coalición", 80, 2,
                                            "Equilibrio de poder y bloques", buf);
                }
            }
        }

        // Si somos líderes de una coalición con espacio libre, invitar a naciones compatibles.
        if (my_col != nullptr && my_col->leader_nation == ctx.nation_id &&
            my_col->members.size() < ctx.victory->config().max_coalition_members &&
            out_actions < ctx.config->max_diplomatic_actions_per_eval) {
            std::uint8_t best_inv = world::kNoNation;
            std::int32_t best_sc = -999;
            for (std::size_t j = 0; j < n_count; ++j) {
                if (j == ctx.nation_id) continue;
                const auto other = static_cast<std::uint8_t>(j);
                if (ctx.victory->nation_coalition(other) != nullptr) continue;
                if (ctx.diplo->political_meta(other).suzerain_nation != world::kNoNation) continue;
                if (ctx.diplo->is_at_war(ctx.nation_id, other)) continue;
                bool war_member = false;
                for (std::uint8_t m : my_col->members) {
                    if (ctx.diplo->is_at_war(m, other)) { war_member = true; break; }
                }
                if (war_member) continue;
                const auto& rel = ctx.diplo->relation(ctx.nation_id, other);
                const bool common = ctx.diplo->share_common_enemy(ctx.nation_id, other);
                if (!common && rel.opinion < 10 &&
                    rel.state != DiplomaticState::Alliance &&
                    rel.state != DiplomaticState::NonAggression) {
                    continue;
                }
                // No invitar a microestados vecinos débiles que queremos conquistar o que tienen recursos necesarios.
                if (is_weak_border_prey(other) && (imperial_mindset || holds_needed_or_double_res(other))) {
                    continue;
                }
                const std::int32_t o_provs = prov_count_of(other);
                if (ctx.now < 12 * simulation::kSecondsPerDay && o_provs <= 3 && !common &&
                    rel.state != DiplomaticState::Alliance) {
                    continue;
                }
                const bool equal_or_strong = (o_provs * 2 >= my_provs_dip);
                const bool regional_theater = (rel.shared_borders == 0U && o_provs >= 3);
                std::int32_t sc = rel.opinion + rel.trust / 2 + (common ? 55 : 0) +
                                  (equal_or_strong ? 45 : 0) +
                                  (regional_theater ? 35 : 0) +
                                  (rel.state == DiplomaticState::Alliance ? 55 : 0) +
                                  (rel.state == DiplomaticState::NonAggression ? 30 : 0);
                if (sc > best_sc) {
                    best_sc = sc;
                    best_inv = other;
                }
            }
            if (best_inv != world::kNoNation) {
                if (ctx.victory->invite_to_coalition(my_col->coalition_id, ctx.nation_id, best_inv).is_ok()) {
                    ++out_actions;
                    char buf[160];
                    std::snprintf(buf, sizeof(buf),
                                  "%s invita a %s a la coalición %s.",
                                  ctx.nation_name(ctx.nation_id), ctx.nation_name(best_inv), my_col->name);
                    decisions.record_direct(ctx.nation_id, ctx.now, "Coalición", 76, 2,
                                            "Equilibrio de poder y bloques", buf);
                }
            }
        }

        // Coordinar objetivo común contra enemigo o rival fronterizo de cualquier miembro del bloque.
        if (my_col != nullptr && my_col->leader_nation == ctx.nation_id && my_col->members.size() >= 2U &&
            ctx.now >= 8 * simulation::kSecondsPerDay) {
            std::uint8_t coord_target = world::kNoNation;
            std::int32_t best_tgt_score = -999999;
            for (std::size_t j = 0; j < n_count; ++j) {
                if (j == ctx.nation_id) continue;
                const auto other = static_cast<std::uint8_t>(j);
                bool in_my_col = false;
                for (std::uint8_t m : my_col->members) {
                    if (m == other) { in_my_col = true; break; }
                }
                if (in_my_col) continue;
                if (!is_nation_alive(other)) continue;
                bool any_war = false;
                bool any_border = false;
                std::int32_t worst_op = 100;
                for (std::uint8_t m : my_col->members) {
                    const auto& rm = ctx.diplo->relation(m, other);
                    if (rm.state == DiplomaticState::War) any_war = true;
                    if (rm.shared_borders > 0U) any_border = true;
                    if (rm.opinion < worst_op) worst_op = rm.opinion;
                }
                if (!any_war && worst_op > -15) continue;
                if (!any_war && alive_nations_cnt > 8 && ctx.diplo->count_active_wars(other) >= 2U) continue;
                const std::int32_t sc = (any_war ? 500 : 0) + (any_border ? 120 : 0) - worst_op * 3;
                if (sc > best_tgt_score) {
                    best_tgt_score = sc;
                    coord_target = other;
                }
            }
            if (coord_target != world::kNoNation) {
                const std::uint16_t tgt_cap = ctx.capital_province(coord_target);
                if (my_col->coordinated_target_nation != coord_target ||
                    my_col->coordinated_target_province != tgt_cap) {
                    ctx.victory->set_coordinated_target(my_col->coalition_id, ctx.nation_id, coord_target,
                                                        tgt_cap, true, true);
                }
            }
        }
    }

    // 2c. Oportunidades de traición / equilibrio de poder (coaliciones y pactos bilaterales).
    // Se exige antigüedad mínima en coalición (>=10 días) y ventaja clara para que las alianzas
    // se consoliden primero y las traiciones sean golpes estratégicos selectivos, no ruido constante.
    const bool backstab_personality = (weights.opportunism >= 120 || weights.expansion >= 128);
    const std::int32_t my_prov_cnt_bt = my_provs_dip;
    const std::int32_t max_wars_bt = (my_prov_cnt_bt >= 16) ? 4 : ((my_prov_cnt_bt >= 6) ? 2 : 1);
    if (ctx.now >= 20 * simulation::kSecondsPerDay &&
        econ_plan.fiscal_state != FiscalState::Insolvent &&
        live_border_wars < max_wars_bt &&
        out_actions < ctx.config->max_diplomatic_actions_per_eval) {
        // A) Coalición: salir si un socio creció >= 3x (equilibrio de poder) o apuñalar a un socio débil/expuesto.
        if (ctx.victory != nullptr && ctx.victory->is_initialized()) {
            const auto* my_c = ctx.victory->nation_coalition(ctx.nation_id);
            const bool col_mature = (my_c != nullptr &&
                                     (ctx.now - my_c->formed_time) >= 10 * simulation::kSecondsPerDay);
            if (my_c != nullptr && my_c->members.size() >= 2U && col_mature) {
                for (std::uint8_t mate : my_c->members) {
                    if (mate == ctx.nation_id || !is_nation_alive(mate)) continue;
                    const auto& rel_m = ctx.diplo->relation(ctx.nation_id, mate);
                    const std::int32_t m_provs = prov_count_of(mate);
                    const std::int32_t m_str = est_str_of(mate);
                    std::int32_t bloc_provs_bt = 0;
                    for (std::uint8_t bm : my_c->members) bloc_provs_bt += prov_count_of(bm);
                    const std::int32_t world_provs_bt = std::max<std::int32_t>(1, static_cast<std::int32_t>(ctx.world->provinces.size()));
                    const bool coalition_winning = (bloc_provs_bt * 100 >= world_provs_bt * 24) ||
                                                   (alive_nations_cnt <= 14) ||
                                                   (ctx.now >= 60 * simulation::kSecondsPerDay);
                    const bool runaway_hegemon = (m_provs >= std::max(8, my_prov_cnt_bt * 3) &&
                                                  m_str * 10 >= threats.own_total_strength * 22);
                    if (runaway_hegemon && !coalition_winning && alive_nations_cnt > 5) {
                        if (ctx.victory->leave_coalition(ctx.nation_id, "Equilibrio de poder: socio demasiado dominante").is_ok()) {
                            ++out_actions;
                            char buf[160];
                            std::snprintf(buf, sizeof(buf),
                                          "%s abandona la coalición %s porque %s triplicó su poder.",
                                          ctx.nation_name(ctx.nation_id), my_c->name, ctx.nation_name(mate));
                            decisions.record_direct(ctx.nation_id, ctx.now, "Traición", 86, 3,
                                                    "Equilibrio de poder en coalición", buf);
                        }
                        break;
                    }
                    const bool exposed_mate = (rel_m.shared_borders > 0U &&
                                               backstab_personality &&
                                               alive_nations_cnt > 5 &&
                                               rel_m.trust < 55 &&
                                               threats.own_total_strength * 100 >= std::max(1, m_str) * 190 &&
                                               ((m_provs * 2 <= my_prov_cnt_bt && holds_needed_or_double_res(mate)) ||
                                                ctx.diplo->count_active_wars(mate) >= 2U));
                    if (exposed_mate && !ctx.diplo->is_on_cooldown(ctx.nation_id, mate, ctx.now)) {
                        ctx.victory->leave_coalition(ctx.nation_id, "Ruptura oportunista por la espalda");
                        if (rel_m.state != DiplomaticState::Neutral && rel_m.state != DiplomaticState::War) {
                            ctx.diplo->break_treaty(ctx.nation_id, mate, "Traición estratégica");
                        }
                        ctx.diplo->declare_war(ctx.nation_id, mate, false, "apuñalamiento por la espalda");
                        ++out_actions;
                        char buf[160];
                        std::snprintf(buf, sizeof(buf),
                                      "%s traiciona a su socio %s, abandona la coalición y ataca por sorpresa.",
                                      ctx.nation_name(ctx.nation_id), ctx.nation_name(mate));
                        decisions.record_direct(ctx.nation_id, ctx.now, "Traición", 94, 3,
                                                "Oportunidad de traición sobre socio expuesto", buf);
                        return;
                    }
                }
            }
        }
        // B) Pacto bilateral / alianza: traicionar a un vecino débil con recursos críticos si nuestra personalidad lo impulsa.
        if (backstab_personality && out_actions < ctx.config->max_diplomatic_actions_per_eval) {
            for (std::size_t j = 0; j < n_count; ++j) {
                const auto other = static_cast<std::uint8_t>(j);
                if (other == ctx.nation_id || !is_nation_alive(other)) continue;
                if (ctx.diplo->is_on_cooldown(ctx.nation_id, other, ctx.now)) continue;
                if (ctx.diplo->is_vassal_of(ctx.nation_id, other) || ctx.diplo->is_vassal_of(other, ctx.nation_id)) continue;
                const auto& rel_b = ctx.diplo->relation(ctx.nation_id, other);
                if (rel_b.state != DiplomaticState::Alliance && rel_b.state != DiplomaticState::NonAggression) continue;
                if (rel_b.shared_borders == 0U || rel_b.trust >= 58) continue;
                const std::int32_t o_str = est_str_of(other);
                const bool juicy = (is_weak_border_prey(other) && holds_needed_or_double_res(other)) ||
                                   (ctx.diplo->count_active_wars(other) >= 2U) ||
                                   (alive_nations_cnt <= 5);
                if (juicy && threats.own_total_strength * 100 >= std::max(1, o_str) * 190) {
                    ctx.diplo->break_treaty(ctx.nation_id, other, "Traición oportunista");
                    ctx.diplo->declare_war(ctx.nation_id, other, false, "apuñalamiento por la espalda");
                    ++out_actions;
                    char buf[160];
                    std::snprintf(buf, sizeof(buf),
                                  "%s rompe el pacto con %s y lanza ataque sorpresa por ventaja decisiva.",
                                  ctx.nation_name(ctx.nation_id), ctx.nation_name(other));
                    decisions.record_direct(ctx.nation_id, ctx.now, "Traición", 90, 3,
                                            "Ruptura oportunista de pacto bilateral", buf);
                    return;
                }
            }
        }
    }

    if (out_actions >= ctx.config->max_diplomatic_actions_per_eval) return;

    // 3. Buscar alianza / pacto unificado (máx 2 aliados bilaterales fuera de coalición;
    // dentro de coalición las alianzas formales se alinean estrictamente con los socios del bloque).
    {
        const victory::Coalition* p3_my_col = (ctx.victory != nullptr && ctx.victory->is_initialized())
            ? ctx.victory->nation_coalition(ctx.nation_id) : nullptr;
        const std::uint32_t ally_cap = (p3_my_col != nullptr)
            ? static_cast<std::uint32_t>(std::max<std::size_t>(1U, ctx.victory->config().max_coalition_members) - 1U)
            : 2U;
        std::int32_t ext_pact_count = 0;
        for (std::size_t j = 0; j < n_count; ++j) {
            if (j == ctx.nation_id) continue;
            const auto other = static_cast<std::uint8_t>(j);
            const auto& r_ext = ctx.diplo->relation(ctx.nation_id, other);
            if (r_ext.state == DiplomaticState::Alliance || r_ext.state == DiplomaticState::NonAggression) {
                ++ext_pact_count;
            }
        }
        if (ctx.diplo->count_allies(ctx.nation_id) < ally_cap) {
            for (std::size_t j = 0; j < n_count; ++j) {
                if (j == ctx.nation_id) continue;
                const auto other = static_cast<std::uint8_t>(j);
                if (!is_nation_alive(other)) continue;
                if (ctx.diplo->is_on_cooldown(ctx.nation_id, other, ctx.now)) continue;
                if (ctx.diplo->political_meta(other).suzerain_nation != world::kNoNation) continue;
                if (ctx.diplo->is_vassal_of(other, ctx.nation_id) || ctx.diplo->is_vassal_of(ctx.nation_id, other)) continue;
                const auto& rel = ctx.diplo->relation(ctx.nation_id, other);
                if (rel.state == DiplomaticState::War || rel.state == DiplomaticState::Alliance) continue;
                const victory::Coalition* p3_other_col = (ctx.victory != nullptr && ctx.victory->is_initialized())
                    ? ctx.victory->nation_coalition(other) : nullptr;
                const bool same_col = (p3_my_col != nullptr && p3_my_col == p3_other_col);
                const bool alliance_blocked = (p3_my_col != p3_other_col) || (p3_my_col == nullptr && p3_other_col != nullptr);
                if (rel.state != DiplomaticState::Neutral && alliance_blocked) continue;
                if (is_weak_border_prey(other) && (imperial_mindset || holds_needed_or_double_res(other))) {
                    continue; // Potencia imperial prefiere conquistar vecinos pequeños en vez de aliarlos
                }
                const bool common = ctx.diplo->share_common_enemy(ctx.nation_id, other);
                const bool reg_fit = is_regional_partner(other);
                if ((same_col || common ||
                     (reg_fit && rel.opinion >= 10 && rel.trust >= 48 && weights.diplomacy >= 90) ||
                     (threats.total_threat_score >= 35 && reg_fit && rel.opinion >= 10)) &&
                    ctx.diplo->global_popularity(other) >= 25) {
                    // Las alianzas formales se reservan exclusivamente para miembros de la misma coalición.
                    const auto kind = same_col
                                    ? DiplomaticProposalKind::Alliance
                                    : DiplomaticProposalKind::NonAggression;
                    if (kind == DiplomaticProposalKind::Alliance && !same_col) continue;
                    if (recently_rejected_kind(other, kind, 3 * simulation::kSecondsPerDay)) continue;
                    if (kind == DiplomaticProposalKind::NonAggression && !same_col && !common) {
                        const std::int32_t max_ext_naps = (alive_nations_cnt <= 16 || my_provs_dip >= 12) ? 1 : 2;
                        if (ext_pact_count >= max_ext_naps) continue;
                        if (rel.shared_borders > 0U &&
                            (my_provs_dip >= prov_count_of(other) || imperial_mindset)) {
                            continue;
                        }
                    }
                    ctx.diplo->propose_agreement(ctx.nation_id, other, kind,
                                                 common ? "frente común" : "estabilidad regional");
                    ++out_actions;
                    char buf[160];
                    std::snprintf(buf, sizeof(buf),
                                  "%s propone %s a %s por %s.",
                                  ctx.nation_name(ctx.nation_id),
                                  proposal_kind_es(kind),
                                  ctx.nation_name(other),
                                  common ? "amenaza común" : (same_col ? "pacto de coalición" : "alianza regional complementaria"));
                    decisions.record_direct(ctx.nation_id, ctx.now, "Diplomacia", 74, 2,
                                            "Alianzas regionales y paridad de poder", buf);
                    break;
                }
            }
        }
    }

    if (out_actions >= ctx.config->max_diplomatic_actions_per_eval) return;

    // 3b. Comercio bilateral directo (intercambio de excedente por recurso crítico) o embargo estratégico.
    if (ctx.econ != nullptr && (econ_plan.deficit_food || econ_plan.deficit_coal || econ_plan.deficit_oil ||
                                econ_plan.deficit_gas || econ_plan.deficit_iron || econ_plan.in_crisis)) {
        const auto* ne_me = ctx.econ->nation_economy(ctx.nation_id);
        if (ne_me != nullptr) {
            std::size_t surplus_idx = economy::kResourceCount;
            std::int64_t surplus_qty = 0;
            for (std::size_t r = 0; r < economy::kTradableResourceCount; ++r) {
                if (econ_plan.resource_priority[r] == ResourcePriority::Surplus &&
                    ne_me->resources[r].stock > 120 && ne_me->resources[r].stock > surplus_qty) {
                    surplus_qty = ne_me->resources[r].stock;
                    surplus_idx = r;
                }
            }
            const auto need_rid = econ_plan.scarce_resource;
            if (surplus_idx < economy::kTradableResourceCount &&
                static_cast<std::size_t>(need_rid) != surplus_idx &&
                need_rid != economy::ResourceId::Money) {
                const std::int64_t offer_amt = std::min<std::int64_t>(25LL, surplus_qty / 5LL);
                const std::int64_t ask_amt = std::max<std::int64_t>(10LL, (offer_amt * 4LL) / 5LL);
                for (std::size_t j = 0; j < n_count; ++j) {
                    if (j == ctx.nation_id) continue;
                    const auto other = static_cast<std::uint8_t>(j);
                    if (ctx.diplo->is_on_cooldown(ctx.nation_id, other, ctx.now)) continue;
                    const bool other_is_vassal = ctx.diplo->is_vassal_of(other, ctx.nation_id);
                    const bool self_is_vassal = ctx.diplo->is_vassal_of(ctx.nation_id, other);
                    if (self_is_vassal) continue;
                    const auto& rel = ctx.diplo->relation(ctx.nation_id, other);
                    if (rel.state == DiplomaticState::War || (!other_is_vassal && rel.opinion < -15)) continue;
                    const auto* ne_other = ctx.econ->nation_economy(other);
                    if (ne_other == nullptr) continue;
                    if (ne_other->resources[static_cast<std::size_t>(need_rid)].stock < ask_amt + 60LL) continue;

                    TradeOfferTerms terms = {};
                    if (!other_is_vassal) {
                        terms.give_resources[surplus_idx] = offer_amt;
                    }
                    terms.receive_resources[static_cast<std::size_t>(need_rid)] = ask_amt;
                    std::uint32_t pid = 0;
                    const char* reason_txt = other_is_vassal
                        ? "tributo unilateral de vasallo"
                        : "intercambio comercial equilibrado";
                    if (ctx.diplo->propose_bilateral_offer(
                            ctx.nation_id, other, terms, reason_txt,
                            3 * simulation::kSecondsPerDay, &pid)) {
                        ++out_actions;
                        char det[128], buf[160];
                        std::snprintf(det, sizeof(det), "Escaso %s (%s), excedente %s",
                                      economy::resource_name_es(need_rid), fiscal_state_es(econ_plan.fiscal_state),
                                      economy::resource_name_es(static_cast<economy::ResourceId>(surplus_idx)));
                        if (other_is_vassal) {
                            std::snprintf(buf, sizeof(buf),
                                          "%s exige tributo unilateral a su vasallo %s (%lld %s sin contraprestación).",
                                          ctx.nation_name(ctx.nation_id), ctx.nation_name(other),
                                          static_cast<long long>(ask_amt),
                                          economy::resource_name_es(need_rid));
                        } else {
                            std::snprintf(buf, sizeof(buf),
                                          "%s ofrece intercambio bilateral a %s (%lld %s por %lld %s).",
                                          ctx.nation_name(ctx.nation_id), ctx.nation_name(other),
                                          static_cast<long long>(offer_amt),
                                          economy::resource_name_es(static_cast<economy::ResourceId>(surplus_idx)),
                                          static_cast<long long>(ask_amt),
                                          economy::resource_name_es(need_rid));
                        }
                        decisions.record_detailed(ctx.nation_id, ctx.now, "Diplomacia", 72, 2,
                                                  other_is_vassal ? "Tributo unilateral de vasallo" : "Comercio bilateral ante déficit",
                                                  det, "Asegurar suministro crítico por vía diplomática",
                                                  buf, "Sin oferta bilateral aumenta dependencia del mercado");
                        break;
                    }
                }
            }
        }
    }

    if (out_actions < ctx.config->max_diplomatic_actions_per_eval) {
        // Aplicar embargo a enemigos en guerra activa cuando sea económicamente seguro.
        for (std::size_t j = 0; j < n_count; ++j) {
            if (j == ctx.nation_id) continue;
            const auto other = static_cast<std::uint8_t>(j);
            const auto& rel = ctx.diplo->relation(ctx.nation_id, other);
            if (rel.state == DiplomaticState::War && !rel.trade_embargo &&
                econ_plan.fiscal_state != FiscalState::Insolvent) {
                if (ctx.diplo->set_trade_embargo(ctx.nation_id, other, true)) {
                    ++out_actions;
                    break;
                }
            } else if (rel.state == DiplomaticState::Alliance && !rel.grants_shared_intel) {
                ctx.diplo->set_shared_intel(ctx.nation_id, other, true);
            }
        }
    }

    // 3c. Llamadas explícitas a las armas (sin arrastre automático de guerras en bloque).
    // Si A ataca a B, B solicita explícitamente a sus aliados/coalición que acudan en defensa,
    // y A decide si solicita apoyo ofensivo a sus propios socios; cada aliado acepta o rechaza.
    const auto* active_col = (ctx.victory != nullptr && ctx.victory->is_initialized())
                           ? ctx.victory->nation_coalition(ctx.nation_id)
                           : nullptr;
    const std::int32_t my_prov_cnt = ctx.own_province_count();
    const std::int32_t max_wars = (my_prov_cnt >= 16) ? 4 : ((my_prov_cnt >= 6) ? 2 : 1);

    // 3c. Llamadas a las armas: siempre se evalúan con presupuesto reservado para aliados de coalición.
    const std::int32_t cta_action_cap = ctx.config->max_diplomatic_actions_per_eval + 2;
    if (out_actions < cta_action_cap &&
        econ_plan.fiscal_state != FiscalState::Insolvent) {
        const auto existing_out = ctx.diplo->pending_proposals_from(ctx.nation_id);
        bool we_initiated_any_war = false;
        for (std::size_t wi = 0; wi < n_count; ++wi) {
            if (wi == ctx.nation_id) continue;
            const auto wn = static_cast<std::uint8_t>(wi);
            if (!is_nation_alive(wn) || !ctx.diplo->is_at_war(ctx.nation_id, wn)) continue;
            if (ctx.diplo->relation(ctx.nation_id, wn).initiated_war) {
                we_initiated_any_war = true;
                break;
            }
        }

        for (std::size_t ej = 0; ej < n_count; ++ej) {
            if (ej == ctx.nation_id) continue;
            const auto enemy = static_cast<std::uint8_t>(ej);
            if (!is_nation_alive(enemy) || !ctx.diplo->is_at_war(ctx.nation_id, enemy)) continue;
            const auto& rel_enemy = ctx.diplo->relation(ctx.nation_id, enemy);
            const bool is_defensive = !rel_enemy.initiated_war;
            const std::int32_t enemy_str_cta = est_str_of(enemy);
            const std::uint32_t enemy_wars_send = ctx.diplo->count_active_wars(enemy);
            const bool cta_endgame_send_outer = (alive_nations_cnt <= 8);

            for (std::size_t aj = 0; aj < n_count; ++aj) {
                if (aj == ctx.nation_id || aj == ej) continue;
                const auto ally = static_cast<std::uint8_t>(aj);
                if (!is_nation_alive(ally)) continue;
                if (ctx.diplo->is_at_war(ally, enemy) || ctx.diplo->is_at_war(ctx.nation_id, ally)) continue;
                if (ctx.diplo->are_allied(ally, enemy)) continue;

                bool same_col_ally = false;
                if (active_col != nullptr) {
                    for (std::uint8_t m : active_col->members) {
                        if (m == ally) { same_col_ally = true; break; }
                    }
                }
                const bool allied_partner = ctx.diplo->are_allied(ctx.nation_id, ally);
                if (!same_col_ally && !allied_partner) continue;
                if (!cta_endgame_send_outer && is_defensive && we_initiated_any_war && !same_col_ally) continue;

                bool already_pending = false;
                for (const auto& ep : existing_out) {
                    if (ep.kind == DiplomaticProposalKind::CallToArms &&
                        ep.to_nation == ally && ep.call_target_nation == enemy) {
                        already_pending = true;
                        break;
                    }
                }
                if (already_pending) continue;

                if (recently_rejected_kind(ally, DiplomaticProposalKind::CallToArms,
                                           (same_col_ally && is_defensive) ? 4 * simulation::kSecondsPerDay
                                                                           : 5 * simulation::kSecondsPerDay)) {
                    continue;
                }

                const auto& ally_vs_enemy = ctx.diplo->relation(ally, enemy);
                const std::uint32_t ally_active_wars = ctx.diplo->count_active_wars(ally);
                const bool cta_endgame_send = (alive_nations_cnt <= 8);

                if (!is_defensive && !same_col_ally && ctx.now < 9 * simulation::kSecondsPerDay) continue;
                if (!cta_endgame_send) {
                    const std::uint32_t ally_war_limit = (same_col_ally && is_defensive) ? 2U : 1U;
                    if (ally_active_wars >= ally_war_limit) continue;
                    if (!same_col_ally &&
                        (enemy_wars_send >= 3U ||
                         (enemy_wars_send >= 2U &&
                          (!is_defensive || ally_vs_enemy.shared_borders == 0U)))) {
                        continue;
                    }
                }

                const bool ally_has_reach = (ally_vs_enemy.shared_borders > 0U) ||
                                            (nation_coastal[ally] && nation_coastal[enemy]);
                // Los socios de coalición siempre reciben llamadas defensivas aunque no compartan frontera.
                if (!cta_endgame_send && !(same_col_ally && is_defensive) && !ally_has_reach) continue;
                if (!is_defensive && !same_col_ally) {
                    const bool actually_needs_help = (threats.own_total_strength * 100 < std::max(1, enemy_str_cta) * 145);
                    if (!actually_needs_help && ally_vs_enemy.shared_borders == 0U) continue;
                }

                if (ctx.diplo->propose_call_to_arms(
                        ctx.nation_id, ally, enemy, is_defensive,
                        is_defensive ? "ayuda defensiva ante agresión" : "apoyo en campaña ofensiva")) {
                    ++out_actions;
                    char buf[160];
                    std::snprintf(buf, sizeof(buf),
                                  "%s solicita a su %s %s entrar en guerra contra %s (%s).",
                                  ctx.nation_name(ctx.nation_id),
                                  same_col_ally ? "socio de coalición" : "aliado",
                                  ctx.nation_name(ally),
                                  ctx.nation_name(enemy),
                                  is_defensive ? "defensiva" : "ofensiva");
                    decisions.record_direct(ctx.nation_id, ctx.now, "Diplomacia", 86, 2,
                                            is_defensive ? "Llamada defensiva a aliados" : "Llamada ofensiva a aliados", buf);
                    if (out_actions >= cta_action_cap) break;
                }
            }
            if (out_actions >= cta_action_cap) break;
        }
    }

    // 3d. Derechos de paso: si un frente aliado (o mi propia guerra) está
    //     bloqueado por una nación neutral, pedir derecho de paso para
    //     cruzar. Si me rechazan, la opción de fuerza contra el bloqueador
    //     queda evaluada en la declaración de guerra (sección 4).
    if (out_actions < ctx.config->max_diplomatic_actions_per_eval) {
        try_right_of_passage(ctx, weights, econ_plan, threats, decisions, out_actions);
    }

    // 4. Declarar guerra FORMAL (ventana de preparación militar e industrial Días 1-6+,
    //    movilización escalonada, foco estricto de 1 frente hasta Día 22 y anticerco global).
    const auto& my_meta_war = ctx.diplo->political_meta(ctx.nation_id);
    const std::int32_t total_world_provs_dip = std::max<std::int32_t>(1, static_cast<std::int32_t>(ctx.world->provinces.size()));
    std::int32_t bloc_provs_dip = my_prov_cnt;
    if (active_col != nullptr) {
        bloc_provs_dip = 0;
        for (std::uint8_t m : active_col->members) bloc_provs_dip += prov_count_of(m);
    }
    const bool endgame_sweep = (alive_nations_cnt <= 14) ||
                               (bloc_provs_dip * 100 >= total_world_provs_dip * 38) ||
                               (ctx.now >= 75 * simulation::kSecondsPerDay && my_prov_cnt >= 12);
    const std::int32_t focused_war_cap = endgame_sweep
        ? 4
        : ((ctx.now < 22 * simulation::kSecondsPerDay) ? 1 : std::min<std::int32_t>(max_wars, 2));
    const bool allow_second_front = endgame_sweep
        ? ((live_border_wars == 0 && (alive_nations_cnt <= 14 || total_active_wars < 14)) ||
           (live_border_wars < focused_war_cap &&
            total_active_wars < 14 &&
            threats.own_total_strength * 100 >= std::max(1, active_war_enemy_str) * 130))
        : ((live_border_wars == 0 && total_active_wars < 2) ||
           (total_active_wars < focused_war_cap &&
            threats.own_total_strength * 100 >= std::max(1, active_war_enemy_str) * 210));
    const simulation::WorldTime prep_stagger =
        static_cast<simulation::WorldTime>(ctx.nation_id % 6U) * 16 * simulation::kSecondsPerHour;
    const simulation::WorldTime war_unlock_time = 6 * simulation::kSecondsPerDay + prep_stagger;
    const std::int32_t min_off_strength = (my_prov_cnt >= 14) ? 32 : ((my_prov_cnt >= 6) ? 16 : 6);
    const std::int32_t req_early_units = std::clamp(my_prov_cnt, 6, 22);
    const std::int32_t req_early_blds = std::clamp(my_prov_cnt / 4, 2, 5);
    const bool land_ready_for_war = endgame_sweep ||
                                    (ctx.now >= 16 * simulation::kSecondsPerDay) ||
                                    (own_land_units >= req_early_units);
    const bool infra_ready_for_war = endgame_sweep ||
                                     (ctx.pm == nullptr) ||
                                     (ctx.now >= 14 * simulation::kSecondsPerDay) ||
                                     (own_bld_count >= req_early_blds);
    const bool fiscal_ok_for_war = (econ_plan.fiscal_state == FiscalState::Healthy ||
                                    econ_plan.fiscal_state == FiscalState::Caution ||
                                    econ_plan.fiscal_state == FiscalState::Recovering);
    const bool econ_ready_for_war = endgame_sweep ||
                                    (!econ_plan.in_crisis &&
                                     fiscal_ok_for_war &&
                                     !threats.capital_in_danger &&
                                     threats.own_total_strength >= min_off_strength &&
                                     land_ready_for_war &&
                                     infra_ready_for_war);

    if (allow_second_front &&
        ctx.now >= war_unlock_time &&
        econ_ready_for_war &&
        !my_meta_war.restricted_offensive_war &&
        weights.expansion >= 70 && view != nullptr) {
        std::uint8_t best_target = world::kNoNation;
        std::int32_t best_score = -999999;
        std::int32_t best_ratio = 0;
        std::int32_t best_friction = 0;
        const bool hegemony_drive = endgame_sweep || (my_prov_cnt >= 10);
        const bool only_enclave_cleanup = (!endgame_sweep && live_border_wars >= 1);
        for (std::size_t j = 0; j < n_count; ++j) {
            if (j == ctx.nation_id) continue;
            const auto other = static_cast<std::uint8_t>(j);
            if (!is_nation_alive(other)) continue;
            if (ctx.diplo->is_on_cooldown(ctx.nation_id, other, ctx.now)) continue;
            if (ctx.diplo->is_vassal_of(ctx.nation_id, other)) continue;
            const auto* other_col = (ctx.victory != nullptr) ? ctx.victory->nation_coalition(other) : nullptr;
            if (active_col != nullptr && active_col == other_col && alive_nations_cnt > 2) continue;
            const auto& rel = ctx.diplo->relation(ctx.nation_id, other);
            if (rel.state == DiplomaticState::War) {
                continue;
            }
            const bool is_col_target = (active_col != nullptr && active_col->coordinated_target_nation == other);
            bool naval_invasion_target = false;
            if (rel.shared_borders == 0U) {
                if (only_enclave_cleanup) continue;
                const std::int32_t o_provs_sea = prov_count_of(other);
                const bool allow_overseas_now = endgame_sweep ||
                                                (hegemony_drive && my_prov_cnt >= 10 &&
                                                 (ctx.now >= 20 * simulation::kSecondsPerDay ||
                                                  (is_col_target && ctx.now >= 14 * simulation::kSecondsPerDay)) &&
                                                 (o_provs_sea <= 10 || is_col_target || rel.opinion <= -15));
                if (allow_overseas_now) {
                    naval_invasion_target = (nation_coastal[ctx.nation_id] && nation_coastal[other]);
                }
                if (!naval_invasion_target) continue;
            }
            if (rel.state == DiplomaticState::Alliance && alive_nations_cnt > 5) {
                continue;
            }
            const bool common_vs = ctx.diplo->share_common_enemy(ctx.nation_id, other);
            const bool stale_nap_break = (rel.state == DiplomaticState::NonAggression) &&
                                         (endgame_sweep ||
                                          (ctx.now >= 30 * simulation::kSecondsPerDay &&
                                           live_border_wars == 0 && !common_vs &&
                                           (rel.shared_borders > 0U || my_prov_cnt >= 10)));
            if (rel.state != DiplomaticState::Neutral && rel.opinion > -25 &&
                !stale_nap_break && (!endgame_sweep || alive_nations_cnt > 5)) {
                continue;
            }
            const std::int32_t other_provs_cnt = prov_count_of(other);
            const bool cold_war_rival = (rel.opinion <= -15);
            const ForeignNationIntel& fi = view->nations[j];
            const std::int32_t est_en = std::max(6, fi.estimated_total_strength);
            const std::int32_t ratio = (threats.own_total_strength * 100) / est_en;
            if (only_enclave_cleanup && (other_provs_cnt > 3 || ratio < 200)) {
                continue;
            }
            const std::uint32_t other_active_wars = ctx.diplo->count_active_wars(other);
            if (!endgame_sweep) {
                if (other_active_wars >= 3U) continue;
                if (other_active_wars >= 2U &&
                    (ctx.now < 20 * simulation::kSecondsPerDay || other_provs_cnt >= 5 ||
                     rel.shared_borders == 0U || ratio < 200)) {
                    continue;
                }
            }
            const bool weak_prey = (ratio >= 140 && (weights.expansion >= 85 || hegemony_drive));
            if (!is_col_target && !cold_war_rival && !weak_prey && !endgame_sweep) continue;

            // Estados diminutos y defensivos no lanzan guerras suicidas contra potencias >2x hasta fase endgame.
            if (!endgame_sweep) {
                if (my_prov_cnt <= 5 && other_provs_cnt > my_prov_cnt * 2 && ratio < 220) {
                    continue;
                }
                if (weights.expansion < 85 &&
                    (ratio < 175 || (ctx.now < 16 * simulation::kSecondsPerDay && other_provs_cnt > std::max(4, my_prov_cnt)))) {
                    continue;
                }
            }

            std::int32_t req_ratio = ctx.config->war_min_readiness_pct;
            if (endgame_sweep) req_ratio = 65;
            else if (is_col_target || rel.opinion <= -35) req_ratio -= 15;
            else if (cold_war_rival || hegemony_drive) req_ratio -= 10;
            if (!endgame_sweep && ctx.now < 14 * simulation::kSecondsPerDay && threats.two_front_risk && !is_col_target) {
                req_ratio = std::max(req_ratio, 120);
            }
            if (!endgame_sweep && other_active_wars >= 1U) {
                if (ctx.now < 12 * simulation::kSecondsPerDay && other_provs_cnt >= 10) {
                    req_ratio += 45;
                } else if (!is_col_target) {
                    req_ratio += 20;
                }
            }
            if (live_border_wars > 0 && !endgame_sweep) req_ratio += 20;
            req_ratio = std::max(65, req_ratio);

            if (ratio >= req_ratio || (endgame_sweep && other_provs_cnt <= 4)) {
                // Bloqueador que rechazó nuestro derecho de paso: prioridad para
                // forzar una ofensiva contra él cuando la capacidad lo permita.
                const bool rop_rejector =
                    recently_rejected_kind(other, DiplomaticProposalKind::RightOfPassage,
                                           15 * simulation::kSecondsPerDay);
                const std::int32_t score = ratio + rel.border_friction * 2 - rel.opinion * 4 +
                                           (is_col_target ? 180 : 0) +
                                           ((my_prov_cnt >= 10 && other_provs_cnt <= 4 && ratio >= 180) ? 140 : 0) +
                                           (endgame_sweep && other_provs_cnt <= 3 ? 120 : 0) +
                                           (active_col != nullptr && other_col != nullptr && active_col != other_col ? 80 : 0) +
                                           (rel.state == DiplomaticState::Neutral ? 45 : -25) +
                                           (rop_rejector ? 140 : 0);
                if (score > best_score) {
                    best_score = score;
                    best_target = other;
                    best_ratio = ratio;
                    best_friction = rel.border_friction;
                }
            }
        }
        if (best_target != world::kNoNation) {
            const bool multi_front = (total_active_wars > 0);
            const auto& bt_rel = ctx.diplo->relation(ctx.nation_id, best_target);
            if (bt_rel.state != DiplomaticState::Neutral && bt_rel.state != DiplomaticState::War) {
                ctx.diplo->break_treaty(ctx.nation_id, best_target, "escalada estratégica");
            }
            ctx.diplo->declare_war(ctx.nation_id, best_target, true,
                                   multi_front ? "expansión estratégica multifrente" : "intereses territoriales y escalada fronteriza");
            ++out_actions;
            char buf[160];
            std::snprintf(buf, sizeof(buf),
                          "%s declara guerra formal %sa %s (ventaja est. %d%%, fricción %d).",
                          ctx.nation_name(ctx.nation_id),
                          multi_front ? "multifrente " : "",
                          ctx.nation_name(best_target),
                          best_ratio, best_friction);
            decisions.record_detailed(ctx.nation_id, ctx.now, "Diplomacia", best_ratio / 2, 3,
                                      multi_front ? "Plan de guerra múltiple" : "Declaración formal y escalada de bloques",
                                      "Frontera en tensión alta y superioridad confirmada",
                                      "Ampliar hegemonía o neutralizar rival",
                                      buf, "Guerra en insolvencia descartada");
            return;
        }
    }
}

// ============================================================================
// IntelligenceAI
// ============================================================================

void IntelligenceAI::execute(
    const AIContext& ctx,
    const PersonalityWeights& weights,
    const EconomicPlan& econ_plan,
    const ThreatReport& threats,
    DecisionEngine& decisions,
    std::int32_t& out_ops) {
    if (ctx.world == nullptr || ctx.intel == nullptr || ctx.diplo == nullptr || econ_plan.in_crisis) return;

    const std::uint8_t target = (threats.primary_rival != world::kNoNation)
                              ? threats.primary_rival
                              : ((ctx.nation_id + 1U < ctx.world->nations.size())
                                     ? static_cast<std::uint8_t>(ctx.nation_id + 1U)
                                     : static_cast<std::uint8_t>(0));
    if (target == ctx.nation_id || target >= ctx.world->nations.size()) return;

    std::uint16_t target_pid = world::kNoProvince;
    for (const world::Province& p : ctx.world->provinces) {
        if (p.nation_id == target) {
            target_pid = p.id;
            break;
        }
    }

    // Gestión de red persistente de agentes (si el presupuesto fiscal lo permite).
    if (ctx.econ != nullptr && econ_plan.fiscal_state == FiscalState::Healthy) {
        const auto my_agents = ctx.intel->agents_of(ctx.nation_id);
        if (my_agents.empty() && static_cast<std::int32_t>(my_agents.size()) < ctx.config->max_agents_per_nation) {
            const auto* ne = ctx.econ->nation_economy(ctx.nation_id);
            if (ne != nullptr &&
                ne->resources[static_cast<std::size_t>(economy::ResourceId::Money)].stock >=
                    ctx.config->min_money_reserve + ctx.config->agent_recruit_cost_money) {
                std::uint32_t new_aid = 0;
                if (ctx.intel->recruit_agent(ctx.nation_id, &new_aid).is_ok()) {
                    const AgentMissionType mission = threats.capital_in_danger
                        ? AgentMissionType::CounterEspionage
                        : (ctx.diplo->is_at_war(ctx.nation_id, target)
                               ? AgentMissionType::MilitaryMovementWatch
                               : AgentMissionType::EconomicIntel);
                    const std::uint8_t m_nat = (mission == AgentMissionType::CounterEspionage) ? ctx.nation_id : target;
                    const std::uint16_t m_pid = (mission == AgentMissionType::CounterEspionage)
                        ? ctx.capital_province(ctx.nation_id)
                        : target_pid;
                    if (m_pid != world::kNoProvince) {
                        ctx.intel->assign_agent(new_aid, m_nat, m_pid, AgentTargetKind::Province, mission);
                        ++out_ops;
                    }
                }
            }
        }
    }

    if (ctx.intel->active_ops_count(ctx.nation_id) >= static_cast<std::uint32_t>(ctx.config->max_espionage_ops_active_per_nation)) {
        return;
    }

    const ForeignNationIntel* fi = ctx.intel->foreign_intel(ctx.nation_id, target);
    EspionageOpType chosen = EspionageOpType::MilitaryRecon;
    if (threats.capital_in_danger) {
        chosen = EspionageOpType::CounterIntel;
    } else if (ctx.diplo->is_at_war(ctx.nation_id, target) && weights.opportunism >= 120) {
        chosen = EspionageOpType::Sabotage;
    } else if (fi != nullptr && fi->level != KnowledgeLevel::Unknown && fi->estimated_money == 0) {
        chosen = EspionageOpType::EconomicIntel;
    }

    if (ctx.intel->launch_espionage_op(ctx.nation_id, target, target_pid, chosen).is_ok()) {
        ++out_ops;
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "%s inicia %s sobre %s para reducir incertidumbre estratégica.",
                      ctx.nation_name(ctx.nation_id),
                      espionage_op_es(chosen),
                      ctx.nation_name(target));
        decisions.record_detailed(ctx.nation_id, ctx.now, "Inteligencia",
                                  68, 3,
                                  chosen == EspionageOpType::CounterIntel ? "Contraespionaje en núcleo industrial" : "Reconocimiento antes de comprometer fuerzas",
                                  "Incertidumbre sobre rival estratégico",
                                  "Obtener inteligencia verificada respetando niebla de guerra",
                                  buf, "Operaciones de mayor riesgo pospuestas");
    }
}

// ============================================================================
// StrategicAI
// ============================================================================

void StrategicAI::evaluate(
    const AIContext& ctx,
    PersonalitySystem& personality,
    GoalManager& goals,
    ThreatAssessment& threats,
    EconomicAI& econ_ai,
    StrategicPlanner& planner,
    DecisionEngine& decisions) {
    if (ctx.doctrine == nullptr) return;

    const EconomicPlan ep = econ_ai.analyze(ctx);
    const ThreatReport tr = threats.evaluate(ctx);
    personality.evolve(ep, tr, ctx.config->enable_personality_drift);
    goals.update_goals(ctx, personality.weights(), ep, tr, *ctx.doctrine);

    // Escalada diaria de guerra fría / polarización de bloques y fricción fronteriza.
    if (ctx.diplo != nullptr && ctx.world != nullptr) {
        const std::size_t n_count = std::min(ctx.world->nations.size(), kMaxAINations);
        const auto& my_w = personality.weights();
        const auto* my_col = (ctx.victory != nullptr) ? ctx.victory->nation_coalition(ctx.nation_id) : nullptr;
        for (std::size_t j = 0; j < n_count; ++j) {
            if (j == ctx.nation_id) continue;
            const auto other = static_cast<std::uint8_t>(j);
            if (ctx.diplo->is_vassal_of(ctx.nation_id, other) || ctx.diplo->is_vassal_of(other, ctx.nation_id)) {
                continue;
            }
            const auto& rel = ctx.diplo->relation(ctx.nation_id, other);
            if (rel.state == DiplomaticState::War) continue;
            const auto* other_col = (ctx.victory != nullptr) ? ctx.victory->nation_coalition(other) : nullptr;
            const bool same_col = (my_col != nullptr && my_col == other_col);
            const bool opposite_col = (my_col != nullptr && other_col != nullptr && my_col != other_col);
            const bool common_enemy = ctx.diplo->share_common_enemy(ctx.nation_id, other);

            if (same_col || common_enemy) {
                ctx.diplo->adjust_opinion_and_trust(ctx.nation_id, other, 2, 1);
            } else if (opposite_col) {
                ctx.diplo->adjust_opinion_and_trust(ctx.nation_id, other, -3, -1);
            } else if ((rel.state == DiplomaticState::Neutral ||
                        (rel.state == DiplomaticState::NonAggression && ctx.now >= 18 * simulation::kSecondsPerDay)) &&
                       rel.shared_borders > 0U &&
                       ctx.now >= 4 * simulation::kSecondsPerDay) {
                if (rel.border_friction >= 20 && (my_w.expansion >= 115 || my_w.military >= 120)) {
                    ctx.diplo->adjust_opinion_and_trust(ctx.nation_id, other, -2, -1);
                } else if (rel.border_friction >= 35 || ctx.now >= 24 * simulation::kSecondsPerDay) {
                    ctx.diplo->adjust_opinion_and_trust(ctx.nation_id, other, -1, 0);
                }
            }
        }
    }

    // Evaluar alternativas de postura estratégica nacional con puntuación transparente.
    std::vector<DecisionOption> options;
    DecisionOption def_opt;
    def_opt.label = "Consolidación defensiva";
    def_opt.domain = "Estrategia";
    def_opt.base_score = 45 + tr.total_threat_score / 2;
    def_opt.economic_score = ep.in_crisis ? 25 : 5;
    def_opt.personality_mod = (personality.weights().defense - 100) / 3;
    def_opt.doctrine_used = "Defensa en profundidad de la capital";
    def_opt.total_score = def_opt.base_score + def_opt.economic_score + def_opt.personality_mod;
    def_opt.reason_es = std::string(ctx.nation_name(ctx.nation_id)) +
                        " prioriza defensa estratégica por amenaza fronteriza (" +
                        std::to_string(tr.total_threat_score) + "/100).";
    options.push_back(def_opt);

    DecisionOption eco_opt;
    eco_opt.label = "Estabilización económica";
    eco_opt.domain = "Estrategia";
    eco_opt.base_score = ep.in_crisis ? 80 : 38;
    eco_opt.economic_score = ep.deficit_food ? 22 : 8;
    eco_opt.personality_mod = (personality.weights().economy - 100) / 3;
    eco_opt.doctrine_used = "Solvencia antes que reclutamiento";
    eco_opt.total_score = eco_opt.base_score + eco_opt.economic_score + eco_opt.personality_mod;
    eco_opt.reason_es = std::string(ctx.nation_name(ctx.nation_id)) +
                        " prioriza desarrollo y reservas económicas (" + ep.summary + ").";
    options.push_back(eco_opt);

    DecisionOption off_opt;
    off_opt.label = "Preparación ofensiva";
    off_opt.domain = "Estrategia";
    off_opt.base_score = (tr.power_ratio_pct >= 120) ? 68 : 20;
    off_opt.risk_penalty = tr.two_front_risk ? 35 : (ep.in_crisis ? 30 : 0);
    off_opt.personality_mod = (personality.weights().expansion - 100) / 3;
    off_opt.doctrine_used = "Superioridad local y concentración";
    off_opt.total_score = off_opt.base_score + off_opt.personality_mod - off_opt.risk_penalty;
    off_opt.reason_es = std::string(ctx.nation_name(ctx.nation_id)) +
                        " evalúa ofensiva aprovechando ventaja estimada (" +
                        std::to_string(tr.power_ratio_pct) + "%).";
    options.push_back(off_opt);

    decisions.choose_best(ctx.nation_id, ctx.now, options);
    (void)planner;
}

} // namespace engine::ai
