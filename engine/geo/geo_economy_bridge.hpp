#ifndef ENGINE_GEO_GEO_ECONOMY_BRIDGE_HPP
#define ENGINE_GEO_GEO_ECONOMY_BRIDGE_HPP

#include <vector>

#include "engine/core/error.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/economy/economy_types.hpp"
#include "engine/geo/geo_projector.hpp"
#include "engine/geo/geo_types.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/world/world_types.hpp"

namespace engine::geo {

/// Traduce métricas estadísticas y de recursos reales de un escenario a parámetros de
/// producción/consumo por provincia del `EconomySystem` sin modificar jamás los datos reales.
core::Error initialize_real_world_economy(
    const RealScenarioPeriod& period,
    const RealMapContext& ctx,
    const world::WorldMap& world,
    const RealToGameEconomyScale& scale,
    simulation::SimulationManager& sim,
    economy::EconomySystem& out_econ) noexcept;

} // namespace engine::geo

#endif // ENGINE_GEO_GEO_ECONOMY_BRIDGE_HPP
