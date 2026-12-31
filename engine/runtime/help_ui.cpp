#include "engine/runtime/help_ui.hpp"

#include <SDL.h>

#include <algorithm>
#include <cstdio>

#include "engine/runtime/hud_theme.hpp"

namespace engine::runtime {

namespace {

using namespace engine::runtime::hud;

constexpr int kWinX = 104;
constexpr int kWinY = 58;
constexpr int kWinW = 752;
constexpr int kWinH = 412;

struct Rect { int x, y, w, h; };
bool in_r(int px, int py, Rect r) noexcept {
    return px >= r.x && px < r.x + r.w && py >= r.y && py < r.y + r.h;
}

constexpr Rect kBtnClose    {kWinX + kWinW - 28, kWinY + 8, 20, 18};
constexpr Rect kBtnTabTut   {kWinX + 14,  kWinY + 38, 130, 20};
constexpr Rect kBtnTabIcons {kWinX + 148, kWinY + 38, 150, 20};
constexpr Rect kBtnTabMan   {kWinX + 302, kWinY + 38, 130, 20};

constexpr Rect kBtnPrevStep {kWinX + 20,  kWinY + kWinH - 36, 110, 24};
constexpr Rect kBtnNextStep {kWinX + 138, kWinY + kWinH - 36, 110, 24};
constexpr Rect kBtnJump     {kWinX + kWinW - 190, kWinY + kWinH - 36, 170, 24};

struct TutorialStepDef {
    const char* title;
    const char* body;
    const char* tip;
    const char* jump_label;
    int jump_target; // 0=Mapa, 1=Provincias, 2=Economía, 3=Ciudad, 4=Diplomacia, 5=Mercado, 6=Periódico
};

constexpr TutorialStepDef kSteps[9] = {
    {"1. Leer el mapa estratégico",
     "El mapa ocupa el centro de la pantalla. Arrastra con el ratón o usa WASD/flechas para moverte y la rueda para acercar o alejar. En la esquina superior derecha tienes el botón CAPAS para activar fronteras, ciudades, ríos, recursos, moral y ejércitos.",
     "Consejo: al alejar el zoom se priorizan países y frentes; al acercarlo aparecen ciudades y unidades.",
     "VOLVER AL MAPA", 0},
    {"2. Consultar recursos y reloj",
     "La barra superior muestra tu bandera, capital, estabilidad y tus 8 recursos reales: Grano, Pesca, Madera, Hierro, Carbón, Petróleo, Gas y Dinero. Cada indicador incluye reserva y variación diaria (/d). Pasa el ratón por encima para ver el desglose y la previsión.",
     "Consejo: usa Pausa, 1x, 2x y 3x en la esquina superior derecha para controlar el reloj real de campaña.",
     "ABRIR ECONOMÍA", 2},
    {"3. Administrar provincias",
     "Haz clic en una provincia propia para abrir su barra inferior contextual con moral, recurso, producción, ingresos y botones rápidos. Desde el menú lateral 'Provincias' puedes filtrar, ordenar y gestionar varias provincias a la vez.",
     "Consejo: solo puedes administrar las provincias de tu nación; las extranjeras respetan la niebla de guerra.",
     "VER PROVINCIAS", 1},
    {"4. Construir edificios",
     "Abre el detalle o la vista de ciudad de una provincia propia. Las fábricas aumentan la producción, los ferrocarriles aceleran tropas y suministros, las fortalezas defienden y los puertos habilitan rutas marítimas y transporte.",
     "Consejo: cada edificio tiene coste real y mantenimiento diario; apaga instalaciones innecesarias si hay déficit.",
     "DETALLE DE PROVINCIA", 3},
    {"5. Reclutar unidades",
     "Desde la vista de provincia propia puedes reclutar infantería, caballería, artillería, blindados, buques y aviación (cuando existan las instalaciones requeridas como cuarteles, fábricas, puertos o aeródromos).",
     "Consejo: vigila el grano, el hierro y el petróleo antes de iniciar grandes programas de reclutamiento.",
     "IR A RECLUTAR", 3},
    {"6. Dar órdenes militares",
     "Al seleccionar un ejército propio, la barra inferior muestra composición, fuerza, salud, moral, destino y tiempo estimado de llegada (ETA). Usa los botones Mover, Atacar, Retirar, Dividir o Fusionar para dirigir tus fuerzas.",
     "Consejo: tras pulsar Mover o Atacar, haz clic en la provincia destino del mapa.",
     "VOLVER AL MAPA", 0},
    {"7. Gestionar diplomacia",
     "En 'Diplomacia' puedes ver el estado de relación, opinión y confianza con cada nación de 1908, negociar pactos de no agresión, alianzas, paso militar, embargos o declarar guerras formales.",
     "Consejo: respetar los tratados protege tu reputación internacional frente a la IA.",
     "ABRIR DIPLOMACIA", 4},
    {"8. Comercio internacional",
     "En 'Comercio' negocias acuerdos permanentes multi-recurso e intercambios puntuales atómicos directamente con otras naciones (incluidos países exteriores). El dinero es un recurso más: puedes hacer trueque puro.",
     "Consejo: también puedes entrar desde 'IR A COMERCIO' en Economía. Nunca aceptes una oferta sin revisar cada recurso y la eficiencia.",
     "ABRIR COMERCIO", 5},
    {"9. El Diario Europeo y alertas",
     "El periódico genera automáticamente noticias verificadas a partir de los eventos reales del motor: guerras, tratados, batallas, conquistas, crisis, revueltas, espionaje descubierto y clasificación. La campana superior avisa de alertas sin leer.",
     "Consejo: pulsa X en cualquier momento para abrir o cerrar el periódico.",
     "ABRIR PERIÓDICO", 6}
};

} // namespace

void handle_help_ui_click(
    HelpUiState& ui,
    HelpUiContext& ctx,
    int lx,
    int ly) noexcept {
    if (in_r(lx, ly, kBtnClose)) {
        if (ctx.close_requested != nullptr) *ctx.close_requested = true;
        return;
    }
    if (in_r(lx, ly, kBtnTabTut))   { ui.tab = HelpTab::Tutorial; return; }
    if (in_r(lx, ly, kBtnTabIcons)) { ui.tab = HelpTab::Icons; return; }
    if (in_r(lx, ly, kBtnTabMan))   { ui.tab = HelpTab::Manual; return; }

    if (ui.tab == HelpTab::Tutorial) {
        if (in_r(lx, ly, kBtnPrevStep) && ui.tutorial_step > 0) --ui.tutorial_step;
        else if (in_r(lx, ly, kBtnNextStep) && ui.tutorial_step < 8) ++ui.tutorial_step;
        else if (in_r(lx, ly, kBtnJump) && ctx.jump_to_screen != nullptr) {
            *ctx.jump_to_screen = kSteps[ui.tutorial_step].jump_target;
        }
    }
}

void render_help_ui(
    SDL_Renderer* r,
    const HelpUiState& ui,
    const HelpUiContext& /*ctx*/,
    int ox,
    int oy,
    int mouse_lx,
    int mouse_ly) noexcept {
    if (r == nullptr) return;
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    fill_rc(r, ox, oy + kTopBarH, kLogicalW, kLogicalH - kTopBarH, Color{8, 12, 16, 175});
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);

    const int x = ox + kWinX;
    const int y = oy + kWinY;
    draw_panel(r, x, y, kWinW, kWinH, true);

    fill_rc(r, x + 2, y + 2, kWinW - 4, 30, kBgDeep);
    set_col(r, kBorder);
    SDL_RenderDrawLine(r, x + 2, y + 32, x + kWinW - 2, y + 32);
    draw_text(r, x + 16, y + 13, "MANUAL DE CAMPAÑA Y TUTORIAL — IRON FRONT", kBrass, 640);

    draw_button_box(r, ox + kBtnClose.x, oy + kBtnClose.y, kBtnClose.w, kBtnClose.h, "", false,
                    in_r(mouse_lx, mouse_ly, kBtnClose), kCream);
    draw_action_icon(r, ox + kBtnClose.x + 5, oy + kBtnClose.y + 4, ActionIcon::Close, kCream);

    draw_button_box(r, ox + kBtnTabTut.x, oy + kBtnTabTut.y, kBtnTabTut.w, kBtnTabTut.h, "TUTORIAL (9)",
                    ui.tab == HelpTab::Tutorial, in_r(mouse_lx, mouse_ly, kBtnTabTut), kCream);
    draw_button_box(r, ox + kBtnTabIcons.x, oy + kBtnTabIcons.y, kBtnTabIcons.w, kBtnTabIcons.h, "ICONOS Y CONTROLES",
                    ui.tab == HelpTab::Icons, in_r(mouse_lx, mouse_ly, kBtnTabIcons), kCream);
    draw_button_box(r, ox + kBtnTabMan.x, oy + kBtnTabMan.y, kBtnTabMan.w, kBtnTabMan.h, "MECÁNICAS",
                    ui.tab == HelpTab::Manual, in_r(mouse_lx, mouse_ly, kBtnTabMan), kCream);

    if (ui.tab == HelpTab::Tutorial) {
        const auto& st = kSteps[std::clamp(ui.tutorial_step, 0, 8)];
        // Indicador de progreso de pasos
        for (int i = 0; i < 9; ++i) {
            const int px = x + 20 + i * 79;
            fill_rc(r, px, y + 70, 72, 10, (i == ui.tutorial_step) ? kBrass : ((i < ui.tutorial_step) ? kGood : kBgSub));
            draw_rc(r, px, y + 70, 72, 10, kBorder);
        }

        fill_rc(r, x + 20, y + 96, kWinW - 40, 260, kBgSub);
        draw_rc(r, x + 20, y + 96, kWinW - 40, 260, kBorder);
        draw_text(r, x + 38, y + 114, st.title, kBrass, kWinW - 76, 2);
        set_col(r, kBrassDim);
        SDL_RenderDrawLine(r, x + 38, y + 138, x + kWinW - 38, y + 138);
        draw_wrapped(r, x + 38, y + 154, kWinW - 76, 15, st.body, kCream, 8);

        fill_rc(r, x + 38, y + 292, kWinW - 76, 44, kBgDeep);
        draw_rc(r, x + 38, y + 292, kWinW - 76, 44, kBrassDim);
        draw_wrapped(r, x + 50, y + 304, kWinW - 100, 14, st.tip, kGood, 2);

        draw_button_box(r, ox + kBtnPrevStep.x, oy + kBtnPrevStep.y, kBtnPrevStep.w, kBtnPrevStep.h,
                        "< ANTERIOR", false, in_r(mouse_lx, mouse_ly, kBtnPrevStep), kCream);
        draw_button_box(r, ox + kBtnNextStep.x, oy + kBtnNextStep.y, kBtnNextStep.w, kBtnNextStep.h,
                        "SIGUIENTE >", false, in_r(mouse_lx, mouse_ly, kBtnNextStep), kCream);
        draw_button_box(r, ox + kBtnJump.x, oy + kBtnJump.y, kBtnJump.w, kBtnJump.h,
                        st.jump_label, true, in_r(mouse_lx, mouse_ly, kBtnJump), kBrass);
    } else if (ui.tab == HelpTab::Icons) {
        fill_rc(r, x + 16, y + 72, 350, 320, kBgSub);
        draw_rc(r, x + 16, y + 72, 350, 320, kBorder);
        draw_text(r, x + 28, y + 84, "RECURSOS ECONÓMICOS (BARRA SUPERIOR)", kBrass, 320);

        const engine::economy::ResourceId rlist[8] = {
            engine::economy::ResourceId::Grain, engine::economy::ResourceId::Fish,
            engine::economy::ResourceId::Wood,  engine::economy::ResourceId::Iron,
            engine::economy::ResourceId::Coal,  engine::economy::ResourceId::Oil,
            engine::economy::ResourceId::Gas,   engine::economy::ResourceId::Money
        };
        for (int i = 0; i < 8; ++i) {
            const int ry = y + 106 + i * 24;
            draw_resource_icon(r, x + 28, ry, rlist[i]);
            draw_text(r, x + 46, ry + 2, engine::economy::resource_name_es(rlist[i]), kCream, 120);
            draw_text(r, x + 150, ry + 2, engine::economy::resource_unit_es(rlist[i]), kMuted, 190);
        }

        draw_text(r, x + 28, y + 308, "TECLADO RÁPIDO:", kBrass, 320);
        draw_text(r, x + 28, y + 324, "WASD/Flechas: Mover mapa  |  Rueda: Zoom", kCream, 320);
        draw_text(r, x + 28, y + 338, "Espacio/K: Pausa  |  F: Velocidad  |  ESC: Cerrar", kCream, 320);
        draw_text(r, x + 28, y + 352, "X: Periódico  |  L: Provincias  |  M: Comercio", kCream, 320);
        draw_text(r, x + 28, y + 366, "F5: Guardar partida  |  F9: Cargar partida", kCream, 320);

        fill_rc(r, x + 382, y + 72, 354, 320, kBgSub);
        draw_rc(r, x + 382, y + 72, 354, 320, kBorder);
        draw_text(r, x + 394, y + 84, "MENÚ LATERAL DE GESTIÓN", kBrass, 320);
        const struct { NavIcon ic; const char* lbl; const char* desc; } navs[8] = {
            {NavIcon::Newspaper,    "Periódico",    "Noticias, bajas, clasificación y alertas"},
            {NavIcon::Diplomacy,    "Diplomacia",   "Relaciones, tratados, ofertas y guerras"},
            {NavIcon::Economy,      "Economía",     "Reservas, balances, sliders y fiscalidad"},
            {NavIcon::Market,       "Comercio",     "Acuerdos bilaterales, trueque y bloqueos"},
            {NavIcon::Coalitions,   "Coaliciones",  "Alianzas, objetivos y victoria"},
            {NavIcon::Intelligence, "Inteligencia", "Agentes, espionaje y contraespionaje"},
            {NavIcon::Provinces,    "Provincias",   "Lista y gestión masiva territorial"},
            {NavIcon::Help,         "Ayuda",        "Tutorial, iconos y mecánicas"}
        };
        for (int i = 0; i < 8; ++i) {
            const int ry = y + 108 + i * 32;
            draw_nav_icon(r, x + 396, ry, navs[i].ic, kCream);
            draw_text(r, x + 416, ry + 1, navs[i].lbl, kBrass, 140);
            draw_text(r, x + 416, ry + 12, navs[i].desc, kMuted, 304);
        }
    } else {
        fill_rc(r, x + 16, y + 72, kWinW - 32, 320, kBgSub);
        draw_rc(r, x + 16, y + 72, kWinW - 32, 320, kBorder);
        const struct { const char* h; const char* b; } secs[4] = {
            {"PROPIEDAD NACIONAL Y NIEBLA DE GUERRA",
             "Tu campaña queda vinculada a la nación elegida. No puedes gestionar provincias ni ordenar ejércitos de otras potencias. Al inspeccionar territorio extranjero solo ves información pública o estimada mediante reconocimiento e inteligencia."},
            {"MORAL, REVUELTAS Y CAPITALES",
             "La escasez de alimento o energía, los impuestos altos, la distancia a tu capital y la guerra reducen la moral provincial. Si la moral cae demasiado varios días seguidos sin guarnición, puede estallar una revuelta."},
            {"ECONOMÍA Y MANTENIMIENTO REAL",
             "Cada edificio y ejército consume recursos y dinero por ciclo diario. Puedes ajustar las prioridades industriales desde Economía o negociar acuerdos bilaterales e intercambios puntuales en Comercio Internacional."},
            {"PERSISTENCIA Y GUARDADO DETERMINISTA",
             "Usa F5 o el Menú para guardar tu campaña (IFSAV001). Al continuar o cargar una partida se restauran tu nación, fronteras, ejércitos, diplomacia, comercio bilateral, coaliciones y el archivo histórico del periódico."}
        };
        for (int i = 0; i < 4; ++i) {
            const int sy = y + 88 + i * 74;
            draw_text(r, x + 32, sy, secs[i].h, kBrass, kWinW - 64);
            draw_wrapped(r, x + 32, sy + 16, kWinW - 64, 13, secs[i].b, kCream, 3);
        }
    }
}

} // namespace engine::runtime
