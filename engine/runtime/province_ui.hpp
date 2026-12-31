#ifndef ENGINE_RUNTIME_PROVINCE_UI_HPP
#define ENGINE_RUNTIME_PROVINCE_UI_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "engine/economy/economy_system.hpp"
#include "engine/military/military_system.hpp"
#include "engine/province/iso_city_renderer.hpp"
#include "engine/province/province_manager.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/world/world_types.hpp"

struct SDL_Renderer;

namespace engine::runtime {

class TooltipManager;

enum class ScreenMode : std::uint8_t {
    StrategicMap = 0,
    ProvinceCity = 1,
    ProvinceList = 2,
    WorldMarket = 3,
    Newspaper = 4,
    Help = 5,
    Economy = 6,
    Diplomacy = 7,
    Coalitions = 8,
    Intelligence = 9,
    ArmyDetails = 10,
    Generals = 11
};

enum class CityLeftTab : std::uint8_t {
    General = 0,
    Economy = 1,
    Military = 2,
    Queue = 3
};

enum class ProvinceSortKey : std::uint8_t {
    Name = 0,
    Morale = 1,
    Production = 2,
    Tax = 3,
    Buildings = 4,
    Garrison = 5,
    Works = 6
};

struct ProvinceUiState {
    ScreenMode screen = ScreenMode::StrategicMap;
    CityLeftTab left_tab = CityLeftTab::General;
    std::uint8_t selected_parcel = 0;
    std::uint8_t hovered_parcel = 0xFFU;
    province::IsoCamera iso_cam = {256, 46, 448, 442, 1, 0.0f, 0.0f};
    bool iso_dragging = false;
    int iso_drag_x = 0;
    int iso_drag_y = 0;
    int mil_recruit_page = 0;
    int build_list_page = 0;
    std::uint64_t anim_tick = 0ULL;

    // Lista masiva de provincias y visor global de colas
    bool list_all_world = false;
    bool list_show_queues = false;
    std::uint8_t queue_filter = 0U; // 0 = todas, 1 = edificios, 2 = unidades
    int queue_page = 0;
    bool filter_occupied_only = false;
    std::uint8_t filter_res = 0xFFU; // 0xFF = todos, 0..7 = ResourceId
    bool ctrl_held = false;
    std::vector<std::uint16_t> multi_selected;
    ProvinceSortKey sort_key = ProvinceSortKey::Name;
    bool sort_desc = false;
    int list_page = 0;

    std::string feedback_msg;
    bool feedback_is_error = false;
    double feedback_timer = 0.0;
};

struct ProvinceUiContext {
    world::WorldMap* world = nullptr;
    simulation::SimulationManager* sim = nullptr;
    economy::EconomySystem* econ = nullptr;
    military::MilitarySystem* mil = nullptr;
    province::ProvinceManager* pm = nullptr;
    province::IsoCityRenderer* iso = nullptr;
    std::uint8_t player_nation_id = 0;
    bool dev_mode = false;
    std::uint8_t* selected_nation = nullptr;
    std::uint16_t* selected_province = nullptr;
    bool* map_dirty = nullptr;
    TooltipManager* tooltips = nullptr;
};

/// Gestiona clic izquierdo en vistas ProvinceCity y ProvinceList.
void handle_province_ui_click(
    ProvinceUiState& ui,
    ProvinceUiContext& ctx,
    int lx,
    int ly) noexcept;

/// Actualiza hover isométrico al mover el ratón dentro del viewport central.
void update_province_ui_hover(
    ProvinceUiState& ui,
    const ProvinceUiContext& ctx,
    int lx,
    int ly) noexcept;

/// Rueda de ratón (zoom isométrico o paginación de lista).
void handle_province_ui_wheel(
    ProvinceUiState& ui,
    int wheel_y) noexcept;

/// Renderiza la pantalla completa correspondiente (ProvinceCity o ProvinceList).
void render_province_ui(
    SDL_Renderer* renderer,
    const ProvinceUiState& ui,
    const ProvinceUiContext& ctx,
    int ox,
    int oy,
    int mouse_lx = -1,
    int mouse_ly = -1) noexcept;

} // namespace engine::runtime

#endif // ENGINE_RUNTIME_PROVINCE_UI_HPP
