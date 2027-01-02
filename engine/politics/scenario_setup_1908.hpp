#ifndef ENGINE_POLITICS_SCENARIO_SETUP_1908_HPP
#define ENGINE_POLITICS_SCENARIO_SETUP_1908_HPP

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <string>

#include "engine/ai/ai_types.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/military/military_system.hpp"
#include "engine/politics/historical_politics_system.hpp"
#include "engine/province/province_manager.hpp"
#include "engine/world/world_types.hpp"

namespace engine::politics {

/// Modos globales de configuración inicial del escenario 1908.
enum class ScenarioPresetMode : std::uint8_t {
    HistoricalDefault1908 = 0, // Asimetría histórica real: potencias con industria/ejército/infra desarrollada
    BalancedStart = 1,         // Inicio equilibrado homogéneo para todas las naciones
    Custom = 2                 // Personalización por país (estatus, ventajas, industria, ejército e infra)
};

inline const char* scenario_preset_name_es(ScenarioPresetMode mode) noexcept {
    switch (mode) {
        case ScenarioPresetMode::HistoricalDefault1908: return "DEFAULT 1908 (HISTÓRICO)";
        case ScenarioPresetMode::BalancedStart:         return "INICIO EQUILIBRADO";
        case ScenarioPresetMode::Custom:                return "PERSONALIZADO";
        default:                                      return "DEFAULT 1908";
    }
}

/// Perfil efectivo de ventajas/desarrollo inicial para una nación en 1908.
struct NationSetupProfile {
    const char* tier_label_es = "MENOR";
    const char* bonus_tag_es = "Base histórica estándar";
    std::int32_t industry_tier = 0;      // 0..4 (nivel fábricas/industrialización)
    std::int32_t infra_tier = 0;         // 0..4 (ferrocarriles/puertos/fortalezas)
    std::int32_t military_tier = 0;      // 0..4 (fuerzas terrestres/navales adicionales)
    std::int32_t resource_bonus_pct = 0; // -25..+100 (%) sobre reservas y tesoro inicial
    std::int32_t morale_bonus = 0;       // -15..+15 sobre moral inicial
    bool naval_focus = false;            // Prioriza puertos/crucero/acorazado en costa
    bool alpine_fort = false;            // Prioriza fortaleza alpina en capital
    bool frontier_forts = false;         // Prioriza fortalezas fronterizas
    bool status_overridden = false;
    ai::PoliticalStatus1908 status_override = ai::PoliticalStatus1908::Monarchy;
};

/// Ajustes manuales opcionales por nación definidos en el paso extra de setup.
struct NationSetupOverride {
    bool status_overridden = false;
    ai::PoliticalStatus1908 custom_status = ai::PoliticalStatus1908::Monarchy;
    std::int8_t industry_delta = 0;     // -3..+4
    std::int8_t infra_delta = 0;        // -3..+4
    std::int8_t military_delta = 0;     // -3..+4
    std::int16_t resource_delta_pct = 0;// -50..+100
    std::int8_t morale_delta = 0;       // -15..+15

    bool is_modified() const noexcept {
        return status_overridden || industry_delta != 0 || infra_delta != 0 ||
               military_delta != 0 || resource_delta_pct != 0 || morale_delta != 0;
    }
};

/// Estado completo de configuración de escenario elegido en el asistente.
struct ScenarioSetupConfig {
    ScenarioPresetMode mode = ScenarioPresetMode::HistoricalDefault1908;
    std::array<NationSetupOverride, kMaxPoliticalNations> overrides = {};
    /// Si true, la IA de cada nación recibe una personalidad elegida al azar del
    /// pool de 7 tipos, sustituyendo por completo los defaults del escenario.
    bool randomize_personalities = false;

    void reset_all() noexcept {
        mode = ScenarioPresetMode::HistoricalDefault1908;
        overrides = {};
        randomize_personalities = false;
    }

    void reset_nation(std::uint8_t nation_id) noexcept {
        if (nation_id < overrides.size()) {
            overrides[nation_id] = NationSetupOverride{};
        }
    }

    std::size_t modified_count() const noexcept {
        std::size_t c = 0;
        for (const auto& ov : overrides) {
            if (ov.is_modified()) ++c;
        }
        return c;
    }
};

inline std::string setup_to_lower_ascii(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        const auto uc = static_cast<unsigned char>(ch);
        if (uc >= 'A' && uc <= 'Z') {
            out.push_back(static_cast<char>(uc + ('a' - 'A')));
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

inline bool name_has(const std::string& lower_name, const char* frag) noexcept {
    return lower_name.find(frag) != std::string::npos;
}

/// Perfil base histórico 1908 por nación (sin overrides manuales).
inline NationSetupProfile base_setup_profile_1908(
    const std::string& nation_name,
    ScenarioPresetMode mode) noexcept {
    NationSetupProfile p{};
    if (mode == ScenarioPresetMode::BalancedStart) {
        p.tier_label_es = "VIRGEN";
        p.bonus_tag_es = "Todas las provincias vírgenes (0 edificios), salida equilibrada";
        p.industry_tier = 0;
        p.infra_tier = 0;
        p.military_tier = 0;
        p.resource_bonus_pct = 0;
        p.morale_bonus = 0;
        return p;
    }

    // HistoricalDefault1908 (y base de Custom antes de aplicar overrides manuales).
    const std::string ln = setup_to_lower_ascii(nation_name);

    // --- Potencias industriales y militares de primer orden ---
    if (name_has(ln, "alemania") || name_has(ln, "aleman") || name_has(ln, "alemán")) {
        p.tier_label_es = "1ª POT.";
        p.bonus_tag_es = "Industria pesada, red ferroviaria, ejército y flota";
        p.industry_tier = 3;
        p.infra_tier = 3;
        p.military_tier = 3;
        p.resource_bonus_pct = 35;
        p.morale_bonus = 4;
        p.naval_focus = true;
        p.frontier_forts = true;
        return p;
    }
    if (name_has(ln, "reino unido")) {
        p.tier_label_es = "1ª POT.";
        p.bonus_tag_es = "Supremacía naval, puertos y gran industria";
        p.industry_tier = 3;
        p.infra_tier = 3;
        p.military_tier = 3;
        p.resource_bonus_pct = 45;
        p.morale_bonus = 4;
        p.naval_focus = true;
        return p;
    }
    if ((name_has(ln, "francia") || name_has(ln, "francesa")) && !name_has(ln, "argelia")) {
        p.tier_label_es = "1ª POT.";
        p.bonus_tag_es = "Fortalezas fronterizas, ferrocarril y armada";
        p.industry_tier = 2;
        p.infra_tier = 3;
        p.military_tier = 2;
        p.resource_bonus_pct = 25;
        p.morale_bonus = 3;
        p.naval_focus = true;
        p.frontier_forts = true;
        return p;
    }

    // --- Grandes potencias de segundo orden / imperios extensos ---
    if (name_has(ln, "austria") || name_has(ln, "austro")) {
        p.tier_label_es = "2ª POT.";
        p.bonus_tag_es = "Industria bohemia, fortalezas y ejército imperial";
        p.industry_tier = 2;
        p.infra_tier = 2;
        p.military_tier = 2;
        p.resource_bonus_pct = 15;
        p.morale_bonus = 1;
        p.frontier_forts = true;
        return p;
    }
    if (name_has(ln, "rusia") || name_has(ln, "ruso")) {
        p.tier_label_es = "2ª POT.";
        p.bonus_tag_es = "Gran masa terrestre e industria en desarrollo";
        p.industry_tier = 1;
        p.infra_tier = 1;
        p.military_tier = 3;
        p.resource_bonus_pct = 20;
        p.morale_bonus = 0;
        return p;
    }
    if (name_has(ln, "italia")) {
        p.tier_label_es = "2ª POT.";
        p.bonus_tag_es = "Norte industrial y flota mediterránea";
        p.industry_tier = 2;
        p.infra_tier = 2;
        p.military_tier = 2;
        p.resource_bonus_pct = 10;
        p.morale_bonus = 2;
        p.naval_focus = true;
        return p;
    }
    if (name_has(ln, "otomano")) {
        p.tier_label_es = "2ª POT.";
        p.bonus_tag_es = "Guarnición extensa, industria e infra frágiles";
        p.industry_tier = 1;
        p.infra_tier = 1;
        p.military_tier = 2;
        p.resource_bonus_pct = 0;
        p.morale_bonus = -3;
        return p;
    }

    // --- Potencias secundarias europeas / enclaves industriales ---
    if (name_has(ln, "bélgica") || name_has(ln, "belgica")) {
        p.tier_label_es = "SECUND.";
        p.bonus_tag_es = "Siderurgia densa y fuerte fronterizo";
        p.industry_tier = 2;
        p.infra_tier = 2;
        p.military_tier = 1;
        p.resource_bonus_pct = 15;
        p.morale_bonus = 2;
        p.frontier_forts = true;
        return p;
    }
    if (name_has(ln, "países bajos") || name_has(ln, "paises bajos")) {
        p.tier_label_es = "SECUND.";
        p.bonus_tag_es = "Comercio marítimo, puertos y finanzas";
        p.industry_tier = 1;
        p.infra_tier = 2;
        p.military_tier = 1;
        p.resource_bonus_pct = 18;
        p.morale_bonus = 2;
        p.naval_focus = true;
        return p;
    }
    if (name_has(ln, "suiza")) {
        p.tier_label_es = "SECUND.";
        p.bonus_tag_es = "Defensa alpina reforzada y banca sólida";
        p.industry_tier = 2;
        p.infra_tier = 2;
        p.military_tier = 1;
        p.resource_bonus_pct = 15;
        p.morale_bonus = 4;
        p.alpine_fort = true;
        return p;
    }
    if (name_has(ln, "suecia") || name_has(ln, "españa") || name_has(ln, "espana")) {
        p.tier_label_es = "SECUND.";
        p.bonus_tag_es = "Industria regional y puertos operativos";
        p.industry_tier = 1;
        p.infra_tier = 1;
        p.military_tier = 1;
        p.resource_bonus_pct = 10;
        p.morale_bonus = 1;
        p.naval_focus = name_has(ln, "espa");
        return p;
    }
    if (name_has(ln, "dinamarca") || name_has(ln, "noruega") || name_has(ln, "grecia") ||
        name_has(ln, "portugal")) {
        p.tier_label_es = "SECUND.";
        p.bonus_tag_es = "Base naval costera y guarnición básica";
        p.industry_tier = 1;
        p.infra_tier = 1;
        p.military_tier = 1;
        p.resource_bonus_pct = 5;
        p.naval_focus = true;
        return p;
    }
    if (name_has(ln, "serbia") || name_has(ln, "ruman") || name_has(ln, "bulgaria")) {
        p.tier_label_es = "BALCÁN.";
        p.bonus_tag_es = "Ejército terrestre movilizable y moral alta";
        p.industry_tier = 1;
        p.infra_tier = 1;
        p.military_tier = 1;
        p.resource_bonus_pct = 5;
        p.morale_bonus = 2;
        return p;
    }

    // --- Naciones menores, protectorados, colonias y territorios ocupados ---
    p.tier_label_es = "MENOR";
    p.bonus_tag_es = "Desarrollo básico de 1908";
    p.industry_tier = 0;
    p.infra_tier = 0;
    p.military_tier = 0;
    p.resource_bonus_pct = 0;
    p.morale_bonus = 0;
    return p;
}

/// Perfil efectivo combinando preset base + overrides manuales de esa nación.
inline NationSetupProfile effective_setup_profile(
    const ScenarioSetupConfig& cfg,
    std::uint8_t nation_id,
    const std::string& nation_name) noexcept {
    NationSetupProfile p = base_setup_profile_1908(nation_name, cfg.mode);
    if (nation_id < cfg.overrides.size()) {
        const NationSetupOverride& ov = cfg.overrides[nation_id];
        p.industry_tier = std::clamp(p.industry_tier + static_cast<std::int32_t>(ov.industry_delta), 0, 4);
        p.infra_tier = std::clamp(p.infra_tier + static_cast<std::int32_t>(ov.infra_delta), 0, 4);
        p.military_tier = std::clamp(p.military_tier + static_cast<std::int32_t>(ov.military_delta), 0, 4);
        p.resource_bonus_pct = std::clamp(p.resource_bonus_pct + static_cast<std::int32_t>(ov.resource_delta_pct), -50, 150);
        p.morale_bonus = std::clamp(p.morale_bonus + static_cast<std::int32_t>(ov.morale_delta), -20, 20);
        p.status_overridden = ov.status_overridden;
        p.status_override = ov.custom_status;
    }
    return p;
}

/// Los 8 estatus políticos seleccionables en el asistente de escenario.
inline constexpr std::array<ai::PoliticalStatus1908, 8> kSelectableStatuses1908 = {
    ai::PoliticalStatus1908::Empire,
    ai::PoliticalStatus1908::Monarchy,
    ai::PoliticalStatus1908::Republic,
    ai::PoliticalStatus1908::Colony,
    ai::PoliticalStatus1908::Protectorate,
    ai::PoliticalStatus1908::AutonomousState,
    ai::PoliticalStatus1908::Vassal,
    ai::PoliticalStatus1908::Occupied
};

struct ScenarioSetupApplySummary {
    std::uint32_t nations_configured = 0;
    std::uint32_t buildings_seeded = 0;
    std::uint32_t armies_reinforced = 0;
    std::uint32_t statuses_overridden = 0;
};

/// Aplica de forma determinista el preset y los ajustes manuales sobre una campaña recién cargada.
inline ScenarioSetupApplySummary apply_scenario_setup_1908(
    const world::WorldMap& world,
    const simulation::SimulationManager& sim,
    economy::EconomySystem& econ,
    military::MilitarySystem& mil,
    province::ProvinceManager& pm,
    HistoricalPoliticsSystem& politics,
    const ScenarioSetupConfig& cfg) noexcept {
    ScenarioSetupApplySummary out{};
    const simulation::WorldTime now = sim.current_time();
    const std::size_t n_count = world.nations.size();

    for (std::size_t n = 0; n < n_count; ++n) {
        const auto nid = static_cast<std::uint8_t>(n);
        const auto& wn = world.nations[n];
        if (wn.provinces.empty()) continue;

        const NationSetupProfile p = effective_setup_profile(cfg, nid, wn.name);
        ++out.nations_configured;

        // 1. Estatus político personalizado (opcional)
        if (p.status_overridden) {
            const PoliticalStatusEffects fx = status_effects_for(p.status_override);
            std::uint8_t suz = world::kNoNation;
            if (fx.is_dependent) {
                const auto cur_suz = politics.nation_politics(nid).suzerain_nation;
                if (cur_suz < n_count && cur_suz != nid) {
                    suz = cur_suz;
                } else {
                    // Si una nación soberana se convierte en dependiente sin metrópoli previa,
                    // usar la primera potencia soberana distinta como metrópoli de referencia.
                    for (std::size_t k = 0; k < n_count; ++k) {
                        if (k == n) continue;
                        if (!status_effects_for(politics.nation_politics(static_cast<std::uint8_t>(k)).status).is_dependent) {
                            suz = static_cast<std::uint8_t>(k);
                            break;
                        }
                    }
                }
            }
            politics.set_nation_political_status(nid, p.status_override, suz, "Configuración inicial");
            ++out.statuses_overridden;
        }

        // Identificar capital y provincias costeras propias
        std::uint16_t cap_pid = pm.nation_capital(nid);
        if (cap_pid == world::kNoProvince) {
            cap_pid = wn.provinces[0];
        }
        std::vector<std::uint16_t> coastal_pids;
        std::vector<std::uint16_t> inland_pids;
        coastal_pids.reserve(wn.provinces.size());
        inland_pids.reserve(wn.provinces.size());
        for (std::uint16_t pid : wn.provinces) {
            if (pid >= world.provinces.size()) continue;
            if (world.provinces[pid].is_coastal) coastal_pids.push_back(pid);
            else inland_pids.push_back(pid);
        }

        const std::size_t prov_n = wn.provinces.size();

        // 2. Infraestructura e industria (escalada de forma proporcional al territorio real del mapa)
        if (p.industry_tier >= 1) {
            const auto cap_fac_lvl = static_cast<std::uint8_t>(std::clamp(
                (prov_n <= 3U) ? std::min(p.industry_tier, 2) : p.industry_tier, 1, 4));
            if (pm.seed_building_direct(cap_pid, province::BuildingType::Factory, cap_fac_lvl)) {
                ++out.buildings_seeded;
            }
            if (prov_n >= 3U && pm.seed_building_direct(cap_pid, province::BuildingType::RecruitingOffice, 1)) {
                ++out.buildings_seeded;
            }
            // Provincias industriales secundarias acotadas al tamaño territorial.
            const std::size_t max_extra_fac = std::min<std::size_t>(
                static_cast<std::size_t>(std::max(0, p.industry_tier - 1)) * 2U,
                (prov_n > 1U) ? ((prov_n - 1U) / 2U) : 0U);
            std::size_t placed = 0;
            for (std::uint16_t pid : wn.provinces) {
                if (placed >= max_extra_fac) break;
                if (pid == cap_pid) continue;
                const std::uint8_t lvl = (p.industry_tier >= 3 && prov_n >= 6U && placed < 2U) ? 2U : 1U;
                if (pm.seed_building_direct(pid, province::BuildingType::Factory, lvl)) {
                    ++out.buildings_seeded;
                    ++placed;
                }
            }
        }
        if (p.industry_tier >= 2 && prov_n >= 4U) {
            if (pm.seed_building_direct(cap_pid, province::BuildingType::Barracks,
                                        static_cast<std::uint8_t>((p.industry_tier >= 3 && prov_n >= 6U) ? 2 : 1))) {
                ++out.buildings_seeded;
            }
        }

        if (p.infra_tier >= 1) {
            if (pm.seed_building_direct(cap_pid, province::BuildingType::Railroad, 1)) {
                ++out.buildings_seeded;
            }
            const std::size_t max_rails = std::min<std::size_t>(
                (p.infra_tier == 1) ? 1U : (p.infra_tier == 2) ? 3U : (p.infra_tier == 3) ? 6U : 10U,
                (prov_n > 1U) ? (prov_n / 2U) : 0U);
            std::size_t rails_placed = 0;
            for (std::uint16_t pid : wn.provinces) {
                if (rails_placed >= max_rails) break;
                if (pid == cap_pid) continue;
                if (pm.seed_building_direct(pid, province::BuildingType::Railroad, 1)) {
                    ++out.buildings_seeded;
                    ++rails_placed;
                }
            }
            // Puertos en provincias costeras (acotados al tamaño territorial para evitar bancarrota inicial).
            const std::size_t max_harbors = std::min<std::size_t>(
                p.naval_focus
                    ? static_cast<std::size_t>(std::clamp(p.infra_tier, 1, 4))
                    : static_cast<std::size_t>(std::max(0, p.infra_tier - 1)),
                (prov_n <= 4U) ? 1U : (prov_n <= 8U) ? 2U : 4U);
            for (std::size_t k = 0; k < coastal_pids.size() && k < max_harbors; ++k) {
                if (pm.seed_building_direct(coastal_pids[k], province::BuildingType::Harbor, 1)) {
                    ++out.buildings_seeded;
                }
            }
        }

        // Fortalezas históricas / alpinas / fronterizas
        if (p.alpine_fort) {
            if (pm.seed_building_direct(cap_pid, province::BuildingType::Fortress,
                                        static_cast<std::uint8_t>(std::clamp(p.infra_tier, 1, 3)))) {
                ++out.buildings_seeded;
            }
        } else if (p.frontier_forts && p.infra_tier >= 2) {
            const std::uint8_t flvl = static_cast<std::uint8_t>(p.infra_tier >= 3 ? 2 : 1);
            if (pm.seed_building_direct(cap_pid, province::BuildingType::Fortress, flvl)) {
                ++out.buildings_seeded;
            }
            for (std::size_t k = 0; k < wn.provinces.size() && k < 2U; ++k) {
                const std::uint16_t fpid = wn.provinces[k];
                if (fpid == cap_pid) continue;
                if (pm.seed_building_direct(fpid, province::BuildingType::Fortress, 1)) {
                    ++out.buildings_seeded;
                    break;
                }
            }
        } else if (p.infra_tier >= 3) {
            if (pm.seed_building_direct(cap_pid, province::BuildingType::Fortress, 1)) {
                ++out.buildings_seeded;
            }
        }

        // 3. Refuerzos militares y navales iniciales escalados a la capacidad territorial.
        if (p.military_tier >= 1) {
            const std::int32_t scale_cap = static_cast<std::int32_t>(std::clamp<std::size_t>(prov_n, 2U, 12U));
            const std::int32_t inf_qty = std::max<std::int32_t>(3, (p.military_tier * scale_cap * 2) / 3);
            std::uint32_t aid = military::kInvalidMilitaryId;
            if (mil.spawn_units_direct(nid, cap_pid, military::UnitType::Infantry, inf_qty,
                                       &aid, "Cuerpo Inicial 1908").code == core::ErrorCode::None) {
                ++out.armies_reinforced;
            }
            if (p.military_tier >= 2 && prov_n >= 3U) {
                const std::uint16_t p2 = (wn.provinces.size() > 1U && wn.provinces[1] != cap_pid)
                    ? wn.provinces[1] : cap_pid;
                const std::int32_t cav_qty = std::max<std::int32_t>(1, (p.military_tier * scale_cap) / 5);
                if (mil.spawn_units_direct(nid, p2, military::UnitType::Cavalry, cav_qty,
                                           &aid, "Caballería 1908").code == core::ErrorCode::None) {
                    ++out.armies_reinforced;
                }
                const std::int32_t art_qty = std::max<std::int32_t>(1, (p.military_tier * scale_cap) / 6);
                if (mil.spawn_units_direct(nid, cap_pid, military::UnitType::Artillery, art_qty,
                                           &aid, "Artillería Real 1908").code == core::ErrorCode::None) {
                    ++out.armies_reinforced;
                }
            }
            if (p.military_tier >= 3 && prov_n >= 6U) {
                const std::uint16_t p3 = (wn.provinces[2] != cap_pid) ? wn.provinces[2] : wn.provinces[1];
                if (mil.spawn_units_direct(nid, p3, military::UnitType::Infantry, std::min(12, scale_cap),
                                           &aid, "Ejército de Reserva 1908").code == core::ErrorCode::None) {
                    ++out.armies_reinforced;
                }
            }
            if (p.naval_focus && !coastal_pids.empty()) {
                const std::uint16_t port_pid = coastal_pids[0];
                if (pm.building_level(port_pid, province::BuildingType::Harbor) > 0U || p.infra_tier >= 1) {
                    const std::int32_t cruisers = std::clamp<std::int32_t>(
                        (prov_n <= 5U) ? 1 : p.military_tier, 1, 3);
                    if (mil.spawn_units_direct(nid, port_pid, military::UnitType::Cruiser, cruisers,
                                               &aid, "Escuadra 1908").code == core::ErrorCode::None) {
                        ++out.armies_reinforced;
                    }
                    if (p.military_tier >= 3 && prov_n >= 5U) {
                        mil.spawn_units_direct(nid, port_pid, military::UnitType::Battleship, 1,
                                               &aid, "Flota de Acorazados 1908");
                    }
                }
            }
        }

        // 4. Ventaja/ajuste porcentual sobre reservas y tesorería inicial
        if (p.resource_bonus_pct != 0) {
            if (const auto* ne = econ.nation_economy(nid)) {
                for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
                    const std::int64_t cur = ne->resources[r].stock;
                    if (cur <= 0) continue;
                    const std::int64_t scaled = std::max<std::int64_t>(
                        0, (cur * static_cast<std::int64_t>(100 + p.resource_bonus_pct)) / 100LL);
                    econ.set_nation_stock_safe(nid, static_cast<economy::ResourceId>(r), scaled);
                }
            }
        }

        // 5. Ajuste inicial de moral provincial
        if (p.morale_bonus != 0) {
            for (std::uint16_t pid : wn.provinces) {
                pm.adjust_province_morale_direct(pid, p.morale_bonus);
            }
        }
    }

    (void)now;
    pm.recompute_capital_distances();
    pm.sync_all_province_effects();
    mil.sync_all_nation_upkeep();
    return out;
}

} // namespace engine::politics

#endif // ENGINE_POLITICS_SCENARIO_SETUP_1908_HPP
