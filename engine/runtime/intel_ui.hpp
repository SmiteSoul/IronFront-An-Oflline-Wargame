#ifndef ENGINE_RUNTIME_INTEL_UI_HPP
#define ENGINE_RUNTIME_INTEL_UI_HPP

#include <cstdint>

#include "engine/ai/diplomacy_system.hpp"
#include "engine/ai/intelligence_system.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/world/world_types.hpp"

struct SDL_Renderer;

namespace engine::runtime {

class TooltipManager;

enum class IntelUiTab : std::uint8_t {
    Agents = 0,    // Mis agentes, estado, riesgo y acciones (Retirar / Reasignar / Recuperar)
    Deploy = 1,    // Desplegar o trasladar un agente a nación/provincia/misión concreta
    Reports = 2,   // Contactos observados, obras, cables diplomáticos e indicios militares
    Sabotage = 3   // Sabotajes activos e historial reciente
};

struct IntelUiState {
    IntelUiTab tab = IntelUiTab::Agents;
    std::uint32_t selected_agent_id = 0;
    std::uint8_t target_nation = 1;
    std::size_t target_prov_idx = 0;
    ai::AgentMissionType selected_mission = ai::AgentMissionType::ContinuousRecon;
    int scroll_row = 0;
    char status_msg[112] = {};
};

struct IntelUiContext {
    const world::WorldMap* world = nullptr;
    const simulation::SimulationManager* sim = nullptr;
    const economy::EconomySystem* econ = nullptr;
    const ai::DiplomaticSystem* diplo = nullptr;
    ai::IntelligenceSystem* intel = nullptr;
    std::uint8_t player_nation_id = 0;
    bool* close_requested = nullptr;
    std::uint16_t* focus_province_out = nullptr;
    TooltipManager* tooltips = nullptr;
};

void handle_intel_ui_click(
    IntelUiState& ui,
    IntelUiContext& ctx,
    int lx,
    int ly) noexcept;

void handle_intel_ui_wheel(
    IntelUiState& ui,
    int wheel_y) noexcept;

void render_intel_ui(
    SDL_Renderer* renderer,
    const IntelUiState& ui,
    const IntelUiContext& ctx,
    int ox,
    int oy,
    int mouse_lx,
    int mouse_ly) noexcept;

} // namespace engine::runtime

#endif // ENGINE_RUNTIME_INTEL_UI_HPP
