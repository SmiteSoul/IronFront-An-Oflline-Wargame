#ifndef ENGINE_RUNTIME_NEWSPAPER_UI_HPP
#define ENGINE_RUNTIME_NEWSPAPER_UI_HPP

#include <cstdint>

#include "engine/newspaper/newspaper_system.hpp"
#include "engine/victory/coalition_victory_system.hpp"
#include "engine/world/world_types.hpp"

struct SDL_Renderer;

namespace engine::runtime {

class TooltipManager;

enum class NewspaperTab : std::uint8_t {
    Broadsheet = 0, // Periódico diario (Primera plana + despachos + clasificación)
    Alerts = 1,     // Centro de alertas filtrable (Econ, Pol, Dip, Ejér, Intel)
    Archive = 2     // Archivo compacto de ediciones anteriores
};

struct NewspaperUiState {
    NewspaperTab tab = NewspaperTab::Broadsheet;
    std::uint32_t current_edition = 0; // 0 = última edición disponible
    std::uint32_t selected_article_id = 0;

    bool filter_by_category = false;
    newspaper::AlertCategory alert_filter = newspaper::AlertCategory::Economy;
    bool unread_only = false;
    bool show_notif_filter_panel = false;

    int broadsheet_page = 0;
    int alerts_page = 0;
    int archive_page = 0;
};

struct NewspaperUiContext {
    const world::WorldMap* world = nullptr;
    newspaper::NewspaperSystem* newspaper = nullptr;
    const victory::CoalitionVictorySystem* victory = nullptr;
    const simulation::SimulationManager* sim = nullptr;
    bool* close_requested = nullptr;
    std::uint16_t* focus_province_out = nullptr;
    bool* prefs_changed_out = nullptr;
    TooltipManager* tooltips = nullptr;
};

void handle_newspaper_ui_click(
    NewspaperUiState& ui,
    NewspaperUiContext& ctx,
    int lx,
    int ly) noexcept;

void handle_newspaper_ui_wheel(
    NewspaperUiState& ui,
    int wheel_y) noexcept;

void render_newspaper_ui(
    SDL_Renderer* renderer,
    const NewspaperUiState& ui,
    const NewspaperUiContext& ctx,
    int ox,
    int oy,
    int mouse_lx = -1,
    int mouse_ly = -1) noexcept;

} // namespace engine::runtime

#endif // ENGINE_RUNTIME_NEWSPAPER_UI_HPP
