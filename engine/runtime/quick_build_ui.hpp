#ifndef ENGINE_RUNTIME_QUICK_BUILD_UI_HPP
#define ENGINE_RUNTIME_QUICK_BUILD_UI_HPP

#include <cstdint>
#include <string>

#include "engine/economy/economy_system.hpp"
#include "engine/military/military_system.hpp"
#include "engine/province/province_manager.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/world/world_types.hpp"

struct SDL_Renderer;

namespace engine::runtime {

class TooltipManager;

enum class QuickBuildTab : std::uint8_t {
    Buildings = 0,
    Land = 1,
    Naval = 2,
    Air = 3
};

enum class QuickBuildAction : std::uint8_t {
    None = 0,
    OpenCityView = 1,
    ProvinceChanged = 2,
    FeedbackSuccess = 3,
    FeedbackError = 4
};

struct QuickBuildUiState {
    bool open = false;
    QuickBuildTab tab = QuickBuildTab::Buildings;
    int scroll = 0;
    std::uint16_t province_id = world::kNoProvince;
    std::string feedback_msg;
    bool feedback_is_error = false;
    std::uint32_t feedback_ms = 0U;
};

struct QuickBuildUiContext {
    const world::WorldMap* world = nullptr;
    const simulation::SimulationManager* sim = nullptr;
    economy::EconomySystem* econ = nullptr;
    province::ProvinceManager* pm = nullptr;
    military::MilitarySystem* mil = nullptr;
    std::uint16_t* selected_province = nullptr;
    bool* map_dirty = nullptr;
    std::uint8_t player_nation_id = 0;
    bool dev_mode = false;
    TooltipManager* tooltips = nullptr;

    // Salidas hacia el bucle principal
    QuickBuildAction action_out = QuickBuildAction::None;
    std::string action_msg;
};

/// Abre el menú flotante de construcción y producción rápida sobre el mapa.
void open_quick_build_ui(
    QuickBuildUiState& ui,
    std::uint16_t province_id,
    QuickBuildTab tab = QuickBuildTab::Buildings) noexcept;

/// Cierra el menú flotante de construcción rápida.
void close_quick_build_ui(QuickBuildUiState& ui) noexcept;

/// Dibuja el menú flotante estilo Supremacy 1914 (cola superior + pestañas + lista compacta).
void render_quick_build_ui(
    SDL_Renderer* renderer,
    const QuickBuildUiState& ui,
    const QuickBuildUiContext& ctx,
    int ox,
    int oy,
    int mouse_lx,
    int mouse_ly) noexcept;

/// Procesa clics dentro (o en las flechas laterales) del menú. Devuelve true si consumió el clic.
bool handle_quick_build_ui_click(
    QuickBuildUiState& ui,
    QuickBuildUiContext& ctx,
    int lx,
    int ly) noexcept;

/// Procesa desplazamiento con la rueda del ratón dentro del menú.
void handle_quick_build_ui_wheel(
    QuickBuildUiState& ui,
    const QuickBuildUiContext& ctx,
    int wheel_y) noexcept;

} // namespace engine::runtime

#endif // ENGINE_RUNTIME_QUICK_BUILD_UI_HPP
