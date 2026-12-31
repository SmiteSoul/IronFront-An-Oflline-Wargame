#ifndef ENGINE_RUNTIME_DIPLOMACY_UI_HPP
#define ENGINE_RUNTIME_DIPLOMACY_UI_HPP

#include <cstdint>
#include <string>

#include "engine/ai/diplomacy_system.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/victory/coalition_victory_system.hpp"
#include "engine/world/world_types.hpp"

struct SDL_Renderer;

namespace engine::ai {
class AIManager;
}

namespace engine::runtime {

class TooltipManager;

enum class DiplomacyUiTab : std::uint8_t {
    Nations = 0,   // Lista de naciones + expediente diplomático completo (estilo Supremacy 1914)
    Proposals = 1, // Propuestas entrantes y salientes con términos explícitos
    Treaties = 2,  // Tratados vigentes y ruptura
    History = 3    // Registro histórico de acuerdos y eventos diplomáticos
};

struct DiplomacyUiState {
    DiplomacyUiTab tab = DiplomacyUiTab::Nations;
    std::uint8_t selected_nation = 1;
    std::uint8_t filter_mode = 0; // 0=Todas, 1=Guerra, 2=Alianzas/Pactos, 3=Neutrales
    int scroll_row = 0;
    bool confirm_war = false;
    char status_msg[112] = {};
};

struct DiplomacyUiContext {
    const world::WorldMap* world = nullptr;
    const simulation::SimulationManager* sim = nullptr;
    ai::DiplomaticSystem* diplo = nullptr;
    const ai::AIManager* ai = nullptr;
    const victory::CoalitionVictorySystem* victory = nullptr;
    std::uint8_t player_nation_id = 0;
    bool reveal_all_personalities = false;
    bool* close_requested = nullptr;
    bool* open_coalitions_requested = nullptr;
    bool* open_intel_requested = nullptr;
    TooltipManager* tooltips = nullptr;
};

void handle_diplomacy_ui_click(
    DiplomacyUiState& ui,
    DiplomacyUiContext& ctx,
    int lx,
    int ly) noexcept;

void handle_diplomacy_ui_wheel(
    DiplomacyUiState& ui,
    int wheel_y) noexcept;

void render_diplomacy_ui(
    SDL_Renderer* renderer,
    const DiplomacyUiState& ui,
    const DiplomacyUiContext& ctx,
    int ox,
    int oy,
    int mouse_lx,
    int mouse_ly) noexcept;

} // namespace engine::runtime

#endif // ENGINE_RUNTIME_DIPLOMACY_UI_HPP
