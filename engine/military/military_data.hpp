#ifndef ENGINE_MILITARY_MILITARY_DATA_HPP
#define ENGINE_MILITARY_MILITARY_DATA_HPP

#include <vector>

#include "engine/geo/geo_projector.hpp"
#include "engine/geo/geo_types.hpp"
#include "engine/military/military_types.hpp"
#include "engine/world/world_types.hpp"

namespace engine::military {

/// Construye la tabla configurable inicial de las 11 categorías de unidades
/// y los 7 modificadores de terreno con valores equilibrados y documentados.
MilitaryConfig make_default_military_config() noexcept;

/// Consulta segura de definición de unidad a partir de MilitaryConfig.
inline const UnitDefinition& unit_def(const MilitaryConfig& cfg, UnitType type) noexcept {
    const auto idx = static_cast<std::size_t>(type);
    return (idx < kUnitTypeCount) ? cfg.units[idx] : cfg.units[0];
}

/// Consulta segura de modificadores de terreno a partir de MilitaryConfig.
inline const TerrainModifier& terrain_mod(const MilitaryConfig& cfg, TerrainType type) noexcept {
    const auto idx = static_cast<std::size_t>(type);
    return (idx < kTerrainTypeCount) ? cfg.terrains[idx] : cfg.terrains[0];
}

/// Construye el perfil de terreno militar por provincia:
/// - En Modo Procedural: deriva llanuras, bosques, montañas, costas e islas de los datos reales generados.
/// - En Modo Mundo Real: usa únicamente costa, islas, ríos reales y cobertura forestal/urbana
///   cuando el dato existe en las fuentes (nunca inventa relieve o montañas inexistentes).
void build_province_terrain_profile(
    const world::WorldMap& world,
    const geo::RealScenarioPeriod* real_period,
    const geo::RealMapContext* real_ctx,
    std::vector<ProvinceTerrainInfo>& out_profile) noexcept;

/// Combina modificadores porcentuales de todas las banderas activas en la provincia.
TerrainModifier compute_combined_terrain_modifier(
    const MilitaryConfig& cfg,
    const ProvinceTerrainInfo& info) noexcept;

} // namespace engine::military

#endif // ENGINE_MILITARY_MILITARY_DATA_HPP
