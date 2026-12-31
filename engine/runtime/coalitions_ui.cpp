#include "engine/runtime/coalitions_ui.hpp"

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

constexpr const char* kCoalitionPresets[5] = {
    "Triple Entente",
    "Alianza Central",
    "Pacto del Norte",
    "Liga Balcánica",
    "Unión Imperial"
};

bool hit(int lx, int ly, int x, int y, int w, int h) noexcept {
    return lx >= x && lx < (x + w) && ly >= y && ly < (y + h);
}

void set_status(CoalitionsUiState& ui, const char* msg) noexcept {
    std::snprintf(ui.status_msg, sizeof(ui.status_msg), "%s", msg != nullptr ? msg : "");
}

std::uint8_t step_nation(const world::WorldMap& w, std::uint8_t cur, std::uint8_t skip, int dir) noexcept {
    const std::size_t n = w.nations.size();
    if (n <= 1) return cur;
    for (std::size_t tries = 0; tries < n; ++tries) {
        cur = static_cast<std::uint8_t>((static_cast<int>(cur) + dir + static_cast<int>(n)) % static_cast<int>(n));
        if (cur != skip && (w.provinces.empty() || !w.nations[cur].provinces.empty())) return cur;
    }
    return cur;
}

} // namespace

void handle_coalitions_ui_wheel(CoalitionsUiState& ui, int wheel_y) noexcept {
    if (wheel_y > 0) ui.scroll_row = std::max(0, ui.scroll_row - 1);
    else if (wheel_y < 0) ui.scroll_row += 1;
}

void handle_coalitions_ui_click(
    CoalitionsUiState& ui,
    CoalitionsUiContext& ctx,
    int lx,
    int ly) noexcept {
    if (ctx.world == nullptr || ctx.victory == nullptr) return;
    if (hit(lx, ly, kCloseX, kCloseY, 22, 18)) {
        if (ctx.close_requested != nullptr) *ctx.close_requested = true;
        return;
    }
    for (int i = 0; i < 4; ++i) {
        if (hit(lx, ly, kWinX + 12 + i * 124, kWinY + 34, 118, 22)) {
            ui.tab = static_cast<CoalitionsUiTab>(i);
            ui.scroll_row = 0;
            return;
        }
    }
    if (hit(lx, ly, kWinX + kWinW - 134, kWinY + 34, 120, 22)) {
        if (ctx.open_diplomacy_requested != nullptr) *ctx.open_diplomacy_requested = true;
        return;
    }

    const std::uint8_t me = ctx.player_nation_id;
    const auto* my_col = ctx.victory->nation_coalition(me);

    if (ui.tab == CoalitionsUiTab::MyCoalition) {
        if (my_col == nullptr) {
            if (hit(lx, ly, kWinX + 260, kWinY + 132, 34, 26)) {
                ui.name_preset_idx = (ui.name_preset_idx + 4) % 5;
                return;
            }
            if (hit(lx, ly, kWinX + 544, kWinY + 132, 34, 26)) {
                ui.name_preset_idx = (ui.name_preset_idx + 1) % 5;
                return;
            }
            if (hit(lx, ly, kWinX + 260, kWinY + 178, 318, 34)) {
                const auto err = ctx.victory->create_coalition(me, kCoalitionPresets[ui.name_preset_idx]);
                set_status(ui, err.is_ok() ? "Coalición creada con éxito." : ctx.victory->last_status_message());
                return;
            }
        } else {
            const bool is_leader = (my_col->leader_nation == me);
            // Selector de nación a invitar
            if (hit(lx, ly, kWinX + 462, kWinY + 148, 28, 24)) {
                ui.invite_target_nation = step_nation(*ctx.world, ui.invite_target_nation, me, -1);
                return;
            }
            if (hit(lx, ly, kWinX + 706, kWinY + 148, 28, 24)) {
                ui.invite_target_nation = step_nation(*ctx.world, ui.invite_target_nation, me, 1);
                return;
            }
            if (hit(lx, ly, kWinX + 742, kWinY + 148, 102, 24)) {
                const auto err = ctx.victory->invite_to_coalition(my_col->coalition_id, me, ui.invite_target_nation);
                set_status(ui, err.is_ok() ? "Invitación enviada." : ctx.victory->last_status_message());
                return;
            }

            // Objetivo coordinado
            if (hit(lx, ly, kWinX + 462, kWinY + 216, 28, 24)) {
                ui.coord_target_nation = step_nation(*ctx.world, ui.coord_target_nation, me, -1);
                return;
            }
            if (hit(lx, ly, kWinX + 706, kWinY + 216, 28, 24)) {
                ui.coord_target_nation = step_nation(*ctx.world, ui.coord_target_nation, me, 1);
                return;
            }
            if (hit(lx, ly, kWinX + 742, kWinY + 216, 102, 24)) {
                const auto err = ctx.victory->set_coordinated_target(
                    my_col->coalition_id, me, ui.coord_target_nation, world::kNoProvince,
                    my_col->mutual_defense_pledged, my_col->share_intel_pledged);
                set_status(ui, err.is_ok() ? "Objetivo estratégico fijado." : ctx.victory->last_status_message());
                return;
            }

            // Expulsar miembro (si es líder)
            if (is_leader) {
                int ry = kWinY + 162;
                for (std::uint8_t mid : my_col->members) {
                    if (mid != me && hit(lx, ly, kWinX + 354, ry + 6, 72, 20)) {
                        const auto err = ctx.victory->expel_member(me, mid, "Decisión del líder");
                        set_status(ui, err.is_ok() ? "Miembro expulsado." : ctx.victory->last_status_message());
                        return;
                    }
                    ry += 38;
                }
            }

            // Abandonar o Disolver
            if (hit(lx, ly, kWinX + 462, kWinY + 390, 180, 28)) {
                const auto err = ctx.victory->leave_coalition(me, "Salida voluntaria");
                set_status(ui, err.is_ok() ? "Has abandonado la coalición." : ctx.victory->last_status_message());
                return;
            }
            if (is_leader && hit(lx, ly, kWinX + 654, kWinY + 390, 190, 28)) {
                const auto err = ctx.victory->dissolve_coalition(my_col->coalition_id, me, "Disolución por el líder");
                set_status(ui, err.is_ok() ? "Coalición disuelta." : ctx.victory->last_status_message());
                return;
            }
        }
        return;
    }

    if (ui.tab == CoalitionsUiTab::Invitations) {
        const auto invs = ctx.victory->pending_invitations_for(me);
        int ry = kWinY + 88;
        for (const auto& inv : invs) {
            if (hit(lx, ly, kWinX + kWinW - 180, ry + 8, 76, 22)) {
                const auto err = ctx.victory->accept_invitation(inv.invitation_id, me);
                set_status(ui, err.is_ok() ? "¡Te has unido a la coalición!" : ctx.victory->last_status_message());
                return;
            }
            if (hit(lx, ly, kWinX + kWinW - 98, ry + 8, 76, 22)) {
                ctx.victory->reject_invitation(inv.invitation_id, me);
                set_status(ui, "Invitación rechazada.");
                return;
            }
            ry += 40;
        }
        return;
    }
}

void render_coalitions_ui(
    SDL_Renderer* renderer,
    const CoalitionsUiState& ui,
    const CoalitionsUiContext& ctx,
    int ox,
    int oy,
    int mouse_lx,
    int mouse_ly) noexcept {
    if (renderer == nullptr || ctx.world == nullptr || ctx.victory == nullptr) return;
    const int wx = ox + kWinX;
    const int wy = oy + kWinY;

    hud::fill_rc(renderer, wx - 4, wy - 4, kWinW + 8, kWinH + 8, hud::Color{6, 10, 14, 185});
    hud::draw_panel(renderer, wx, wy, kWinW, kWinH, true);

    hud::fill_rc(renderer, wx + 1, wy + 1, kWinW - 2, 28, hud::kBgDeep);
    hud::fill_rc(renderer, wx + 1, wy + 29, kWinW - 2, 1, hud::kBrassDim);
    hud::draw_nav_icon(renderer, wx + 10, wy + 9, hud::NavIcon::Coalitions, hud::kBrass);
    hud::draw_text(renderer, wx + 28, wy + 11, "COALICIONES, ÍNDICE DE PODER Y VICTORIA", hud::kBrass, 500);

    const auto& vcfg = ctx.victory->config();
    const auto& sum = ctx.victory->campaign_summary();
    char meta[96];
    std::snprintf(meta, sizeof(meta), "Meta solo: %d PV | Coalición: %d PV | Día %d",
                  vcfg.solo_vp_target, vcfg.coalition_vp_target, sum.elapsed_days + 1);
    hud::draw_text(renderer, wx + 530, wy + 11, meta, hud::kCream, 290);
    hud::draw_button_box(renderer, ox + kCloseX, oy + kCloseY, 22, 18, "X", false,
                         hit(mouse_lx, mouse_ly, kCloseX, kCloseY, 22, 18), hud::kCream);

    const std::uint8_t me = ctx.player_nation_id;
    const auto invs = ctx.victory->pending_invitations_for(me);
    const char* tabs[4] = {"MI COALICIÓN", "COALICIONES", "CLASIFICACIÓN", "INVITACIONES"};
    for (int i = 0; i < 4; ++i) {
        const bool act = (static_cast<int>(ui.tab) == i);
        const bool hov = hit(mouse_lx, mouse_ly, kWinX + 12 + i * 124, kWinY + 34, 118, 22);
        hud::draw_button_box(renderer, wx + 12 + i * 124, wy + 34, 118, 22, tabs[i], act, hov,
                             act ? hud::kBrass : hud::kCream);
        if (i == 3 && !invs.empty()) {
            hud::draw_badge(renderer, wx + 12 + i * 124 + 104, wy + 30, static_cast<int>(invs.size()), hud::kWarn);
        }
    }
    hud::draw_button_box(renderer, wx + kWinW - 134, wy + 34, 120, 22, "DIPLOMACIA ->", false,
                         hit(mouse_lx, mouse_ly, kWinX + kWinW - 134, kWinY + 34, 120, 22), hud::kCyan);

    if (ctx.tooltips != nullptr && mouse_lx >= 0 && mouse_ly >= 0) {
        if (hit(mouse_lx, mouse_ly, kWinX + 528, kWinY + 4, 294, 22)) {
            ctx.tooltips->set_hover_concept(mouse_lx, mouse_ly, ConceptId::VictoryPoints);
        } else if (hit(mouse_lx, mouse_ly, kWinX + kWinW - 134, kWinY + 34, 120, 22)) {
            ctx.tooltips->set_hover_simple(mouse_lx, mouse_ly, "DIPLOMACIA", "Regresa al panel de relaciones bilaterales y tratados.", nullptr, nullptr, nullptr, TooltipCardKind::Info);
        }
    }

    const auto* my_col = ctx.victory->nation_coalition(me);

    if (ui.tab == CoalitionsUiTab::MyCoalition) {
        if (my_col == nullptr) {
            hud::draw_panel(renderer, wx + 220, wy + 80, 424, 168, true);
            hud::draw_text(renderer, wx + 260, wy + 96, "NO PERTENECES A NINGUNA COALICIÓN", hud::kBrass, 340);
            hud::draw_text(renderer, wx + 260, wy + 112, "Funda una alianza para compartir visión e intel:", hud::kMuted, 340);
            hud::draw_button_box(renderer, wx + 260, wy + 132, 34, 26, "<", false, false, hud::kCream);
            hud::fill_rc(renderer, wx + 298, wy + 132, 242, 26, hud::kBgDeep);
            hud::draw_rc(renderer, wx + 298, wy + 132, 242, 26, hud::kBrassDim);
            hud::draw_text(renderer, wx + 324, wy + 141, kCoalitionPresets[ui.name_preset_idx], hud::kCream, 200);
            hud::draw_button_box(renderer, wx + 544, wy + 132, 34, 26, ">", false, false, hud::kCream);
            hud::draw_button_box(renderer, wx + 260, wy + 178, 318, 34, "FUNDAR COALICIÓN", true,
                                 hit(mouse_lx, mouse_ly, kWinX + 260, kWinY + 178, 318, 34), hud::kGood);

            // Resumen personal
            if (const auto* nst = ctx.victory->nation_state(me)) {
                hud::draw_panel(renderer, wx + 220, wy + 266, 424, 160, false);
                hud::draw_text(renderer, wx + 240, wy + 280, "TU PROGRESO NACIONAL ACTUAL:", hud::kBrass, 360);
                char l1[96], l2[96];
                std::snprintf(l1, sizeof(l1), "Puesto: #%d | PV: %d / %d | Territorio: %d%% (min %d%%)",
                              nst->current_rank, nst->victory_points, vcfg.solo_vp_target,
                              nst->territory_share_pct, vcfg.solo_min_territory_pct);
                std::snprintf(l2, sizeof(l2), "IP Total: %d (Terr %d | Eco %d | Mil %d | Mor %d)",
                              nst->power.total_power_index, nst->power.territory_score,
                              nst->power.economy_score, nst->power.military_score, nst->power.morale_score);
                hud::draw_text(renderer, wx + 240, wy + 302, l1, hud::kCream, 384);
                const int pct = (vcfg.solo_vp_target > 0) ? std::clamp((nst->victory_points * 100) / vcfg.solo_vp_target, 0, 100) : 0;
                hud::draw_bar(renderer, wx + 240, wy + 320, 384, 12, pct, hud::kBrass);
                hud::draw_text(renderer, wx + 240, wy + 344, l2, hud::kMuted, 384);
                hud::draw_text(renderer, wx + 240, wy + 368, "Las coaliciones permiten hasta 3 naciones aliadas.", hud::kCyan, 384);
                if (ctx.tooltips != nullptr && hit(mouse_lx, mouse_ly, kWinX + 220, kWinY + 266, 424, 160)) {
                    TooltipCard tc = build_power_index_card(ctx.tooltips->context(), me);
                    tc.add_concept_link("Puntos PV", ConceptId::VictoryPoints);
                    ctx.tooltips->set_hover(mouse_lx, mouse_ly, tc);
                }
            }
        } else {
            // Cabecera de mi coalición
            hud::draw_panel(renderer, wx + 16, wy + 68, kWinW - 32, 58, true);
            draw_flag_1908(renderer, wx + 26, wy + 78, 46, 32, my_col->leader_nation);
            hud::draw_text(renderer, wx + 84, wy + 78, my_col->name, hud::kBrass, 420);
            char cmeta[128];
            std::snprintf(cmeta, sizeof(cmeta), "Miembros: %zu/%zu | PV: %d/%d | Territorio: %d%% (min %d%%) | IP: %d",
                          my_col->members.size(), vcfg.max_coalition_members,
                          my_col->combined_victory_points, vcfg.coalition_vp_target,
                          my_col->combined_territory_pct, vcfg.coalition_min_territory_pct,
                          my_col->combined_power_index);
            hud::draw_text(renderer, wx + 84, wy + 94, cmeta, hud::kCream, 740);
            const int cpct = (vcfg.coalition_vp_target > 0)
                ? std::clamp((my_col->combined_victory_points * 100) / vcfg.coalition_vp_target, 0, 100) : 0;
            hud::draw_bar(renderer, wx + 84, wy + 109, 740, 8, cpct, hud::kGood);
            if (ctx.tooltips != nullptr && hit(mouse_lx, mouse_ly, kWinX + 16, kWinY + 68, kWinW - 32, 58)) {
                TooltipCard tc;
                tc.reset(TooltipCardKind::Breakdown, my_col->name, "Resumen de coalición");
                char buf_vp[40], buf_tr[40], buf_ip[40];
                std::snprintf(buf_vp, sizeof(buf_vp), "%d / %d", my_col->combined_victory_points, vcfg.coalition_vp_target);
                std::snprintf(buf_tr, sizeof(buf_tr), "%d%% (mín %d%%)", my_col->combined_territory_pct, vcfg.coalition_min_territory_pct);
                std::snprintf(buf_ip, sizeof(buf_ip), "%d", my_col->combined_power_index);
                tc.add_pair("PV combinados:", buf_vp, TooltipTone::Brass);
                tc.add_pair("Territorio:", buf_tr, my_col->combined_territory_pct >= vcfg.coalition_min_territory_pct ? TooltipTone::Good : TooltipTone::Warn);
                tc.add_pair("Índice de Poder:", buf_ip, TooltipTone::Cyan);
                tc.add_concept_link("Puntos PV", ConceptId::VictoryPoints);
                tc.add_concept_link("Índice Poder", ConceptId::PowerIndex);
                ctx.tooltips->set_hover(mouse_lx, mouse_ly, tc);
            }

            // Roster de miembros (izquierda)
            hud::draw_panel(renderer, wx + 16, wy + 136, 422, 304, false);
            hud::draw_text(renderer, wx + 28, wy + 146, "MIEMBROS DE LA COALICIÓN:", hud::kBrass, 300);
            int ry = wy + 162;
            const bool is_leader = (my_col->leader_nation == me);
            for (std::uint8_t mid : my_col->members) {
                if (mid >= ctx.world->nations.size()) continue;
                hud::fill_rc(renderer, wx + 24, ry, 406, 34, (mid == me) ? hud::kBgBtnActive : hud::kBgSub);
                hud::draw_rc(renderer, wx + 24, ry, 406, 34, (mid == my_col->leader_nation) ? hud::kBrass : hud::kBorder);
                draw_flag_1908(renderer, wx + 32, ry + 8, 26, 18, mid);
                hud::draw_text(renderer, wx + 66, ry + 7, ctx.world->nations[mid].name.c_str(), hud::kCream, 200);
                const auto* nst = ctx.victory->nation_state(mid);
                char msub[80];
                std::snprintf(msub, sizeof(msub), "%s | IP: %d | PV: %d",
                              (mid == my_col->leader_nation) ? "Líder" : "Miembro",
                              nst ? nst->power.total_power_index : 0,
                              nst ? nst->victory_points : 0);
                hud::draw_text(renderer, wx + 66, ry + 20, msub, hud::kMuted, 260);
                if (is_leader && mid != me) {
                    hud::draw_button_box(renderer, wx + 354, ry + 6, 72, 20, "EXPULSAR", false, false, hud::kBad);
                }
                if (ctx.tooltips != nullptr && hit(mouse_lx, mouse_ly, kWinX + 24, ry - oy, 406, 34)) {
                    ctx.tooltips->set_hover(mouse_lx, mouse_ly, build_power_index_card(ctx.tooltips->context(), mid));
                }
                ry += 38;
            }

            // Controles de coalición (derecha)
            hud::draw_panel(renderer, wx + 450, wy + 136, 398, 304, false);
            hud::draw_text(renderer, wx + 462, wy + 146, "INVITAR NACIÓN:", hud::kBrass, 220);
            const char* inv_name = (ui.invite_target_nation < ctx.world->nations.size())
                ? ctx.world->nations[ui.invite_target_nation].name.c_str() : "-";
            hud::draw_button_box(renderer, wx + 462, wy + 162, 28, 24, "<", false, false, hud::kCream);
            hud::fill_rc(renderer, wx + 494, wy + 162, 208, 24, hud::kBgDeep);
            hud::draw_rc(renderer, wx + 494, wy + 162, 208, 24, hud::kBorder);
            draw_flag_1908(renderer, wx + 500, wy + 167, 20, 14, ui.invite_target_nation);
            hud::draw_text(renderer, wx + 526, wy + 170, inv_name, hud::kCream, 170);
            hud::draw_button_box(renderer, wx + 706, wy + 162, 28, 24, ">", false, false, hud::kCream);
            hud::draw_button_box(renderer, wx + 742, wy + 162, 102, 24, "INVITAR", false, false, hud::kGood);

            hud::draw_text(renderer, wx + 462, wy + 200, "OBJETIVO ESTRATÉGICO COORDINADO:", hud::kBrass, 300);
            const char* c_name = (ui.coord_target_nation < ctx.world->nations.size())
                ? ctx.world->nations[ui.coord_target_nation].name.c_str() : "-";
            hud::draw_button_box(renderer, wx + 462, wy + 216, 28, 24, "<", false, false, hud::kCream);
            hud::fill_rc(renderer, wx + 494, wy + 216, 208, 24, hud::kBgDeep);
            hud::draw_rc(renderer, wx + 494, wy + 216, 208, 24, hud::kBorder);
            draw_flag_1908(renderer, wx + 500, wy + 221, 20, 14, ui.coord_target_nation);
            hud::draw_text(renderer, wx + 526, wy + 224, c_name, hud::kCream, 170);
            hud::draw_button_box(renderer, wx + 706, wy + 216, 28, 24, ">", false, false, hud::kCream);
            hud::draw_button_box(renderer, wx + 742, wy + 216, 102, 24, "FIJAR", false, false, hud::kWarn);

            hud::draw_text(renderer, wx + 462, wy + 266, "DEFENSA MUTUA: ACTIVA", hud::kGood, 240);
            hud::draw_text(renderer, wx + 462, wy + 284, "VISIÓN / INTEL COMPARTIDA: ACTIVA", hud::kCyan, 280);
            if (my_col->coordinated_target_nation < ctx.world->nations.size()) {
                char ct[96];
                std::snprintf(ct, sizeof(ct), "Foco actual: %s",
                              ctx.world->nations[my_col->coordinated_target_nation].name.c_str());
                hud::draw_text(renderer, wx + 462, wy + 308, ct, hud::kWarn, 340);
            }

            hud::draw_button_box(renderer, wx + 462, wy + 390, 180, 28, "ABANDONAR", false, false, hud::kWarn);
            if (is_leader) {
                hud::draw_button_box(renderer, wx + 654, wy + 390, 190, 28, "DISOLVER", false, false, hud::kCream, true);
            }
            if (ctx.tooltips != nullptr && mouse_lx >= 0 && mouse_ly >= 0) {
                if (hit(mouse_lx, mouse_ly, kWinX + 462, kWinY + 390, 180, 28)) {
                    ctx.tooltips->set_hover_simple(mouse_lx, mouse_ly, "ABANDONAR COALICIÓN",
                        "Sales de la alianza y pierdes visión e inteligencia compartidas.",
                        "Tu progreso de victoria vuelve a evaluarse en solitario.", nullptr, nullptr, TooltipCardKind::Action);
                } else if (is_leader && hit(mouse_lx, mouse_ly, kWinX + 654, kWinY + 390, 190, 28)) {
                    ctx.tooltips->set_hover_simple(mouse_lx, mouse_ly, "DISOLVER COALICIÓN",
                        "Acción exclusiva del líder: disuelve por completo el bloque.",
                        "Todos los miembros quedan independientes.", nullptr, nullptr, TooltipCardKind::Action);
                }
            }
        }
    } else if (ui.tab == CoalitionsUiTab::All) {
        const auto active = ctx.victory->active_coalitions();
        hud::draw_text(renderer, wx + 16, wy + 68, "COALICIONES ACTIVAS EN EUROPA:", hud::kBrass, 420);
        int ry = wy + 90;
        if (active.empty()) {
            hud::draw_text(renderer, wx + 24, ry + 12, "No existen coaliciones activas en este momento.", hud::kMuted, 600);
        } else {
            for (const auto* col : active) {
                if (col == nullptr || ry > wy + kWinH - 70) break;
                hud::fill_rc(renderer, wx + 16, ry, kWinW - 32, 50, hud::kBgSub);
                hud::draw_rc(renderer, wx + 16, ry, kWinW - 32, 50, hud::kBorder);
                draw_flag_1908(renderer, wx + 24, ry + 10, 32, 22, col->leader_nation);
                hud::draw_text(renderer, wx + 66, ry + 8, col->name, hud::kBrass, 300);
                char cm[128];
                std::snprintf(cm, sizeof(cm), "Miembros: %zu | IP: %d | PV: %d/%d | Terr: %d%%",
                              col->members.size(), col->combined_power_index,
                              col->combined_victory_points, vcfg.coalition_vp_target,
                              col->combined_territory_pct);
                hud::draw_text(renderer, wx + 66, ry + 24, cm, hud::kCream, 540);
                int fx = wx + 640;
                for (std::uint8_t mid : col->members) {
                    if (fx > wx + kWinW - 44) break;
                    draw_flag_1908(renderer, fx, ry + 16, 22, 14, mid);
                    fx += 26;
                }
                ry += 56;
            }
        }
    } else if (ui.tab == CoalitionsUiTab::Ranking) {
        const auto& rk = ctx.victory->national_ranking();
        hud::fill_rc(renderer, wx + 14, wy + 68, kWinW - 28, 22, hud::kBgDeep);
        hud::draw_text(renderer, wx + 22, wy + 75, "#", hud::kBrass, 24);
        hud::draw_text(renderer, wx + 54, wy + 75, "NACIÓN", hud::kBrass, 180);
        hud::draw_text(renderer, wx + 266, wy + 75, "PROV", hud::kBrass, 50);
        hud::draw_text(renderer, wx + 322, wy + 75, "TERR%", hud::kBrass, 50);
        hud::draw_text(renderer, wx + 382, wy + 75, "ÍNDICE DE PODER (DESGLOSE)", hud::kBrass, 260);
        hud::draw_text(renderer, wx + 690, wy + 75, "IP", hud::kBrass, 56);
        hud::draw_text(renderer, wx + 762, wy + 75, "PV", hud::kBrass, 64);

        const int max_rows = 14;
        const int max_s = std::max(0, static_cast<int>(rk.size()) - max_rows);
        const int sr = std::clamp(ui.scroll_row, 0, max_s);
        for (int ri = 0; ri < max_rows; ++ri) {
            const std::size_t idx = static_cast<std::size_t>(sr + ri);
            if (idx >= rk.size()) break;
            const auto& e = rk[idx];
            const int ry = wy + 92 + ri * 24;
            const bool is_me = (e.nation_id == me);
            const bool is_elim = (e.province_count == 0);
            hud::fill_rc(renderer, wx + 14, ry, kWinW - 28, 22,
                         is_me ? hud::kBgBtnActive : ((ri % 2 == 0) ? hud::kBgPanel : hud::kBgRowAlt));
            char rbuf[16];
            std::snprintf(rbuf, sizeof(rbuf), "%d", e.rank);
            const hud::Color row_col = is_elim ? hud::kMuted : (is_me ? hud::kBrass : hud::kCream);
            hud::draw_text(renderer, wx + 22, ry + 7, rbuf, row_col, 26);
            draw_flag_1908(renderer, wx + 52, ry + 4, 20, 13, e.nation_id);
            const char* nname = (e.nation_id < ctx.world->nations.size())
                ? ctx.world->nations[e.nation_id].name.c_str() : "-";
            hud::draw_text(renderer, wx + 78, ry + 7, nname, row_col, 180);

            char pv[16], tp[16], ip[16], vp[16];
            std::snprintf(pv, sizeof(pv), "%d", e.province_count);
            std::snprintf(tp, sizeof(tp), "%d%%", e.territory_share_pct);
            std::snprintf(ip, sizeof(ip), "%d", e.power_index);
            std::snprintf(vp, sizeof(vp), "%d", e.victory_points);
            hud::draw_text(renderer, wx + 266, ry + 7, pv, hud::kCream, 48);
            hud::draw_text(renderer, wx + 322, ry + 7, tp, hud::kMuted, 48);

            // Barra de desglose proporcional del poder (Territorio / Economía / Militar / Moral)
            const int tot = std::max(1, e.power_index);
            const int bx = wx + 382;
            const int bw = 280;
            hud::fill_rc(renderer, bx, ry + 6, bw, 10, hud::kBgDeep);
            const int w1 = (std::max(0, e.breakdown.territory_score) * bw) / tot;
            const int w2 = (std::max(0, e.breakdown.economy_score) * bw) / tot;
            const int w3 = (std::max(0, e.breakdown.military_score) * bw) / tot;
            const int w4 = std::max(0, bw - w1 - w2 - w3);
            hud::fill_rc(renderer, bx, ry + 6, w1, 10, hud::kBrass);
            hud::fill_rc(renderer, bx + w1, ry + 6, w2, 10, hud::kGood);
            hud::fill_rc(renderer, bx + w1 + w2, ry + 6, w3, 10, hud::kBad);
            hud::fill_rc(renderer, bx + w1 + w2 + w3, ry + 6, w4, 10, hud::kCyan);

            hud::draw_text(renderer, wx + 690, ry + 7, ip, hud::kCream, 60);
            hud::draw_text(renderer, wx + 762, ry + 7, vp, hud::kBrass, 64);

            if (ctx.tooltips != nullptr && hit(mouse_lx, mouse_ly, kWinX + 14, kWinY + 92 + ri * 24, kWinW - 28, 22)) {
                TooltipCard tc = build_power_index_card(ctx.tooltips->context(), e.nation_id);
                tc.add_concept_link("Puntos PV", ConceptId::VictoryPoints);
                ctx.tooltips->set_hover(mouse_lx, mouse_ly, tc);
            }
        }
        hud::draw_text(renderer, wx + 382, wy + 436, "Leyenda: Amarillo=Territorio | Verde=Eco | Rojo=Militar | Azul=Moral/Otros", hud::kMuted, 460);
    } else {
        hud::draw_text(renderer, wx + 16, wy + 68, "INVITACIONES A COALICIONES:", hud::kBrass, 360);
        int ry = wy + 90;
        if (invs.empty()) {
            hud::draw_text(renderer, wx + 24, ry + 10, "No tienes invitaciones pendientes.", hud::kMuted, 500);
        } else {
            for (const auto& inv : invs) {
                if (ry > wy + kWinH - 64) break;
                hud::fill_rc(renderer, wx + 14, ry, kWinW - 28, 36, hud::kBgSub);
                hud::draw_rc(renderer, wx + 14, ry, kWinW - 28, 36, hud::kBorder);
                draw_flag_1908(renderer, wx + 20, ry + 10, 22, 14, inv.inviter_nation);
                const auto* col = ctx.victory->find_coalition(inv.coalition_id);
                char line[128];
                std::snprintf(line, sizeof(line), "Invitación a: %s", col ? col->name : "Coalición");
                hud::draw_text(renderer, wx + 48, ry + 12, line, hud::kCream, 540);
                hud::draw_button_box(renderer, wx + kWinW - 180, ry + 8, 76, 22, "ACEPTAR", false, false, hud::kGood);
                hud::draw_button_box(renderer, wx + kWinW - 98, ry + 8, 76, 22, "RECHAZAR", false, false, hud::kBad);
                ry += 40;
            }
        }
    }

    hud::fill_rc(renderer, wx + 1, wy + kWinH - 24, kWinW - 2, 23, hud::kBgDeep);
    hud::fill_rc(renderer, wx + 1, wy + kWinH - 25, kWinW - 2, 1, hud::kBorder);
    hud::draw_text(renderer, wx + 14, wy + kWinH - 16,
                   ui.status_msg[0] ? ui.status_msg : "Crea o únete a una coalición para coordinar victorias y compartir mapa.",
                   ui.status_msg[0] ? hud::kBrass : hud::kMuted, kWinW - 28);
}

} // namespace engine::runtime
