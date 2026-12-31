#ifndef ENGINE_RUNTIME_ARMY_UI_HPP
#define ENGINE_RUNTIME_ARMY_UI_HPP

#include <array>
#include <cstdint>
#include <vector>

#include "engine/military/military_system.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/world/world_types.hpp"

struct SDL_Renderer;

namespace engine::runtime {

class TooltipManager;

enum class ArmyUiTab : std::uint8_t {
    Details = 0, // Composición completa y órdenes operativas del regimiento
    Split = 1,   // División exacta por tipo y cantidad de unidades
    Merge = 2    // Fusión selectiva de regimientos amigos en la misma provincia o multiselección
};

enum class ArmyUiAction : std::uint8_t {
    None = 0,
    StartMove = 1,
    StartAttack = 2,
    StartAttackMove = 3,
    StartWaypoint = 4,
    OpenProvinceCity = 5,
    CenterOnArmy = 6,
    StartAirPatrol = 7,
    StartAirIntercept = 8,
    StartDisembark = 9
};

struct ArmyUiState {
    ArmyUiTab tab = ArmyUiTab::Details;
    std::uint32_t last_army_id = military::kInvalidMilitaryId;
    std::array<std::int32_t, 32> split_counts = {}; // Cantidad exacta a separar por fila de UnitGroup
    std::vector<std::uint32_t> merge_checked;       // IDs explícitos de regimientos marcados para fusionar
    int scroll_row = 0;
    char status_msg[112] = {};
};

struct ArmyUiContext {
    const world::WorldMap* world = nullptr;
    const simulation::SimulationManager* sim = nullptr;
    military::MilitarySystem* mil = nullptr;
    std::uint8_t player_nation_id = 0;
    std::uint32_t* selected_army_id = nullptr;
    std::vector<std::uint32_t>* multi_sel_armies = nullptr;
    bool dev_mode = false;
    bool* close_requested = nullptr;
    ArmyUiAction* action_out = nullptr;
    TooltipManager* tooltips = nullptr;
};

void reset_army_split_selection(ArmyUiState& ui, std::uint32_t army_id) noexcept;

void handle_army_ui_click(
    ArmyUiState& ui,
    ArmyUiContext& ctx,
    int lx,
    int ly) noexcept;

void handle_army_ui_wheel(
    ArmyUiState& ui,
    int wheel_y) noexcept;

void render_army_ui(
    SDL_Renderer* renderer,
    const ArmyUiState& ui,
    const ArmyUiContext& ctx,
    int ox,
    int oy,
    int mouse_lx,
    int mouse_ly) noexcept;

} // namespace engine::runtime

#endif // ENGINE_RUNTIME_ARMY_UI_HPP
