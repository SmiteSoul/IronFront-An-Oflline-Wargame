#ifndef ENGINE_RUNTIME_COMBAT_UI_HPP
#define ENGINE_RUNTIME_COMBAT_UI_HPP

#include <cstdint>
#include <vector>

#include "engine/graphics/camera2d.hpp"
#include "engine/military/military_system.hpp"
#include "engine/province/province_manager.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/world/world_types.hpp"

struct SDL_Renderer;

namespace engine::runtime {

class TooltipManager;

enum class CombatUiAction : std::uint8_t {
    None = 0,
    CenterOnCoords = 1,
    SelectArmy = 2,
    RetreatArmy = 3
};

struct CombatBubbleHit {
    std::uint32_t battle_id = military::kInvalidMilitaryId;
    int cx = 0;
    int cy = 0;
    int w = 28;
    int h = 22;
    bool is_naval = false;
    std::int32_t advantage_pct = 50;
};

struct CombatUiState {
    bool open = false;
    std::uint32_t selected_battle_id = military::kInvalidMilitaryId;
    bool viewing_report = false; // false = ActiveBattle si existe; true = BattleReport si existe
    int scroll_left = 0;
    int scroll_right = 0;
    std::vector<CombatBubbleHit> last_bubbles;
};

struct CombatUiContext {
    const world::WorldMap* world = nullptr;
    const simulation::SimulationManager* sim = nullptr;
    const province::ProvinceManager* pm = nullptr;
    military::MilitarySystem* mil = nullptr;
    const graphics::Camera2D* camera = nullptr;
    std::uint8_t player_nation_id = 0;
    bool dev_mode = false;
    bool filter_fog = true;
    int top_bar_h = 34;
    int map_view_h = 490;
    TooltipManager* tooltips = nullptr;

    // Salidas de acción para el bucle principal
    CombatUiAction action_out = CombatUiAction::None;
    float focus_wx = 0.0f;
    float focus_wy = 0.0f;
    std::uint32_t target_army_id = military::kInvalidMilitaryId;
};

/// Abre el visor centrado en una batalla concreta (activa o informe finalizado).
void open_combat_viewer(CombatUiState& ui, std::uint32_t battle_id, bool prefer_report = false) noexcept;

/// Cierra el visor flotante de combate.
void close_combat_viewer(CombatUiState& ui) noexcept;

/// Calcula el porcentaje de ventaja (0..100) de un bando desde el punto de vista del atacante.
std::int32_t compute_battle_attacker_advantage_pct(
    const military::MilitarySystem& mil,
    const military::ActiveBattle& b) noexcept;

/// Calcula las burbujas visibles y las dibuja sobre el mapa (tierra y mar).
void render_map_combat_bubbles(
    SDL_Renderer* renderer,
    CombatUiState& ui,
    const CombatUiContext& ctx,
    int ox,
    int oy,
    int mouse_lx,
    int mouse_ly) noexcept;

/// Si el clic izquierdo cae sobre una burbuja de combate del mapa, abre el visor y devuelve true.
bool handle_map_combat_bubble_click(
    CombatUiState& ui,
    const CombatUiContext& ctx,
    int lx,
    int ly) noexcept;

/// Dibuja el panel flotante de combate estilo HOI4 (tierra, aire o mar; activo o informe final).
void render_combat_ui(
    SDL_Renderer* renderer,
    const CombatUiState& ui,
    const CombatUiContext& ctx,
    int ox,
    int oy,
    int mouse_lx,
    int mouse_ly) noexcept;

/// Procesa clics dentro del visor flotante. Devuelve true si consumió el clic.
bool handle_combat_ui_click(
    CombatUiState& ui,
    CombatUiContext& ctx,
    int lx,
    int ly) noexcept;

/// Desplaza las listas de unidades dentro del visor según el lado bajo el cursor.
void handle_combat_ui_wheel(
    CombatUiState& ui,
    int mouse_lx,
    int mouse_ly,
    int wheel_y) noexcept;

} // namespace engine::runtime

#endif // ENGINE_RUNTIME_COMBAT_UI_HPP
