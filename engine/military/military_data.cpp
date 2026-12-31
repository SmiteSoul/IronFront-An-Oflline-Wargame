#include "engine/military/military_data.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace engine::military {

MilitaryConfig make_default_military_config() noexcept {
    MilitaryConfig cfg = {};

    // =========================================================================
    // Tabla inicial configurable de unidades (referencia: docs/sistema_militar.md
    // y doctrina recopilada de armas combinadas). Todos los valores son
    // parámetros de equilibrio iniciales y pueden ajustarse por datos.
    // Orden costes/mantenimiento: [Grano, Pesca, Madera, Hierro, Carbón, Petróleo, Gas, Dinero]
    // =========================================================================

    // --- TERRESTRES ---
    cfg.units[static_cast<std::size_t>(UnitType::Infantry)] = UnitDefinition{
        UnitType::Infantry, UnitDomain::Land,
        "Infantería", "INF",
        "Fuerza base de ocupación, defensa y absorción de daño en frente.",
        false, false,
        100, // max_hp
        12,  // attack
        15,  // defense
        3.27f, // 36 km/h escala operativa (Supremacy 1914 canónico)
        0,   // alcance
        0, 0,
        57600, // 16 h simple / 8 h doble recurso (mitad del canónico 1x, a moral 100%)
        0, 1, // transport_capacity, cargo_weight
        {10, 0, 4, 4, 0, 0, 0, 20},
        {1, 0, 0, 0, 0, 0, 0, 1}
    };

    cfg.units[static_cast<std::size_t>(UnitType::Cavalry)] = UnitDefinition{
        UnitType::Cavalry, UnitDomain::Land,
        "Caballería", "CAB",
        "Unidad móvil ofensiva para flanqueo y explotación temprana.",
        false, false,
        110,
        22,
        12,
        4.36f, // 48 km/h (Supremacy 1914 canónico)
        0,
        0, 0,
        86400, // 24 h / 1 d base (mitad del canónico 1x)
        0, 2, // Caballería ocupa 2 espacios de carga
        {14, 4, 6, 4, 0, 0, 0, 35},
        {1, 1, 0, 0, 0, 0, 0, 2}
    };

    cfg.units[static_cast<std::size_t>(UnitType::Artillery)] = UnitDefinition{
        UnitType::Artillery, UnitDomain::Land,
        "Artillería", "ART",
        "Apoyo pesado con fuego indirecto a distancia sobre provincias vecinas.",
        true, false,
        90,
        28,
        10,
        2.27f, // 25 km/h (Supremacy 1914 canónico)
        1, // Alcance 1 salto provincial
        0, 0,
        172800, // 48 h / 2 d en Fábrica Nv 1 (mitad del canónico)
        0, 2, // Artillería ocupa 2 espacios de carga
        {4, 2, 12, 16, 4, 2, 2, 50},
        {1, 0, 0, 0, 1, 1, 0, 3}
    };

    cfg.units[static_cast<std::size_t>(UnitType::ArmoredCar)] = UnitDefinition{
        UnitType::ArmoredCar, UnitDomain::Land,
        "Vehículo blindado", "BLI",
        "Reconocimiento rápido y defensa móvil ligera contra infantería.",
        true, false,
        130,
        18,
        24,
        6.55f, // 72 km/h (Supremacy 1914 canónico)
        0,
        0, 0,
        86400, // 24 h / 1 d ref. Fábrica Nv 1 (mitad del canónico)
        0, 2, // Blindado ocupa 2 espacios de carga
        {3, 1, 6, 18, 4, 4, 2, 55},
        {0, 0, 0, 0, 0, 1, 0, 2}
    };

    cfg.units[static_cast<std::size_t>(UnitType::Tank)] = UnitDefinition{
        UnitType::Tank, UnitDomain::Land,
        "Tanque", "TAN",
        "Ruptura acorazada pesada de alta resistencia y potencia ofensiva.",
        true, false,
        220,
        42,
        36,
        2.73f, // 30 km/h (Supremacy 1914 canónico)
        0,
        0, 0,
        129600, // 36 h / 1.5 d base (mitad del canónico)
        0, 4, // Tanque pesado ocupa 4 espacios de carga
        {4, 2, 8, 32, 8, 10, 4, 95},
        {1, 0, 0, 1, 1, 1, 0, 4}
    };

    // --- NAVALES ---
    cfg.units[static_cast<std::size_t>(UnitType::Transport)] = UnitDefinition{
        UnitType::Transport, UnitDomain::Naval,
        "Transporte", "TRP",
        "Buque de traslado marítimo costero y logística anfibia ligera.",
        true, true,
        80,
        2,
        4,
        1.91f, // 21 km/h convoy marítimo (Supremacy 1914 canónico)
        0,
        0, 0,
        10800, // 3 h (mitad del valor previo; exclusivo Iron Front)
        8, 0, // Cada buque de transporte aporta 8 espacios de carga
        {2, 2, 16, 10, 6, 2, 0, 35},
        {0, 0, 0, 0, 1, 0, 0, 2}
    };

    cfg.units[static_cast<std::size_t>(UnitType::Submarine)] = UnitDefinition{
        UnitType::Submarine, UnitDomain::Naval,
        "Submarino", "SUB",
        "Unidad naval furtiva orientada a emboscadas contra convoyes y buques.",
        true, true,
        140,
        32,
        18,
        2.73f, // 30 km/h (Supremacy 1914 canónico)
        0,
        0, 0,
        129600, // 36 h / 1.5 d en Fábrica Nv 1 (mitad del canónico)
        0, 0, // No transporta tropas
        {2, 2, 6, 24, 6, 8, 2, 70},
        {0, 0, 0, 0, 1, 1, 0, 3}
    };

    cfg.units[static_cast<std::size_t>(UnitType::Cruiser)] = UnitDefinition{
        UnitType::Cruiser, UnitDomain::Naval,
        "Crucero", "CRU",
        "Escolta naval rápida con capacidad antiaérea y antisubmarina.",
        true, true,
        200,
        36,
        32,
        3.64f, // 40 km/h (Supremacy 1914 canónico)
        1, // Bombardeo costero a 1 salto
        35, // Bono AA
        30, // Bono ASW
        172800, // 48 h / 2 d ref. Fábrica Nv 1 (mitad del canónico)
        0, 0,
        {3, 3, 14, 30, 10, 8, 3, 90},
        {0, 0, 0, 0, 1, 1, 1, 4}
    };

    cfg.units[static_cast<std::size_t>(UnitType::Battleship)] = UnitDefinition{
        UnitType::Battleship, UnitDomain::Naval,
        "Acorazado", "ACO",
        "Buque capital pesado de dominio naval y bombardeo costero severo.",
        true, true,
        320,
        56,
        48,
        2.73f, // 30 km/h (Supremacy 1914 canónico)
        1, // Alcance costero
        15,
        10,
        172800, // 48 h / 2 d en Fábrica Nv 3 (mitad del canónico)
        0, 0,
        {4, 4, 22, 52, 18, 16, 5, 140},
        {0, 1, 0, 1, 2, 2, 1, 7}
    };

    // --- AÉREAS ---
    cfg.units[static_cast<std::size_t>(UnitType::Fighter)] = UnitDefinition{
        UnitType::Fighter, UnitDomain::Air,
        "Caza", "CAZ",
        "Superioridad aérea, escolta e interceptación rápida de bombarderos.",
        true, false,
        95,
        24,
        22,
        19.64f, // 216 km/h (Supremacy 1914 canónico)
        1, // Alcance táctico rápido
        45, // Ventaja contra otras aeronaves
        0,
        129600, // 36 h / 1.5 d en Fábrica Nv 2 (mitad del canónico)
        0, 0,
        {2, 2, 14, 12, 4, 8, 2, 65},
        {0, 0, 0, 0, 0, 1, 0, 3}
    };

    cfg.units[static_cast<std::size_t>(UnitType::Bomber)] = UnitDefinition{
        UnitType::Bomber, UnitDomain::Air,
        "Bombardero", "BOM",
        "Ataque aéreo estratégico a distancia contra tropas terrestres y buques.",
        true, false,
        120,
        40,
        14,
        13.09f, // 144 km/h (Supremacy 1914 canónico)
        1,
        0,
        0,
        144000, // 40 h ref. Fábrica Nv 2 (mitad del canónico)
        0, 0,
        {2, 2, 20, 18, 6, 12, 4, 95},
        {0, 0, 0, 0, 1, 2, 0, 5}
    };

    // --- ESPECIALIZADAS HISTÓRICAS ---
    // Cañón ferroviario: desbloqueado en el Día 22 de campaña;
    // exige vía férrea operativa para desplazarse y no puede embarcarse.
    cfg.units[static_cast<std::size_t>(UnitType::RailroadGun)] = UnitDefinition{
        UnitType::RailroadGun, UnitDomain::Land,
        "Cañón ferroviario", "CFR",
        "Artillería de asedio superpesada (Día 22+). Solo circula por ferrocarril y alcanza 2 saltos.",
        true, false,
        180,
        68,
        14,
        1.36f, // 15 km/h sobre ferrocarril (Supremacy 1914 canónico; sin multiplicador extra de riel)
        2, // Alcance largo de asedio ferroviario (2 saltos)
        0, 0,
        172800, // 48 h / 2 d en Fábrica Nv 3 (mitad del canónico)
        0, 0,  // No embarcable en transportes navales
        {0, 0, 10, 60, 26, 8, 6, 180},
        {0, 0, 0, 1, 2, 1, 0, 7}
    };

    // Globo cautivo de observación: desbloqueado en el Día 4 de campaña.
    // Sin ataque ofensivo; revela tropas en 300 km, mejora la artillería amiga y aporta defensa antiaérea.
    cfg.units[static_cast<std::size_t>(UnitType::ObservationBalloon)] = UnitDefinition{
        UnitType::ObservationBalloon, UnitDomain::Air,
        "Globo de observación", "GLO",
        "Reconocimiento cautivo (Día 4+). Detecta fuerzas en 300 km, corrige tiro de artillería y defiende contra aviones.",
        false, false,
        80,
        0,
        12,
        1.91f, // 21 km/h (Supremacy 1914 canónico)
        1, // Radio de observación (no bombardea)
        40, 0, // Defensa antiaérea pasiva (+40%)
        172800, // 48 h / 2 d en Fábrica Nv 1 (mitad del canónico)
        0, 1, // Embarcable en transportes (peso 1) para cruzar estrechos como Gibraltar
        {0, 0, 12, 4, 2, 0, 6, 40},
        {0, 0, 0, 0, 0, 0, 1, 1}
    };

    // =========================================================================
    // Modificadores porcentuales por terreno (100 = neutral).
    // =========================================================================
    cfg.terrains[static_cast<std::size_t>(TerrainType::Plains)] = {
        TerrainType::Plains, 100, 100, 100, 100
    };
    cfg.terrains[static_cast<std::size_t>(TerrainType::Forest)] = {
        TerrainType::Forest, 76, 92, 122, 118
    };
    cfg.terrains[static_cast<std::size_t>(TerrainType::Mountains)] = {
        TerrainType::Mountains, 52, 80, 140, 130
    };
    cfg.terrains[static_cast<std::size_t>(TerrainType::RiverCrossing)] = {
        TerrainType::RiverCrossing, 80, 90, 116, 105
    };
    cfg.terrains[static_cast<std::size_t>(TerrainType::Coast)] = {
        TerrainType::Coast, 95, 96, 108, 100
    };
    cfg.terrains[static_cast<std::size_t>(TerrainType::Urban)] = {
        TerrainType::Urban, 88, 88, 130, 120
    };
    cfg.terrains[static_cast<std::size_t>(TerrainType::Island)] = {
        TerrainType::Island, 78, 88, 125, 112
    };

    return cfg;
}

void build_province_terrain_profile(
    const world::WorldMap& world,
    const geo::RealScenarioPeriod* real_period,
    const geo::RealMapContext* real_ctx,
    std::vector<ProvinceTerrainInfo>& out_profile) noexcept {
    out_profile.clear();
    out_profile.resize(world.provinces.size());
    if (world.provinces.empty()) {
        return;
    }

    // Identificar masa continental principal para detectar territorios insulares.
    std::unordered_map<std::uint16_t, std::uint64_t> landmass_area;
    std::uint16_t main_landmass = 0;
    std::uint64_t max_area = 0;
    for (const world::Province& p : world.provinces) {
        if (p.landmass_id == 0U) continue;
        std::uint64_t& a = landmass_area[p.landmass_id];
        a += static_cast<std::uint64_t>(p.area_pixels);
        if (a > max_area) {
            max_area = a;
            main_landmass = p.landmass_id;
        }
    }

    const bool is_real_mode = (real_period != nullptr && real_ctx != nullptr);

    // En modo real, precalcular presencia real de ríos sobre cada provincia usando
    // las coordenadas proyectadas en real_ctx->rivers (sin inventar ríos).
    std::vector<bool> real_has_river(world.provinces.size(), false);
    if (is_real_mode) {
        for (const geo::ProjectedRiverLine& rl : real_ctx->rivers) {
            for (const auto& pt : rl.points) {
                const std::uint16_t pid = world.province_at(pt.first, pt.second);
                if (pid < real_has_river.size()) {
                    real_has_river[pid] = true;
                }
            }
        }
    }

    for (std::size_t i = 0; i < world.provinces.size(); ++i) {
        const world::Province& p = world.provinces[i];
        ProvinceTerrainInfo info = {};
        info.province_id = p.id;
        info.flags = kTerrainPlains;
        info.primary_terrain = TerrainType::Plains;

        if (p.is_coastal) {
            info.flags |= kTerrainCoast;
        }
        if (main_landmass != 0U && p.landmass_id != 0U && p.landmass_id != main_landmass &&
            landmass_area.size() > 1U) {
            info.flags |= kTerrainIsland;
        }

        if (is_real_mode) {
            if (real_has_river[i]) {
                info.flags |= kTerrainRiver;
            }
            const geo::RealProvinceBinding* bind = real_ctx->find_binding(p.id);
            const geo::GeoRegion* reg = nullptr;
            if (bind != nullptr) {
                for (const geo::GeoRegion& r : real_period->regions) {
                    if (r.id == bind->source_region_id) {
                        reg = &r;
                        break;
                    }
                }
            }
            if (reg != nullptr) {
                const auto& area_st = reg->stat(geo::RegionalStatIndex::AreaKm2);
                const auto& forest_st = reg->stat(geo::RegionalStatIndex::ForestKm2);
                const auto& urban_st = reg->stat(geo::RegionalStatIndex::UrbanKm2);
                const auto& dens_st = reg->stat(geo::RegionalStatIndex::PopDensityKm2);

                // Solo marcar Bosque/Urbano cuando las fuentes verificadas reportan el dato real.
                if (area_st.known && area_st.value > 1.0 && forest_st.known) {
                    info.has_verified_forest = true;
                    if ((forest_st.value / area_st.value) >= 0.30) {
                        info.flags |= kTerrainForest;
                    }
                }
                if (area_st.known && area_st.value > 1.0 && urban_st.known) {
                    info.has_verified_urban = true;
                    if ((urban_st.value / area_st.value) >= 0.14) {
                        info.flags |= kTerrainUrban;
                    }
                } else if (dens_st.known && dens_st.value >= 1200.0) {
                    // Ciudades-Estado / distritos urbanos densos según Destatis VG250-EW
                    info.has_verified_urban = true;
                    info.flags |= kTerrainUrban;
                }
            }
            double elev_sum = 0.0;
            double peak_elev = 0.0;
            std::uint64_t samples = 0;
            if (!world.elevation.empty() && !world.province_map.empty() &&
                world.width > 0 && world.height > 0) {
                const int x0 = std::clamp(p.min_x, 0, world.width - 1);
                const int x1 = std::clamp(p.max_x, 0, world.width - 1);
                const int y0 = std::clamp(p.min_y, 0, world.height - 1);
                const int y1 = std::clamp(p.max_y, 0, world.height - 1);
                for (int y = y0; y <= y1; y += 2) {
                    const std::size_t row = static_cast<std::size_t>(y) * static_cast<std::size_t>(world.width);
                    for (int x = x0; x <= x1; x += 2) {
                        if (world.province_map[row + static_cast<std::size_t>(x)] == p.id) {
                            const double e = static_cast<double>(world.elevation[row + static_cast<std::size_t>(x)]);
                            elev_sum += e;
                            if (e > peak_elev) {
                                peak_elev = e;
                            }
                            ++samples;
                        }
                    }
                }
            }
            if (samples > 0U) {
                info.has_verified_relief = true;
                const double mean_elev = elev_sum / static_cast<double>(samples);
                if (mean_elev >= 0.65 || peak_elev >= 0.74) {
                    info.flags |= kTerrainMountains;
                }
            }

            // Prioridad visual/táctica para el terreno principal a partir de datos verificados y relieve.
            if ((info.flags & kTerrainUrban) != 0U) {
                info.primary_terrain = TerrainType::Urban;
            } else if ((info.flags & kTerrainMountains) != 0U) {
                info.primary_terrain = TerrainType::Mountains;
            } else if ((info.flags & kTerrainForest) != 0U) {
                info.primary_terrain = TerrainType::Forest;
            } else if ((info.flags & kTerrainIsland) != 0U) {
                info.primary_terrain = TerrainType::Island;
            } else if ((info.flags & kTerrainCoast) != 0U) {
                info.primary_terrain = TerrainType::Coast;
            } else if ((info.flags & kTerrainRiver) != 0U) {
                info.primary_terrain = TerrainType::RiverCrossing;
            } else {
                info.primary_terrain = TerrainType::Plains;
            }
        } else {
            // Modo Procedural: derivar relieve real directamente de world.elevation y coordenadas.
            info.has_verified_relief = true;
            info.has_verified_forest = true;
            info.has_verified_urban = true;

            double elev_sum = 0.0;
            std::uint64_t samples = 0;
            if (!world.elevation.empty() && !world.province_map.empty() &&
                world.width > 0 && world.height > 0) {
                const int x0 = std::clamp(p.min_x, 0, world.width - 1);
                const int x1 = std::clamp(p.max_x, 0, world.width - 1);
                const int y0 = std::clamp(p.min_y, 0, world.height - 1);
                const int y1 = std::clamp(p.max_y, 0, world.height - 1);
                for (int y = y0; y <= y1; y += 2) {
                    const std::size_t row = static_cast<std::size_t>(y) * static_cast<std::size_t>(world.width);
                    for (int x = x0; x <= x1; x += 2) {
                        if (world.province_map[row + static_cast<std::size_t>(x)] == p.id) {
                            elev_sum += static_cast<double>(world.elevation[row + static_cast<std::size_t>(x)]);
                            ++samples;
                        }
                    }
                }
            }
            const double mean_elev = (samples > 0U) ? (elev_sum / static_cast<double>(samples)) : 0.55;

            if (mean_elev >= 0.72) {
                info.flags |= kTerrainMountains;
                info.primary_terrain = TerrainType::Mountains;
            } else if (mean_elev >= 0.60 && !p.is_coastal) {
                info.flags |= kTerrainForest;
                info.primary_terrain = TerrainType::Forest;
            } else if ((info.flags & kTerrainIsland) != 0U) {
                info.primary_terrain = TerrainType::Island;
            } else if (p.is_coastal && p.area_pixels < 1800U) {
                info.flags |= kTerrainUrban;
                info.primary_terrain = TerrainType::Urban;
            } else if (p.is_coastal) {
                info.primary_terrain = TerrainType::Coast;
            } else if ((p.id % 5U) == 2U) {
                info.flags |= kTerrainRiver;
                info.primary_terrain = TerrainType::RiverCrossing;
            } else {
                info.primary_terrain = TerrainType::Plains;
            }
        }

        out_profile[i] = info;
    }
}

TerrainModifier compute_combined_terrain_modifier(
    const MilitaryConfig& cfg,
    const ProvinceTerrainInfo& info) noexcept {
    TerrainModifier out = {};
    out.type = info.primary_terrain;
    out.land_speed_pct = 100;
    out.attacker_power_pct = 100;
    out.defender_power_pct = 100;
    out.ranged_defense_pct = 100;

    // Multiplicación compuesta con límites seguros para evitar extremos irreales.
    auto apply_flag = [&](std::uint8_t flag, TerrainType tt) {
        if ((info.flags & flag) == 0U) return;
        const TerrainModifier& m = terrain_mod(cfg, tt);
        out.land_speed_pct = (out.land_speed_pct * m.land_speed_pct) / 100;
        out.attacker_power_pct = (out.attacker_power_pct * m.attacker_power_pct) / 100;
        out.defender_power_pct = (out.defender_power_pct * m.defender_power_pct) / 100;
        out.ranged_defense_pct = (out.ranged_defense_pct * m.ranged_defense_pct) / 100;
    };

    apply_flag(kTerrainForest, TerrainType::Forest);
    apply_flag(kTerrainMountains, TerrainType::Mountains);
    apply_flag(kTerrainRiver, TerrainType::RiverCrossing);
    apply_flag(kTerrainCoast, TerrainType::Coast);
    apply_flag(kTerrainUrban, TerrainType::Urban);
    apply_flag(kTerrainIsland, TerrainType::Island);

    out.land_speed_pct = std::clamp<std::int32_t>(out.land_speed_pct, 35, 120);
    out.attacker_power_pct = std::clamp<std::int32_t>(out.attacker_power_pct, 60, 120);
    out.defender_power_pct = std::clamp<std::int32_t>(out.defender_power_pct, 85, 165);
    out.ranged_defense_pct = std::clamp<std::int32_t>(out.ranged_defense_pct, 90, 150);
    return out;
}

} // namespace engine::military
