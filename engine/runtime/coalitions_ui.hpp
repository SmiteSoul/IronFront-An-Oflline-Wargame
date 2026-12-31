#ifndef ENGINE_RUNTIME_COALITIONS_UI_HPP
#define ENGINE_RUNTIME_COALITIONS_UI_HPP

#include <cstdint>

#include "engine/simulation/simulation_manager.hpp"
#include "engine/victory/coalition_victory_system.hpp"
#include "engine/world/world_types.hpp"

struct SDL_Renderer;

namespace engine::runtime {

class TooltipManager;

enum class CoalitionsUiTab : std::uint8_t {
    MyCoalition = 0, // Mi coalición o formulario para crear una
    All = 1,         // Todas las coaliciones activas
    Ranking = 2,     // Clasificación global / Índice de Poder con desglose
    Invitations = 3  // Invitaciones pendientes
};

struct CoalitionsUiState {
    CoalitionsUiTab tab = CoalitionsUiTab::MyCoalition;
    int name_preset_idx = 0;
    std::uint8_t invite_target_nation = 1;
    std::uint8_t coord_target_nation = 1;
    int scroll_row = 0;
    char status_msg[112] = {};
};

struct CoalitionsUiContext {
    const world::WorldMap* world = nullptr;
    const simulation::SimulationManager* sim = nullptr;
    victory::CoalitionVictorySystem* victory = nullptr;
    std::uint8_t player_nation_id = 0;
    bool* close_requested = nullptr;
    bool* open_diplomacy_requested = nullptr;
    TooltipManager* tooltips = nullptr;
};

void handle_coalitions_ui_click(
    CoalitionsUiState& ui,
    CoalitionsUiContext& ctx,
    int lx,
    int ly) noexcept;

void handle_coalitions_ui_wheel(
    CoalitionsUiState& ui,
    int wheel_y) noexcept;

void render_coalitions_ui(
    SDL_Renderer* renderer,
    const CoalitionsUiState& ui,
    const CoalitionsUiContext& ctx,
    int ox,
    int oy,
    int mouse_lx,
    int mouse_ly) noexcept;

} // namespace engine::runtime

#endif // ENGINE_RUNTIME_COALITIONS_UI_HPP
