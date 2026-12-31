#ifndef ENGINE_RUNTIME_GENERALS_UI_HPP
#define ENGINE_RUNTIME_GENERALS_UI_HPP

#include <cstdint>

#include "engine/military/generals_data.hpp"
#include "engine/military/military_system.hpp"
#include "engine/province/province_manager.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/world/world_types.hpp"

struct SDL_Renderer;

namespace engine::runtime {

class TooltipManager;

struct GeneralsUiState {
    std::uint16_t selected_general_id = military::kInvalidGeneralId;
    int scroll_row = 0;
    char status_msg[128] = {};
};

struct GeneralsUiContext {
    world::WorldMap* world = nullptr;
    military::MilitarySystem* mil = nullptr;
    province::ProvinceManager* pm = nullptr;
    simulation::SimulationManager* sim = nullptr;
    std::uint8_t player_nation_id = world::kNoNation;
    TooltipManager* tooltips = nullptr;
    bool* close_requested = nullptr;
    bool* start_deploy_target_requested = nullptr;
    std::uint16_t* deploy_general_id_out = nullptr;
    std::uint32_t* focus_army_id_out = nullptr;
    float* center_x_out = nullptr;
    float* center_y_out = nullptr;
    bool* center_requested_out = nullptr;
};

/// Dibuja el retrato pixel-art histórico de un general a cualquier tamaño cuadrado (14..80 px).
void draw_general_portrait_pixel(
    SDL_Renderer* renderer,
    int x,
    int y,
    int size,
    const military::GeneralSpec& spec,
    std::uint8_t border_r = 218U,
    std::uint8_t border_g = 184U,
    std::uint8_t border_b = 98U) noexcept;

void handle_generals_ui_wheel(GeneralsUiState& ui, int wheel_y) noexcept;

void handle_generals_ui_click(
    GeneralsUiState& ui,
    GeneralsUiContext& ctx,
    int lx,
    int ly) noexcept;

void render_generals_ui(
    SDL_Renderer* renderer,
    GeneralsUiState& ui,
    GeneralsUiContext& ctx,
    int ox,
    int oy,
    int mouse_lx,
    int mouse_ly) noexcept;

} // namespace engine::runtime

#endif // ENGINE_RUNTIME_GENERALS_UI_HPP
