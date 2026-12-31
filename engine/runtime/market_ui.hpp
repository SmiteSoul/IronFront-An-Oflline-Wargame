#ifndef ENGINE_RUNTIME_MARKET_UI_HPP
#define ENGINE_RUNTIME_MARKET_UI_HPP

#include <array>
#include <cstdint>
#include <string>

#include "engine/ai/diplomacy_system.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/economy/world_market.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/world/world_types.hpp"

struct SDL_Renderer;

namespace engine::runtime {

class TooltipManager;

/// Pestañas de la interfaz de Comercio Internacional Bilateral (estilo Darkest Hour).
/// No existe bolsa centralizada, libro global de órdenes ni banco neutro.
enum class MarketScreenTab : std::uint8_t {
    Partners = 0,   // Socios, excedentes/necesidades, eficiencia y restricciones
    Agreements = 1, // Acuerdos permanentes multi-recurso (crear, suspender, modificar, cancelar)
    Spot = 2,       // Intercambios puntuales atómicos multi-recurso
    Offers = 3,     // Ofertas recibidas (explícitas), enviadas e historial de entregas
    Policies = 4    // Políticas Darkest Hour por recurso y registro explicable de comercio IA
};

struct MarketUiState {
    MarketScreenTab tab = MarketScreenTab::Partners;

    // Socio seleccionado para negociar o inspeccionar
    std::uint16_t selected_partner_id = economy::kInvalidTraderActorId;
    int partner_filter = 0; // 0=Todos, 1=Mapa, 2=Outmap, 3=Colonias
    int partner_page = 0;

    // Formulario de acuerdo permanente multi-recurso (8 recursos: Dinero es uno más)
    economy::ResourceBundle ag_give = {};
    economy::ResourceBundle ag_receive = {};
    std::int32_t ag_frequency_days = 1; // 1=diario, 3, 7=semanal
    std::int32_t ag_duration_days = 0;  // 0=indefinido, 30, 90, 180
    std::int32_t ag_priority = 3;       // 1..5
    bool ag_is_allied_aid = false;      // Ayuda económica explícita a aliado
    std::uint64_t ag_modifying_id = 0;  // != 0 si se está renegociando un contrato existente
    int agreements_page = 0;

    // Formulario de intercambio puntual atómico multi-recurso
    economy::ResourceBundle spot_give = {};
    economy::ResourceBundle spot_receive = {};
    std::int32_t spot_expiration_days = 5;

    // Subvista de pestaña OFERTAS / HIST. (0=Recibidas, 1=Enviadas, 2=Historial)
    int offers_subtab = 0;
    int offers_page = 0;
    int history_page = 0;
    int decision_page = 0;

    std::string feedback_msg;
    double feedback_timer = 0.0;
    bool feedback_is_error = false;
};

struct MarketUiContext {
    const world::WorldMap* world = nullptr;
    simulation::SimulationManager* sim = nullptr;
    economy::EconomySystem* econ = nullptr;
    economy::WorldMarket* market = nullptr;
    const ai::DiplomaticSystem* diplo = nullptr;
    std::uint8_t* selected_nation = nullptr;
    bool devtools_enabled = false;
    bool* close_requested = nullptr;
    bool* open_economy_requested = nullptr;
    TooltipManager* tooltips = nullptr;
};

void sync_market_ui_defaults(MarketUiState& ui, const MarketUiContext& ctx) noexcept;

void handle_market_ui_click(
    MarketUiState& ui,
    MarketUiContext& ctx,
    int lx,
    int ly) noexcept;

void handle_market_ui_wheel(
    MarketUiState& ui,
    int wheel_y) noexcept;

void render_market_ui(
    SDL_Renderer* renderer,
    const MarketUiState& ui,
    const MarketUiContext& ctx,
    int ox,
    int oy,
    int mouse_lx = -1,
    int mouse_ly = -1) noexcept;

} // namespace engine::runtime

#endif // ENGINE_RUNTIME_MARKET_UI_HPP
