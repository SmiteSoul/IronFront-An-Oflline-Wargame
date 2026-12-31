#ifndef ENGINE_RUNTIME_ECONOMY_UI_HPP
#define ENGINE_RUNTIME_ECONOMY_UI_HPP

#include <cstdint>

#include "engine/ai/ai_manager.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/economy/world_market.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/world/world_types.hpp"

struct SDL_Renderer;

namespace engine::runtime {

class TooltipManager;

enum class EconomyUiTab : std::uint8_t {
    Industry = 0,  // Capacidad Industrial (CI), 5 sliders Darkest Hour, materias primas y disenso
    Resources = 1, // Reservas, 3 umbrales (Crít/Des/Máx), balance diario y sliders de sustitución
    Fiscal = 2,    // Presupuesto, impuestos, racionamiento, deuda, crisis y previsión
    History = 3    // Registro de transacciones, decisiones de IA económica y decisiones comerciales
};

struct EconomyUiState {
    EconomyUiTab tab = EconomyUiTab::Industry;
    economy::ResourceId focused_resource = economy::ResourceId::Grain;
    int history_subtab = 0; // 0=Transacciones, 1=Decisiones IA, 2=Comercio IA
    int history_page = 0;
};

struct EconomyUiContext {
    const world::WorldMap* world = nullptr;
    const simulation::SimulationManager* sim = nullptr;
    economy::EconomySystem* econ = nullptr;
    const economy::WorldMarket* market = nullptr;
    const ai::AIManager* ai = nullptr;
    std::uint8_t player_nation_id = 0;
    bool devtools_enabled = false;
    bool* close_requested = nullptr;
    bool* open_market_requested = nullptr;
    TooltipManager* tooltips = nullptr;
};

void handle_economy_ui_click(
    EconomyUiState& ui,
    EconomyUiContext& ctx,
    int lx,
    int ly) noexcept;

void handle_economy_ui_wheel(
    EconomyUiState& ui,
    int wheel_y) noexcept;

void render_economy_ui(
    SDL_Renderer* renderer,
    const EconomyUiState& ui,
    const EconomyUiContext& ctx,
    int ox,
    int oy,
    int mouse_lx,
    int mouse_ly) noexcept;

} // namespace engine::runtime

#endif // ENGINE_RUNTIME_ECONOMY_UI_HPP
