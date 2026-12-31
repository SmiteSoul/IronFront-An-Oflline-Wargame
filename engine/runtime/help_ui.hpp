#ifndef ENGINE_RUNTIME_HELP_UI_HPP
#define ENGINE_RUNTIME_HELP_UI_HPP

#include <cstdint>

struct SDL_Renderer;

namespace engine::runtime {

enum class HelpTab : std::uint8_t {
    Tutorial = 0, // Tutorial progresivo de 9 pasos conectado a pantallas reales
    Icons = 1,    // Leyenda de iconos y controles
    Manual = 2    // Resumen de mecánicas reales
};

struct HelpUiState {
    HelpTab tab = HelpTab::Tutorial;
    int tutorial_step = 0; // 0..8
};

struct HelpUiContext {
    bool* close_requested = nullptr;
    int* jump_to_screen = nullptr; // 0=Mapa, 1=Provincias, 2=Economía, 3=Ciudad, 4=Diplomacia, 5=Mercado, 6=Periódico
};

void handle_help_ui_click(
    HelpUiState& ui,
    HelpUiContext& ctx,
    int lx,
    int ly) noexcept;

void render_help_ui(
    SDL_Renderer* renderer,
    const HelpUiState& ui,
    const HelpUiContext& ctx,
    int ox,
    int oy,
    int mouse_lx,
    int mouse_ly) noexcept;

} // namespace engine::runtime

#endif // ENGINE_RUNTIME_HELP_UI_HPP
