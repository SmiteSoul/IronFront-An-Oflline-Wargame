#include "engine/runtime/intel_ui.hpp"

#include <SDL.h>

#include <algorithm>
#include <cstdio>

#include "engine/runtime/flags_1908.hpp"
#include "engine/runtime/hud_theme.hpp"
#include "engine/runtime/tooltip_system.hpp"

namespace engine::runtime {
namespace {

constexpr int kWinX = 48;
constexpr int kWinY = 40;
constexpr int kWinW = 864;
constexpr int kWinH = 484;
constexpr int kCloseX = kWinX + kWinW - 30;
constexpr int kCloseY = kWinY + 7;

bool hit(int lx, int ly, int x, int y, int w, int h) noexcept {
    return lx >= x && lx < (x + w) && ly >= y && ly < (y + h);
}

void set_status(IntelUiState& ui, const char* msg) noexcept {
    std::snprintf(ui.status_msg, sizeof(ui.status_msg), "%s", msg != nullptr ? msg : "");
}

hud::Color agent_state_color(ai::AgentState st) noexcept {
    switch (st) {
        case ai::AgentState::Active:      return hud::kGood;
        case ai::AgentState::Deploying:
        case ai::AgentState::Reassigning: return hud::kCyan;
        case ai::AgentState::Captured:    return hud::kBad;
        case ai::AgentState::Recovering:  return hud::kWarn;
        case ai::AgentState::Withdrawn:
        default:                          return hud::kMuted;
    }
}

std::uint8_t step_nation(const world::WorldMap& w, std::uint8_t cur, int dir) noexcept {
    const std::size_t n = w.nations.size();
    if (n == 0) return 0;
    for (std::size_t tries = 0; tries < n; ++tries) {
        cur = static_cast<std::uint8_t>((static_cast<int>(cur) + dir + static_cast<int>(n)) % static_cast<int>(n));
        if (w.provinces.empty() || !w.nations[cur].provinces.empty()) return cur;
    }
    return cur;
}

} // namespace

void handle_intel_ui_wheel(IntelUiState& ui, int wheel_y) noexcept {
    if (wheel_y > 0) ui.scroll_row = std::max(0, ui.scroll_row - 1);
    else if (wheel_y < 0) ui.scroll_row += 1;
}

void handle_intel_ui_click(
    IntelUiState& ui,
    IntelUiContext& ctx,
    int lx,
    int ly) noexcept {
    if (ctx.world == nullptr || ctx.intel == nullptr) return;
    if (hit(lx, ly, kCloseX, kCloseY, 22, 18)) {
        if (ctx.close_requested != nullptr) *ctx.close_requested = true;
        return;
    }

    const std::uint8_t me = ctx.player_nation_id;

    // Botón reclutar agente (siempre visible en barra superior de Inteligencia)
    if (hit(lx, ly, kWinX + kWinW - 164, kWinY + 34, 150, 22)) {
        std::uint32_t aid = 0;
        const auto err = ctx.intel->recruit_agent(me, &aid);
        if (err.is_ok()) {
            ui.selected_agent_id = aid;
            set_status(ui, "Nuevo agente reclutado en reserva.");
        } else {
            set_status(ui, err.message != nullptr ? err.message : "Fondos insuficientes para reclutar agente.");
        }
        return;
    }

    for (int i = 0; i < 4; ++i) {
        if (hit(lx, ly, kWinX + 12 + i * 124, kWinY + 34, 118, 22)) {
            ui.tab = static_cast<IntelUiTab>(i);
            ui.scroll_row = 0;
            return;
        }
    }

    const auto agents = ctx.intel->agents_of(me);
    if (ui.selected_agent_id == 0 && !agents.empty()) {
        ui.selected_agent_id = agents[0].agent_id;
    }

    if (ui.tab == IntelUiTab::Agents) {
        int ry = kWinY + 108;
        for (std::size_t i = 0; i < agents.size() && ry < kWinY + 370; ++i) {
            if (hit(lx, ly, kWinX + 14, ry, kWinW - 28, 28)) {
                ui.selected_agent_id = agents[i].agent_id;
                return;
            }
            ry += 30;
        }
        // Acciones sobre agente seleccionado
        const auto* ag = ctx.intel->find_agent(ui.selected_agent_id);
        if (ag != nullptr && ag->owner_nation == me) {
            if (hit(lx, ly, kWinX + 14, kWinY + 412, 168, 28)) {
                ui.tab = IntelUiTab::Deploy;
                return;
            }
            if (hit(lx, ly, kWinX + 194, kWinY + 412, 168, 28)) {
                const auto err = ctx.intel->withdraw_agent(ag->agent_id);
                set_status(ui, err.is_ok() ? "Agente retirado a la reserva." : "No se pudo retirar el agente.");
                return;
            }
            if (ag->state == ai::AgentState::Captured && hit(lx, ly, kWinX + 374, kWinY + 412, 180, 28)) {
                const auto err = ctx.intel->recover_agent(ag->agent_id);
                set_status(ui, err.is_ok() ? "Extracción del agente iniciada." : "No se pudo iniciar la extracción.");
                return;
            }
            if (ag->target_province < ctx.world->provinces.size() && hit(lx, ly, kWinX + kWinW - 178, kWinY + 412, 164, 28)) {
                if (ctx.focus_province_out != nullptr) *ctx.focus_province_out = ag->target_province;
                return;
            }
        }
        return;
    }

    if (ui.tab == IntelUiTab::Deploy) {
        if (!ctx.world->provinces.empty() &&
            (ui.target_nation >= ctx.world->nations.size() ||
             ctx.world->nations[ui.target_nation].provinces.empty())) {
            ui.target_nation = step_nation(*ctx.world, ui.target_nation, 1);
            ui.target_prov_idx = 0;
        }
        // Seleccionar agente izquierda
        int ay = kWinY + 90;
        for (std::size_t i = 0; i < agents.size() && ay < kWinY + 420; ++i) {
            if (hit(lx, ly, kWinX + 14, ay, 240, 28)) {
                ui.selected_agent_id = agents[i].agent_id;
                return;
            }
            ay += 30;
        }

        // Selector de nación objetivo
        if (hit(lx, ly, kWinX + 278, kWinY + 100, 28, 24)) {
            ui.target_nation = step_nation(*ctx.world, ui.target_nation, -1);
            ui.target_prov_idx = 0;
            return;
        }
        if (hit(lx, ly, kWinX + 566, kWinY + 100, 28, 24)) {
            ui.target_nation = step_nation(*ctx.world, ui.target_nation, 1);
            ui.target_prov_idx = 0;
            return;
        }

        // Selector de provincia objetivo
        if (ui.target_nation < ctx.world->nations.size()) {
            const auto& provs = ctx.world->nations[ui.target_nation].provinces;
            if (!provs.empty()) {
                if (hit(lx, ly, kWinX + 278, kWinY + 148, 28, 24)) {
                    ui.target_prov_idx = (ui.target_prov_idx + provs.size() - 1U) % provs.size();
                    return;
                }
                if (hit(lx, ly, kWinX + 566, kWinY + 148, 28, 24)) {
                    ui.target_prov_idx = (ui.target_prov_idx + 1U) % provs.size();
                    return;
                }
            }
        }

        // Selector de misión (cuadrícula 3x3)
        for (int mi = 0; mi < 9; ++mi) {
            const int col = mi % 3;
            const int row = mi / 3;
            if (hit(lx, ly, kWinX + 278 + col * 190, kWinY + 196 + row * 38, 182, 32)) {
                ui.selected_mission = static_cast<ai::AgentMissionType>(mi);
                return;
            }
        }

        // Botón desplegar / trasladar
        if (hit(lx, ly, kWinX + 278, kWinY + 340, 562, 34)) {
            const auto* ag = ctx.intel->find_agent(ui.selected_agent_id);
            if (ag == nullptr) {
                set_status(ui, "Primero recluta y selecciona un agente.");
                return;
            }
            if (ui.target_nation >= ctx.world->nations.size() ||
                ctx.world->nations[ui.target_nation].provinces.empty()) {
                set_status(ui, "Nación objetivo sin provincias válidas.");
                return;
            }
            const auto& provs = ctx.world->nations[ui.target_nation].provinces;
            const std::uint16_t pid = provs[ui.target_prov_idx % provs.size()];
            const auto kind = (ui.target_prov_idx == 0) ? ai::AgentTargetKind::Capital : ai::AgentTargetKind::Province;
            const auto err = (ag->state == ai::AgentState::Active || ag->state == ai::AgentState::Deploying)
                ? ctx.intel->transfer_agent(ag->agent_id, ui.target_nation, pid, kind, ui.selected_mission)
                : ctx.intel->assign_agent(ag->agent_id, ui.target_nation, pid, kind, ui.selected_mission);
            set_status(ui, err.is_ok() ? "Orden de espionaje enviada al agente."
                                       : (err.message != nullptr ? err.message : "No se pudo asignar el agente."));
            return;
        }
    }
}

void render_intel_ui(
    SDL_Renderer* renderer,
    const IntelUiState& ui,
    const IntelUiContext& ctx,
    int ox,
    int oy,
    int mouse_lx,
    int mouse_ly) noexcept {
    if (renderer == nullptr || ctx.world == nullptr || ctx.intel == nullptr) return;
    const int wx = ox + kWinX;
    const int wy = oy + kWinY;

    hud::fill_rc(renderer, wx - 4, wy - 4, kWinW + 8, kWinH + 8, hud::Color{6, 10, 14, 185});
    hud::draw_panel(renderer, wx, wy, kWinW, kWinH, true);

    hud::fill_rc(renderer, wx + 1, wy + 1, kWinW - 2, 28, hud::kBgDeep);
    hud::fill_rc(renderer, wx + 1, wy + 29, kWinW - 2, 1, hud::kBrassDim);
    hud::draw_nav_icon(renderer, wx + 10, wy + 9, hud::NavIcon::Intelligence, hud::kBrass);
    hud::draw_text(renderer, wx + 28, wy + 11, "SERVICIO DE INTELIGENCIA Y ESPIONAJE", hud::kBrass, 460);

    const std::uint8_t me = ctx.player_nation_id;
    const auto agents = ctx.intel->agents_of(me);
    std::int64_t upkeep = 0;
    int captured = 0;
    for (const auto& a : agents) {
        if (a.state == ai::AgentState::Active || a.state == ai::AgentState::Deploying) upkeep += a.daily_upkeep_money;
        if (a.state == ai::AgentState::Captured) ++captured;
    }
    char hdr[96];
    std::snprintf(hdr, sizeof(hdr), "Agentes: %zu | Activos: %zu | Coste: %lld$/d",
                  agents.size(), ctx.intel->active_agents_count(me), static_cast<long long>(upkeep));
    hud::draw_text(renderer, wx + 492, wy + 11, hdr, hud::kCream, 330);
    hud::draw_button_box(renderer, ox + kCloseX, oy + kCloseY, 22, 18, "X", false,
                         hit(mouse_lx, mouse_ly, kCloseX, kCloseY, 22, 18), hud::kCream);

    const char* tabs[4] = {"MIS AGENTES", "DESPLEGAR", "INFORMES", "SABOTAJES"};
    for (int i = 0; i < 4; ++i) {
        const bool act = (static_cast<int>(ui.tab) == i);
        hud::draw_button_box(renderer, wx + 12 + i * 124, wy + 34, 118, 22, tabs[i], act,
                             hit(mouse_lx, mouse_ly, kWinX + 12 + i * 124, kWinY + 34, 118, 22),
                             act ? hud::kBrass : hud::kCream);
    }
    hud::draw_button_box(renderer, wx + kWinW - 164, wy + 34, 150, 22, "+ RECLUTAR ($75)", true,
                         hit(mouse_lx, mouse_ly, kWinX + kWinW - 164, kWinY + 34, 150, 22), hud::kGood);

    if (ctx.tooltips != nullptr && hit(mouse_lx, mouse_ly, kWinX + kWinW - 164, kWinY + 34, 150, 22)) {
        TooltipCard tc;
        tc.reset(TooltipCardKind::Action, "RECLUTAR AGENTE", "Coste inmediato: 75$");
        tc.add_wrap("Incorpora un nuevo operativo en reserva para reconocimiento, contraespionaje o sabotaje.", TooltipTone::Muted);
        tc.add_concept_link("Contraespionaje", ConceptId::CounterIntel);
        tc.add_concept_link("Niebla guerra", ConceptId::FogOfWar);
        ctx.tooltips->set_hover(mouse_lx, mouse_ly, tc);
    }

    if (ui.tab == IntelUiTab::Agents) {
        hud::fill_rc(renderer, wx + 14, wy + 68, kWinW - 28, 36, hud::kBgDeep);
        hud::draw_rc(renderer, wx + 14, wy + 68, kWinW - 28, 36, hud::kBorder);
        char kpi[140];
        std::snprintf(kpi, sizeof(kpi), "En reserva: %zu | Capturados: %d | Sabotajes activos: %zu | Intercepciones: %llu",
                      agents.size() - ctx.intel->active_agents_count(me), captured,
                      ctx.intel->active_sabotages().size(),
                      static_cast<unsigned long long>(ctx.intel->diplo_intercepts()));
        hud::draw_text(renderer, wx + 24, wy + 76, kpi, hud::kCream, kWinW - 48);
        hud::draw_text(renderer, wx + 24, wy + 90,
                       "AGENTE              ESTADO        MISIÓN                    OBJETIVO                 EFIC.  RIESGO",
                       hud::kBrass, kWinW - 48);

        int ry = wy + 108;
        if (agents.empty()) {
            hud::draw_text(renderer, wx + 28, ry + 20, "No tienes agentes reclutados. Pulsa '+ RECLUTAR ($75)' para formar tu red.", hud::kMuted, 700);
        } else {
            for (const auto& a : agents) {
                if (ry > wy + 370) break;
                const bool sel = (a.agent_id == ui.selected_agent_id);
                hud::fill_rc(renderer, wx + 14, ry, kWinW - 28, 28, sel ? hud::kBgBtnActive : hud::kBgSub);
                if (sel) hud::draw_rc(renderer, wx + 14, ry, kWinW - 28, 28, hud::kBrass);
                const char* tgt_p = (a.target_province < ctx.world->provinces.size())
                    ? ctx.world->provinces[a.target_province].name.c_str() : "Cuartel";
                hud::draw_text(renderer, wx + 22, ry + 10, a.codename[0] ? a.codename : "Agente", hud::kCream, 120);
                hud::draw_text(renderer, wx + 146, ry + 10, ai::agent_state_es(a.state), agent_state_color(a.state), 84);
                hud::draw_text(renderer, wx + 234, ry + 10, ai::agent_mission_es(a.mission), hud::kMuted, 160);
                hud::draw_text(renderer, wx + 402, ry + 10, tgt_p, hud::kCyan, 150);
                char er[32];
                std::snprintf(er, sizeof(er), "%d%%   %d%%", a.efficiency_pct, a.detection_risk_pct);
                hud::draw_text(renderer, wx + 566, ry + 10, er, hud::kCream, 120);
                hud::draw_text(renderer, wx + 668, ry + 10, a.last_report[0] ? a.last_report : "-", hud::kMuted, 174);
                if (ctx.tooltips != nullptr && hit(mouse_lx, mouse_ly, kWinX + 14, ry - oy, kWinW - 28, 28)) {
                    TooltipCard tc;
                    tc.reset(TooltipCardKind::Breakdown, a.codename[0] ? a.codename : "Agente", ai::agent_state_es(a.state));
                    char eff_s[24], rsk_s[24], upk_s[24];
                    std::snprintf(eff_s, sizeof(eff_s), "%d%%", a.efficiency_pct);
                    std::snprintf(rsk_s, sizeof(rsk_s), "%d%%", a.detection_risk_pct);
                    std::snprintf(upk_s, sizeof(upk_s), "-%lld$/d", static_cast<long long>(a.daily_upkeep_money));
                    tc.add_pair("Misión:", ai::agent_mission_es(a.mission), TooltipTone::Cyan);
                    tc.add_pair("Objetivo:", tgt_p, TooltipTone::Text);
                    tc.add_pair("Eficiencia:", eff_s, a.efficiency_pct >= 65 ? TooltipTone::Good : TooltipTone::Warn);
                    tc.add_pair("Riesgo detección:", rsk_s, a.detection_risk_pct >= 50 ? TooltipTone::Bad : TooltipTone::Warn);
                    tc.add_pair("Mantenimiento:", upk_s, TooltipTone::Muted);
                    if (a.last_report[0] != '\0') tc.add_wrap(a.last_report, TooltipTone::Text);
                    tc.add_concept_link("Contraespionaje", ConceptId::CounterIntel);
                    ctx.tooltips->set_hover(mouse_lx, mouse_ly, tc);
                }
                ry += 30;
            }
        }

        const auto* sel_ag = ctx.intel->find_agent(ui.selected_agent_id);
        hud::draw_button_box(renderer, wx + 14, wy + 412, 168, 28, "ASIGNAR / TRASLADAR", sel_ag != nullptr, false, hud::kBrass);
        hud::draw_button_box(renderer, wx + 194, wy + 412, 168, 28, "RETIRAR A RESERVA", false, false, hud::kCream);
        if (sel_ag != nullptr && sel_ag->state == ai::AgentState::Captured) {
            hud::draw_button_box(renderer, wx + 374, wy + 412, 180, 28, "EXTRAER ($90)", false, false, hud::kWarn);
        }
        if (sel_ag != nullptr && sel_ag->target_province < ctx.world->provinces.size()) {
            hud::draw_button_box(renderer, wx + kWinW - 178, wy + 412, 164, 28, "VER EN MAPA", false, false, hud::kCyan);
        }
        if (ctx.tooltips != nullptr && mouse_lx >= 0 && mouse_ly >= 0) {
            if (hit(mouse_lx, mouse_ly, kWinX + 194, kWinY + 412, 168, 28)) {
                ctx.tooltips->set_hover_simple(mouse_lx, mouse_ly, "RETIRAR A RESERVA",
                    "Cancela la misión actual y devuelve el agente al cuartel.",
                    "Reduce el mantenimiento diario mientras permanece en reserva.", nullptr, nullptr, TooltipCardKind::Action);
            } else if (sel_ag != nullptr && sel_ag->state == ai::AgentState::Captured &&
                       hit(mouse_lx, mouse_ly, kWinX + 374, kWinY + 412, 180, 28)) {
                ctx.tooltips->set_hover_simple(mouse_lx, mouse_ly, "EXTRAER AGENTE (90$)",
                    "Operación de rescate para recuperar un agente capturado.",
                    "El agente volverá en estado de recuperación.", nullptr, nullptr, TooltipCardKind::Action);
            }
        }
    } else if (ui.tab == IntelUiTab::Deploy) {
        // Lista de agentes (izquierda)
        hud::draw_panel(renderer, wx + 14, wy + 68, 248, 376, false);
        hud::draw_text(renderer, wx + 24, wy + 76, "1. ELIGE UN AGENTE:", hud::kBrass, 220);
        int ay = wy + 94;
        if (agents.empty()) {
            hud::draw_text(renderer, wx + 24, ay + 8, "Recluta un agente arriba.", hud::kMuted, 220);
        } else {
            for (const auto& a : agents) {
                if (ay > wy + 414) break;
                const bool sel = (a.agent_id == ui.selected_agent_id);
                hud::fill_rc(renderer, wx + 20, ay, 236, 28, sel ? hud::kBgBtnActive : hud::kBgSub);
                if (sel) hud::draw_rc(renderer, wx + 20, ay, 236, 28, hud::kBrass);
                hud::draw_text(renderer, wx + 28, ay + 6, a.codename[0] ? a.codename : "Agente", hud::kCream, 140);
                hud::draw_text(renderer, wx + 28, ay + 17, ai::agent_state_es(a.state), agent_state_color(a.state), 180);
                ay += 30;
            }
        }

        // Panel destino & misión (derecha)
        hud::draw_panel(renderer, wx + 270, wy + 68, 580, 376, false);
        hud::draw_text(renderer, wx + 278, wy + 82, "2. NACIÓN OBJETIVO:", hud::kBrass, 300);
        const char* nn = (ui.target_nation < ctx.world->nations.size())
            ? ctx.world->nations[ui.target_nation].name.c_str() : "-";
        hud::draw_button_box(renderer, wx + 278, wy + 100, 28, 24, "<", false, false, hud::kCream);
        hud::fill_rc(renderer, wx + 310, wy + 100, 252, 24, hud::kBgDeep);
        hud::draw_rc(renderer, wx + 310, wy + 100, 252, 24, hud::kBorder);
        draw_flag_1908(renderer, wx + 318, wy + 105, 22, 14, ui.target_nation);
        hud::draw_text(renderer, wx + 346, wy + 108, nn, hud::kCream, 210);
        hud::draw_button_box(renderer, wx + 566, wy + 100, 28, 24, ">", false, false, hud::kCream);

        hud::draw_text(renderer, wx + 278, wy + 132, "3. PROVINCIA OBJETIVO:", hud::kBrass, 300);
        const char* pn = "-";
        if (ui.target_nation < ctx.world->nations.size() && !ctx.world->nations[ui.target_nation].provinces.empty()) {
            const auto& ps = ctx.world->nations[ui.target_nation].provinces;
            const std::uint16_t pid = ps[ui.target_prov_idx % ps.size()];
            if (pid < ctx.world->provinces.size()) pn = ctx.world->provinces[pid].name.c_str();
        }
        hud::draw_button_box(renderer, wx + 278, wy + 148, 28, 24, "<", false, false, hud::kCream);
        hud::fill_rc(renderer, wx + 310, wy + 148, 252, 24, hud::kBgDeep);
        hud::draw_rc(renderer, wx + 310, wy + 148, 252, 24, hud::kBorder);
        hud::draw_text(renderer, wx + 320, wy + 156, pn, hud::kCyan, 234);
        hud::draw_button_box(renderer, wx + 566, wy + 148, 28, 24, ">", false, false, hud::kCream);

        hud::draw_text(renderer, wx + 278, wy + 180, "4. MISIÓN DEL AGENTE:", hud::kBrass, 300);
        const char* mshort[9] = {
            "RECONOCIMIENTO", "INTEL ECONÓMICA", "CONTRAESPIONAJE",
            "SABOTAJE ECON.", "SABOTAJE MIL.", "VIGILAR OBRAS",
            "INTERCEP. DIPLO", "VIGILAR TROPAS", "ROBO ESTRATÉG."
        };
        static constexpr const char* kMissionDesc[9] = {
            "Revela composición aproximada y presencia militar en la provincia.",
            "Obtiene datos sobre reservas, producción y rutas comerciales locales.",
            "Reduce la eficacia de espías enemigos y aumenta su probabilidad de captura.",
            "Daña la producción económica y la infraestructura civil objetivo.",
            "Debilita guarniciones, instalaciones militares o suministros locales.",
            "Detecta obras en curso y niveles reales de fortificación o industria.",
            "Intercepta despachos y preparativos hostiles en capitales extranjeras.",
            "Rastrea movimientos de ejércitos a través de la niebla de guerra.",
            "Extrae reservas estratégicas o información valiosa del rival."
        };
        for (int mi = 0; mi < 9; ++mi) {
            const int col = mi % 3;
            const int row = mi / 3;
            const bool act = (static_cast<int>(ui.selected_mission) == mi);
            hud::draw_button_box(renderer, wx + 278 + col * 190, wy + 196 + row * 38, 182, 32, mshort[mi],
                                 act, hit(mouse_lx, mouse_ly, kWinX + 278 + col * 190, kWinY + 196 + row * 38, 182, 32),
                                 act ? hud::kBrass : hud::kCream);
            if (ctx.tooltips != nullptr && hit(mouse_lx, mouse_ly, kWinX + 278 + col * 190, kWinY + 196 + row * 38, 182, 32)) {
                TooltipCard tc;
                tc.reset(TooltipCardKind::Action, ai::agent_mission_es(static_cast<ai::AgentMissionType>(mi)), "Orden de inteligencia");
                tc.add_wrap(kMissionDesc[mi], TooltipTone::Muted);
                tc.add_concept_link(mi == 2 ? "Contraespionaje" : "Niebla guerra",
                                    mi == 2 ? ConceptId::CounterIntel : ConceptId::FogOfWar);
                ctx.tooltips->set_hover(mouse_lx, mouse_ly, tc);
            }
        }

        hud::draw_button_box(renderer, wx + 278, wy + 340, 562, 34, "DESPLEGAR / TRASLADAR AGENTE", true,
                             hit(mouse_lx, mouse_ly, kWinX + 278, kWinY + 340, 562, 34), hud::kGood);
        if (ctx.tooltips != nullptr && hit(mouse_lx, mouse_ly, kWinX + 278, kWinY + 340, 562, 34)) {
            const auto* ag_sel = ctx.intel->find_agent(ui.selected_agent_id);
            TooltipCard tc;
            tc.reset(TooltipCardKind::Action, "DESPLEGAR / TRASLADAR", ag_sel != nullptr ? "Operativo listo" : "NO DISPONIBLE");
            if (ag_sel == nullptr) {
                tc.add_wrap("Debes reclutar y seleccionar un agente en la columna izquierda antes de asignarlo.", TooltipTone::Warn);
            } else {
                tc.add_pair("Agente:", ag_sel->codename[0] ? ag_sel->codename : "Agente", TooltipTone::Cyan);
                tc.add_pair("Misión:", ai::agent_mission_es(ui.selected_mission), TooltipTone::Brass);
                tc.add_wrap("El traslado y la infiltración consumen tiempo real de simulación.", TooltipTone::Muted);
            }
            ctx.tooltips->set_hover(mouse_lx, mouse_ly, tc);
        }
        hud::draw_text(renderer, wx + 278, wy + 388,
                       "El despliegue y traslado consumen tiempo real en el motor determinista.",
                       hud::kMuted, 560);
    } else if (ui.tab == IntelUiTab::Reports) {
        const auto* view = ctx.intel->nation_view(me);
        hud::draw_text(renderer, wx + 16, wy + 68, "CONTACTOS MILITARES OBSERVADOS (NIEBLA DE GUERRA):", hud::kBrass, 560);
        int ry = wy + 88;
        if (view == nullptr || view->observed_contacts.empty()) {
            hud::draw_text(renderer, wx + 22, ry + 8, "No hay contactos enemigos confirmados aún.", hud::kMuted, 560);
        } else {
            for (const auto& c : view->observed_contacts) {
                if (ry > wy + 250) break;
                hud::fill_rc(renderer, wx + 14, ry, kWinW - 28, 22, hud::kBgSub);
                draw_flag_1908(renderer, wx + 20, ry + 4, 20, 13, c.owner_nation);
                const char* pn = (c.province_id < ctx.world->provinces.size())
                    ? ctx.world->provinces[c.province_id].name.c_str() : "Alta mar";
                char ln[128];
                std::snprintf(ln, sizeof(ln), "%s | Fuerza est.: ~%d (%d unid.) | Confianza: %d%%%s",
                              pn, c.estimated_strength, c.estimated_units, c.confidence_pct,
                              c.moving_toward_us ? " [HACIA TI]" : "");
                hud::draw_text(renderer, wx + 46, ry + 7, ln, c.moving_toward_us ? hud::kWarn : hud::kCream, 780);
                ry += 24;
            }
        }
        hud::draw_text(renderer, wx + 16, wy + 274, "CABLES DIPLOMÁTICOS INTERCEPTADOS:", hud::kBrass, 560);
        int dy = wy + 294;
        if (view == nullptr || view->intercepted_diplo.empty()) {
            hud::draw_text(renderer, wx + 22, dy + 8, "Despliega un agente en capitales extranjeras para interceptar cables.", hud::kMuted, 640);
        } else {
            for (const auto& d : view->intercepted_diplo) {
                if (dy > wy + kWinH - 52) break;
                hud::fill_rc(renderer, wx + 14, dy, kWinW - 28, 22, hud::kBgRowAlt);
                hud::draw_text(renderer, wx + 22, dy + 7, d.summary, d.is_hostile_prep ? hud::kBad : hud::kCyan, 800);
                dy += 24;
            }
        }
    } else {
        hud::draw_text(renderer, wx + 16, wy + 68, "SABOTAJES ACTIVOS Y REGISTRO DE OPERACIONES:", hud::kBrass, 560);
        int ry = wy + 88;
        const auto& sabs = ctx.intel->active_sabotages();
        if (sabs.empty()) {
            hud::draw_text(renderer, wx + 22, ry + 6, "No hay sabotajes activos en este momento.", hud::kMuted, 560);
            ry += 26;
        } else {
            for (const auto& s : sabs) {
                if (ry > wy + 240) break;
                hud::fill_rc(renderer, wx + 14, ry, kWinW - 28, 24, hud::kBgSub);
                hud::draw_text(renderer, wx + 22, ry + 8, s.summary, s.is_military ? hud::kBad : hud::kWarn, 800);
                ry += 26;
            }
        }
        hud::draw_text(renderer, wx + 16, wy + 266, "HISTORIAL RECIENTE DE INTELIGENCIA:", hud::kBrass, 500);
        int hy = wy + 286;
        const std::size_t ec = ctx.intel->event_count();
        for (std::size_t i = 0; i < ec && hy < wy + kWinH - 50; ++i) {
            const auto* ev = ctx.intel->recent_event(i);
            if (ev == nullptr) break;
            hud::fill_rc(renderer, wx + 14, hy, kWinW - 28, 22, (i % 2 == 0) ? hud::kBgSub : hud::kBgRowAlt);
            hud::draw_text(renderer, wx + 22, hy + 7, ev->summary,
                           ev->detected ? hud::kBad : (ev->succeeded ? hud::kGood : hud::kMuted), 800);
            hy += 24;
        }
    }

    hud::fill_rc(renderer, wx + 1, wy + kWinH - 24, kWinW - 2, 23, hud::kBgDeep);
    hud::fill_rc(renderer, wx + 1, wy + kWinH - 25, kWinW - 2, 1, hud::kBorder);
    hud::draw_text(renderer, wx + 14, wy + kWinH - 16,
                   ui.status_msg[0] ? ui.status_msg : "Recluta y asigna agentes a provincias rivales o usa contraespionaje en tus ciudades.",
                   ui.status_msg[0] ? hud::kBrass : hud::kMuted, kWinW - 28);
}

} // namespace engine::runtime
