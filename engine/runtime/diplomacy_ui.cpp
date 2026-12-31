#include "engine/runtime/diplomacy_ui.hpp"

#include <SDL.h>

#include <algorithm>
#include <cstdio>
#include <vector>

#include "engine/ai/ai_manager.hpp"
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

constexpr int kListX = kWinX + 12;
constexpr int kListY = kWinY + 90;
constexpr int kListW = 416;
constexpr int kRowH = 26;
constexpr int kMaxRows = 13;

constexpr int kDossierX = kWinX + 440;
constexpr int kDossierY = kWinY + 62;
constexpr int kDossierW = 412;
constexpr int kDossierH = 382;

std::vector<std::uint8_t> build_filtered_nations(
    const DiplomacyUiState& ui,
    const DiplomacyUiContext& ctx) {
    std::vector<std::uint8_t> out;
    if (ctx.world == nullptr || ctx.diplo == nullptr) return out;
    const std::size_t n = ctx.world->nations.size();
    for (std::size_t i = 0; i < n; ++i) {
        const auto nid = static_cast<std::uint8_t>(i);
        if (nid == ctx.player_nation_id) continue;
        if (!ctx.world->provinces.empty() && ctx.world->nations[nid].provinces.empty()) continue;
        const auto& rel = ctx.diplo->relation(ctx.player_nation_id, nid);
        if (ui.filter_mode == 1 && rel.state != ai::DiplomaticState::War) continue;
        if (ui.filter_mode == 2 &&
            rel.state != ai::DiplomaticState::Alliance &&
            rel.state != ai::DiplomaticState::NonAggression &&
            rel.state != ai::DiplomaticState::RightOfPassage) continue;
        if (ui.filter_mode == 3 && rel.state != ai::DiplomaticState::Neutral &&
            rel.state != ai::DiplomaticState::Ceasefire) continue;
        out.push_back(nid);
    }
    return out;
}

hud::Color state_color(ai::DiplomaticState st) noexcept {
    switch (st) {
        case ai::DiplomaticState::War:            return hud::kBad;
        case ai::DiplomaticState::Alliance:       return hud::kGood;
        case ai::DiplomaticState::RightOfPassage: return hud::kCyan;
        case ai::DiplomaticState::NonAggression:  return hud::kBrass;
        case ai::DiplomaticState::Ceasefire:      return hud::kWarn;
        case ai::DiplomaticState::Neutral:
        default:                                  return hud::kMuted;
    }
}

hud::Color personality_color(ai::PersonalityType p) noexcept {
    switch (p) {
        case ai::PersonalityType::Expansionist: return hud::kBad;
        case ai::PersonalityType::Militarist:   return hud::kWarn;
        case ai::PersonalityType::Opportunist:  return hud::Color{228, 128, 64, 255};
        case ai::PersonalityType::Defensive:    return hud::kCyan;
        case ai::PersonalityType::Industrial:   return hud::kBrass;
        case ai::PersonalityType::Diplomatic:   return hud::kGood;
        case ai::PersonalityType::Balanced:
        default:                                return hud::kCream;
    }
}

const char* personality_short_es(ai::PersonalityType p) noexcept {
    switch (p) {
        case ai::PersonalityType::Expansionist: return "EXP";
        case ai::PersonalityType::Defensive:    return "DEF";
        case ai::PersonalityType::Industrial:   return "IND";
        case ai::PersonalityType::Militarist:   return "MIL";
        case ai::PersonalityType::Diplomatic:   return "DIP";
        case ai::PersonalityType::Opportunist:  return "OPO";
        case ai::PersonalityType::Balanced:
        default:                                return "EQU";
    }
}

const char* personality_desc_es(ai::PersonalityType p) noexcept {
    switch (p) {
        case ai::PersonalityType::Expansionist: return "Conquista vecinos débiles y evita aliar presas ricas en recursos.";
        case ai::PersonalityType::Defensive:    return "Prioriza fortalezas, reservas y estabilidad antes de expandir.";
        case ai::PersonalityType::Industrial:   return "Invierte en fábricas, energía y logística ferroviaria.";
        case ai::PersonalityType::Militarist:   return "Acumula armas combinadas y aprovecha ventanas ofensivas.";
        case ai::PersonalityType::Diplomatic:   return "Busca coaliciones regionales equilibradas y pactos duraderos.";
        case ai::PersonalityType::Opportunist:  return "Puede traicionar socios débiles o expuestos por ventaja clara.";
        case ai::PersonalityType::Balanced:
        default:                                return "Combina desarrollo económico, defensa y diplomacia pragmática.";
    }
}

bool is_personality_discovered(
    const DiplomacyUiContext& ctx,
    std::uint8_t me,
    std::uint8_t other) noexcept {
    if (ctx.ai == nullptr || ctx.diplo == nullptr) return false;
    if (ctx.reveal_all_personalities) return true;
    const auto& rel = ctx.diplo->relation(me, other);
    if (rel.state != ai::DiplomaticState::Neutral) return true;
    if (rel.wars_fought > 0U || rel.treaties_honored > 0U || rel.treaties_broken > 0U) return true;
    if (rel.opinion != 0 || rel.trust != 50) return true;
    if (ctx.diplo->has_unilateral_rop(me, other) || ctx.diplo->has_unilateral_rop(other, me)) return true;
    if (ctx.diplo->has_unilateral_vision(me, other) || ctx.diplo->has_unilateral_vision(other, me)) return true;
    if (ctx.diplo->has_unilateral_intel(me, other) || ctx.diplo->has_unilateral_intel(other, me)) return true;
    if (ctx.diplo->is_embargoed_by(me, other) || ctx.diplo->is_embargoed_by(other, me)) return true;
    if (ctx.victory != nullptr &&
        ctx.victory->nation_coalition(me) != nullptr &&
        ctx.victory->nation_coalition(me) == ctx.victory->nation_coalition(other)) {
        return true;
    }
    if (const auto* fi = ctx.ai->intelligence().foreign_intel(me, other)) {
        if (fi->level != ai::KnowledgeLevel::Unknown) return true;
    }
    return false;
}

void set_status(DiplomacyUiState& ui, const char* msg) noexcept {
    std::snprintf(ui.status_msg, sizeof(ui.status_msg), "%s", msg != nullptr ? msg : "");
}

bool hit(int lx, int ly, int x, int y, int w, int h) noexcept {
    return lx >= x && lx < (x + w) && ly >= y && ly < (y + h);
}

void draw_toggle_pill(
    SDL_Renderer* r,
    int x,
    int y,
    int w,
    int h,
    const char* label,
    bool active,
    bool hov,
    hud::Color active_col) noexcept {
    hud::fill_rc(r, x, y, w, h, active ? hud::Color{38, 62, 54, 255} : (hov ? hud::kBgBtnHover : hud::kBgSub));
    hud::draw_rc(r, x, y, w, h, active ? active_col : (hov ? hud::kBorderLight : hud::kBorder));
    hud::fill_rc(r, x + 6, y + (h - 8) / 2, 8, 8, active ? active_col : hud::kBgDeep);
    hud::draw_rc(r, x + 6, y + (h - 8) / 2, 8, 8, active ? hud::kCream : hud::kBorder);
    hud::draw_text(r, x + 20, y + (h - 7) / 2, label, active ? hud::kCream : hud::kMuted, w - 24);
}

std::uint8_t find_call_to_arms_target(
    const DiplomacyUiContext& ctx,
    std::uint8_t me,
    std::uint8_t tgt) noexcept {
    if (ctx.world == nullptr || ctx.diplo == nullptr) return world::kNoNation;
    const auto& rel_tgt = ctx.diplo->relation(me, tgt);
    const bool eligible_bond = (rel_tgt.state == ai::DiplomaticState::Alliance ||
                                rel_tgt.state == ai::DiplomaticState::RightOfPassage ||
                                rel_tgt.state == ai::DiplomaticState::NonAggression ||
                                rel_tgt.opinion >= 20);
    if (!eligible_bond) return world::kNoNation;
    const std::size_t n = ctx.world->nations.size();
    std::uint8_t fallback = world::kNoNation;
    for (std::size_t i = 0; i < n; ++i) {
        const auto enemy = static_cast<std::uint8_t>(i);
        if (enemy == me || enemy == tgt) continue;
        if (!ctx.world->provinces.empty() && ctx.world->nations[enemy].provinces.empty()) continue;
        if (!ctx.diplo->is_at_war(me, enemy) || ctx.diplo->is_at_war(tgt, enemy)) continue;
        if (!ctx.diplo->relation(me, enemy).initiated_war) {
            return enemy; // Priorizar guerra defensiva si nos atacaron
        }
        if (fallback == world::kNoNation) fallback = enemy;
    }
    return fallback;
}

} // namespace

void handle_diplomacy_ui_wheel(DiplomacyUiState& ui, int wheel_y) noexcept {
    if (wheel_y > 0) ui.scroll_row = std::max(0, ui.scroll_row - 1);
    else if (wheel_y < 0) ui.scroll_row += 1;
}

void handle_diplomacy_ui_click(
    DiplomacyUiState& ui,
    DiplomacyUiContext& ctx,
    int lx,
    int ly) noexcept {
    if (ctx.world == nullptr || ctx.diplo == nullptr) return;

    // Botón cerrar
    if (hit(lx, ly, kCloseX, kCloseY, 22, 18)) {
        if (ctx.close_requested != nullptr) *ctx.close_requested = true;
        return;
    }

    // Pestañas superiores
    const char* tab_names[4] = {"NACIONES", "PROPUESTAS", "TRATADOS", "HISTORIAL"};
    (void)tab_names;
    for (int i = 0; i < 4; ++i) {
        if (hit(lx, ly, kWinX + 12 + i * 116, kWinY + 34, 110, 22)) {
            ui.tab = static_cast<DiplomacyUiTab>(i);
            ui.scroll_row = 0;
            ui.confirm_war = false;
            return;
        }
    }

    // Accesos rápidos a Coaliciones e Inteligencia
    if (hit(lx, ly, kWinX + kWinW - 224, kWinY + 34, 102, 22)) {
        if (ctx.open_coalitions_requested != nullptr) *ctx.open_coalitions_requested = true;
        return;
    }
    if (hit(lx, ly, kWinX + kWinW - 116, kWinY + 34, 102, 22)) {
        if (ctx.open_intel_requested != nullptr) *ctx.open_intel_requested = true;
        return;
    }

    const std::uint8_t me = ctx.player_nation_id;

    if (ui.tab == DiplomacyUiTab::Nations) {
        // Filtros
        for (int fi = 0; fi < 4; ++fi) {
            if (hit(lx, ly, kListX + fi * 102, kWinY + 64, 98, 20)) {
                ui.filter_mode = static_cast<std::uint8_t>(fi);
                ui.scroll_row = 0;
                return;
            }
        }

        const auto list = build_filtered_nations(ui, ctx);
        const int max_scroll = std::max(0, static_cast<int>(list.size()) - kMaxRows);
        ui.scroll_row = std::clamp(ui.scroll_row, 0, max_scroll);

        // Selección de fila
        for (int ri = 0; ri < kMaxRows; ++ri) {
            const std::size_t idx = static_cast<std::size_t>(ui.scroll_row + ri);
            if (idx >= list.size()) break;
            if (hit(lx, ly, kListX, kListY + ri * kRowH, kListW, kRowH - 2)) {
                ui.selected_nation = list[idx];
                ui.confirm_war = false;
                return;
            }
        }

        // Scroll flechas
        if (hit(lx, ly, kListX + kListW - 56, kWinY + 436, 26, 18)) {
            ui.scroll_row = std::max(0, ui.scroll_row - 4);
            return;
        }
        if (hit(lx, ly, kListX + kListW - 26, kWinY + 436, 26, 18)) {
            ui.scroll_row = std::min(max_scroll, ui.scroll_row + 4);
            return;
        }

        // Acciones dentro del expediente diplomático
        const std::uint8_t tgt = ui.selected_nation;
        if (tgt >= ctx.world->nations.size() || tgt == me ||
            (!ctx.world->provinces.empty() && ctx.world->nations[tgt].provinces.empty())) return;
        const auto& rel = ctx.diplo->relation(me, tgt);

        const int dx = kDossierX + 14;
        const int bw = 186;

        // Concesiones unilaterales (4 switches)
        if (hit(lx, ly, dx, kDossierY + 178, bw, 24)) {
            const bool cur = ctx.diplo->has_unilateral_rop(me, tgt);
            if (ctx.diplo->set_right_of_passage(me, tgt, !cur, 0, "Decisión diplomática")) {
                set_status(ui, !cur ? "Derecho de paso concedido." : "Derecho de paso revocado.");
            } else {
                set_status(ui, "No se pudo modificar el derecho de paso.");
            }
            return;
        }
        if (hit(lx, ly, dx + 196, kDossierY + 178, bw, 24)) {
            const bool cur = ctx.diplo->has_unilateral_vision(me, tgt);
            if (ctx.diplo->set_shared_vision(me, tgt, !cur, 0, "Decisión diplomática")) {
                set_status(ui, !cur ? "Visión de mapa compartida." : "Visión de mapa retirada.");
            } else {
                set_status(ui, "No se pudo modificar la visión compartida.");
            }
            return;
        }
        if (hit(lx, ly, dx, kDossierY + 208, bw, 24)) {
            const bool cur = ctx.diplo->has_unilateral_intel(me, tgt);
            if (ctx.diplo->set_shared_intel(me, tgt, !cur, 0, "Decisión diplomática")) {
                set_status(ui, !cur ? "Inteligencia compartida activada." : "Inteligencia compartida revocada.");
            } else {
                set_status(ui, "No se pudo modificar la inteligencia compartida.");
            }
            return;
        }
        if (hit(lx, ly, dx + 196, kDossierY + 208, bw, 24)) {
            const bool cur = ctx.diplo->is_embargoed_by(me, tgt);
            if (ctx.diplo->set_trade_embargo(me, tgt, !cur, 0, "Política comercial")) {
                set_status(ui, !cur ? "Embargo comercial impuesto." : "Embargo comercial levantado.");
            } else {
                set_status(ui, "No se pudo modificar el embargo comercial.");
            }
            return;
        }

        // Propuestas formales bilaterales
        if (hit(lx, ly, dx, kDossierY + 260, bw, 24)) {
            const auto kind = (rel.state == ai::DiplomaticState::War)
                ? ai::DiplomaticProposalKind::Peace
                : ai::DiplomaticProposalKind::NonAggression;
            if (ctx.diplo->propose_agreement(me, tgt, kind, "Propuesta diplomática")) {
                set_status(ui, (kind == ai::DiplomaticProposalKind::Peace)
                    ? "Oferta de paz enviada." : "Pacto de no agresión propuesto.");
            } else {
                set_status(ui, "Propuesta rechazada o en espera.");
            }
            return;
        }
        if (hit(lx, ly, dx + 196, kDossierY + 260, bw, 24)) {
            if (ctx.diplo->propose_agreement(me, tgt, ai::DiplomaticProposalKind::RightOfPassage, "Tránsito bilateral")) {
                set_status(ui, "Propuesta de derecho de paso enviada.");
            } else {
                set_status(ui, "No se pudo proponer derecho de paso.");
            }
            return;
        }
        if (hit(lx, ly, dx, kDossierY + 290, bw, 24)) {
            if (ctx.diplo->propose_agreement(me, tgt, ai::DiplomaticProposalKind::Alliance, "Alianza estratégica")) {
                set_status(ui, "Propuesta de alianza enviada.");
            } else {
                set_status(ui, "Relación insuficiente para alianza.");
            }
            return;
        }
        if (hit(lx, ly, dx + 196, kDossierY + 290, bw, 24)) {
            if (ctx.diplo->break_treaty(me, tgt, "Ruptura unilateral")) {
                set_status(ui, "Tratado bilateral roto.");
            } else {
                set_status(ui, "No hay tratado activo que romper.");
            }
            return;
        }

        // Botón Declarar Guerra (con doble confirmación) y Llamar a las Armas
        if (rel.state != ai::DiplomaticState::War) {
            const std::uint8_t call_enemy = find_call_to_arms_target(ctx, me, tgt);
            const bool can_call = (call_enemy != world::kNoNation);
            const int war_w = can_call ? 186 : 382;
            if (hit(lx, ly, dx, kDossierY + 326, war_w, 28)) {
                if (!ui.confirm_war) {
                    ui.confirm_war = true;
                    set_status(ui, "Pulsa de nuevo para confirmar la declaración de guerra.");
                } else {
                    ui.confirm_war = false;
                    if (ctx.diplo->declare_war(me, tgt, true, "Declaración formal de guerra")) {
                        set_status(ui, "¡Guerra declarada formalmente!");
                    } else {
                        set_status(ui, "No se pudo declarar la guerra.");
                    }
                }
                return;
            }
            if (can_call && hit(lx, ly, dx + 196, kDossierY + 326, 186, 28)) {
                const bool is_def = !ctx.diplo->relation(me, call_enemy).initiated_war;
                if (ctx.diplo->propose_call_to_arms(
                        me, tgt, call_enemy, is_def,
                        is_def ? "ayuda defensiva ante agresión" : "apoyo en campaña ofensiva")) {
                    char cmsg[128];
                    std::snprintf(cmsg, sizeof(cmsg), "Llamada a las armas enviada vs %s.",
                                  ctx.diplo->nation_name(call_enemy).c_str());
                    set_status(ui, cmsg);
                } else {
                    set_status(ui, "No se pudo enviar la llamada a las armas.");
                }
                return;
            }
        }
        return;
    }

    if (ui.tab == DiplomacyUiTab::Proposals) {
        const auto inc = ctx.diplo->pending_proposals_for(me);
        int ry = kWinY + 88;
        for (std::size_t i = 0; i < inc.size() && ry < kWinY + 260; ++i) {
            if (hit(lx, ly, kWinX + kWinW - 180, ry + 8, 76, 22)) {
                if (ctx.diplo->accept_proposal(inc[i].proposal_id, "Aceptado por jugador")) {
                    set_status(ui, "Propuesta diplomática aceptada.");
                } else {
                    set_status(ui, "No se pudo aceptar la propuesta.");
                }
                return;
            }
            if (hit(lx, ly, kWinX + kWinW - 98, ry + 8, 76, 22)) {
                if (ctx.diplo->reject_proposal(inc[i].proposal_id, "Rechazado por jugador")) {
                    set_status(ui, "Propuesta rechazada.");
                }
                return;
            }
            ry += 40;
        }
        return;
    }

    if (ui.tab == DiplomacyUiTab::Treaties) {
        const auto& trs = ctx.diplo->active_treaties();
        int ry = kWinY + 88;
        for (const auto& tr : trs) {
            if (tr.status != ai::TreatyStatus::Active) continue;
            if (tr.nation_a != me && tr.nation_b != me) continue;
            if (ry > kWinY + kWinH - 72) break;
            if (hit(lx, ly, kWinX + kWinW - 110, ry + 8, 86, 22)) {
                if (ctx.diplo->breach_active_treaty(me, tr.treaty_id, "Ruptura decidida por el jugador")) {
                    set_status(ui, "Tratado incumplido (penalización diplomática aplicada).");
                }
                return;
            }
            ry += 38;
        }
        return;
    }
}

void render_diplomacy_ui(
    SDL_Renderer* renderer,
    const DiplomacyUiState& ui,
    const DiplomacyUiContext& ctx,
    int ox,
    int oy,
    int mouse_lx,
    int mouse_ly) noexcept {
    if (renderer == nullptr || ctx.world == nullptr || ctx.diplo == nullptr) return;
    const int wx = ox + kWinX;
    const int wy = oy + kWinY;

    hud::fill_rc(renderer, wx - 4, wy - 4, kWinW + 8, kWinH + 8, hud::Color{6, 10, 14, 185});
    hud::draw_panel(renderer, wx, wy, kWinW, kWinH, true);

    // Encabezado
    hud::fill_rc(renderer, wx + 1, wy + 1, kWinW - 2, 28, hud::kBgDeep);
    hud::fill_rc(renderer, wx + 1, wy + 29, kWinW - 2, 1, hud::kBrassDim);
    hud::draw_nav_icon(renderer, wx + 10, wy + 9, hud::NavIcon::Diplomacy, hud::kBrass);
    hud::draw_text(renderer, wx + 28, wy + 11, "DIPLOMACIA Y RELACIONES EXTERIORES", hud::kBrass, 420);

    const std::uint8_t me = ctx.player_nation_id;
    char hdr_stats[96];
    std::snprintf(hdr_stats, sizeof(hdr_stats), "Guerras: %u | Aliados: %u | Popularidad: %d%%",
                  ctx.diplo->count_active_wars(me),
                  ctx.diplo->count_allies(me),
                  ctx.diplo->global_popularity(me));
    hud::draw_text(renderer, wx + 468, wy + 11, hdr_stats, hud::kCream, 340);
    hud::draw_button_box(renderer, ox + kCloseX, oy + kCloseY, 22, 18, "X", false,
                         hit(mouse_lx, mouse_ly, kCloseX, kCloseY, 22, 18), hud::kCream);

    // Pestañas
    const char* tabs[4] = {"NACIONES", "PROPUESTAS", "TRATADOS", "HISTORIAL"};
    const auto inc = ctx.diplo->pending_proposals_for(me);
    for (int i = 0; i < 4; ++i) {
        const bool active = (static_cast<int>(ui.tab) == i);
        const bool hov = hit(mouse_lx, mouse_ly, kWinX + 12 + i * 116, kWinY + 34, 110, 22);
        hud::draw_button_box(renderer, wx + 12 + i * 116, wy + 34, 110, 22, tabs[i], active, hov,
                             active ? hud::kBrass : hud::kCream);
        if (i == 1 && !inc.empty()) {
            hud::draw_badge(renderer, wx + 12 + i * 116 + 96, wy + 30, static_cast<int>(inc.size()), hud::kWarn);
        }
    }
    hud::draw_button_box(renderer, wx + kWinW - 224, wy + 34, 102, 22, "COALICIONES ->", false,
                         hit(mouse_lx, mouse_ly, kWinX + kWinW - 224, kWinY + 34, 102, 22), hud::kCyan);
    hud::draw_button_box(renderer, wx + kWinW - 116, wy + 34, 102, 22, "INTELIGENCIA ->", false,
                         hit(mouse_lx, mouse_ly, kWinX + kWinW - 116, kWinY + 34, 102, 22), hud::kCream);

    if (ctx.tooltips != nullptr && mouse_lx >= 0 && mouse_ly >= 0) {
        static constexpr const char* kTabDesc[4] = {
            "Lista de potencias, estado diplomático, barras de opinión y acciones bilaterales.",
            "Propuestas recibidas pendientes de respuesta y ofertas enviadas.",
            "Tratados bilaterales vigentes que pueden mantenerse o romperse.",
            "Registro cronológico de eventos diplomáticos y traiciones recientes."
        };
        for (int ti = 0; ti < 4; ++ti) {
            if (hit(mouse_lx, mouse_ly, kWinX + 12 + ti * 116, kWinY + 34, 110, 22)) {
                ctx.tooltips->set_hover_simple(mouse_lx, mouse_ly, tabs[ti], kTabDesc[ti], nullptr, nullptr, nullptr, TooltipCardKind::Info);
            }
        }
        if (hit(mouse_lx, mouse_ly, kWinX + kWinW - 224, kWinY + 34, 102, 22)) {
            ctx.tooltips->set_hover_simple(mouse_lx, mouse_ly, "COALICIONES", "Abre el panel de bloques, Índice de Poder y Puntos de Victoria.", nullptr, nullptr, nullptr, TooltipCardKind::Info);
        } else if (hit(mouse_lx, mouse_ly, kWinX + kWinW - 116, kWinY + 34, 102, 22)) {
            ctx.tooltips->set_hover_simple(mouse_lx, mouse_ly, "INTELIGENCIA", "Abre el servicio de espionaje, agentes y sabotajes.", nullptr, nullptr, nullptr, TooltipCardKind::Info);
        }
    }

    if (ui.tab == DiplomacyUiTab::Nations) {
        // Filtros
        const char* flbls[4] = {"TODAS", "EN GUERRA", "ALIADAS", "NEUTRALES"};
        for (int fi = 0; fi < 4; ++fi) {
            const bool act = (ui.filter_mode == static_cast<std::uint8_t>(fi));
            hud::draw_button_box(renderer, ox + kListX + fi * 102, oy + kWinY + 64, 98, 20, flbls[fi],
                                 act, hit(mouse_lx, mouse_ly, kListX + fi * 102, kWinY + 64, 98, 20),
                                 act ? hud::kBrass : hud::kMuted);
        }

        const auto list = build_filtered_nations(ui, ctx);
        const int max_scroll = std::max(0, static_cast<int>(list.size()) - kMaxRows);
        const int sr = std::clamp(ui.scroll_row, 0, max_scroll);

        hud::fill_rc(renderer, ox + kListX, oy + kListY - 2, kListW, kMaxRows * kRowH + 4, hud::kBgDeep);
        hud::draw_rc(renderer, ox + kListX, oy + kListY - 2, kListW, kMaxRows * kRowH + 4, hud::kBorder);

        for (int ri = 0; ri < kMaxRows; ++ri) {
            const std::size_t idx = static_cast<std::size_t>(sr + ri);
            if (idx >= list.size()) break;
            const std::uint8_t nid = list[idx];
            const auto& wn = ctx.world->nations[nid];
            const auto& rel = ctx.diplo->relation(me, nid);
            const int ry = oy + kListY + ri * kRowH;
            const bool sel = (nid == ui.selected_nation);
            const bool hov = hit(mouse_lx, mouse_ly, kListX, kListY + ri * kRowH, kListW, kRowH - 2);
            hud::fill_rc(renderer, ox + kListX + 2, ry, kListW - 4, kRowH - 2,
                         sel ? hud::kBgBtnActive : (hov ? hud::kBgBtnHover : ((ri % 2 == 0) ? hud::kBgPanel : hud::kBgRowAlt)));
            if (sel) hud::draw_rc(renderer, ox + kListX + 2, ry, kListW - 4, kRowH - 2, hud::kBrass);

            draw_flag_1908(renderer, ox + kListX + 6, ry + 5, 22, 14, nid);
            hud::draw_text(renderer, ox + kListX + 34, ry + 8, wn.name.c_str(), sel ? hud::kBrass : hud::kCream, 120);

            // Marca compacta de personalidad descubierta
            if (ctx.ai != nullptr) {
                if (is_personality_discovered(ctx, me, nid)) {
                    if (const auto* na = ctx.ai->nation_ai(nid)) {
                        const auto ptype = na->personality.profile();
                        hud::draw_text(renderer, ox + kListX + 156, ry + 8,
                                       personality_short_es(ptype), personality_color(ptype), 26);
                    }
                } else {
                    hud::draw_text(renderer, ox + kListX + 158, ry + 8, "?", hud::kMuted, 20);
                }
            }

            const hud::Color sc = state_color(rel.state);
            hud::draw_text(renderer, ox + kListX + 186, ry + 8, ai::diplomatic_state_es(rel.state), sc, 102);

            // Mini barra de opinión (-100..100 -> 0..100)
            const int op_pct = std::clamp((rel.opinion + 100) / 2, 0, 100);
            hud::draw_bar(renderer, ox + kListX + 292, ry + 8, 56, 8, op_pct,
                          rel.opinion >= 20 ? hud::kGood : (rel.opinion <= -20 ? hud::kBad : hud::kWarn));
            char op_s[12];
            std::snprintf(op_s, sizeof(op_s), "%+d", rel.opinion);
            hud::draw_text(renderer, ox + kListX + 354, ry + 8, op_s, hud::kMuted, 34);

            // Indicador de embargo / paso / visión
            if (ctx.diplo->is_embargoed_by(me, nid)) {
                hud::fill_rc(renderer, ox + kListX + 394, ry + 8, 6, 6, hud::kBad);
            } else if (ctx.diplo->has_unilateral_vision(me, nid)) {
                hud::fill_rc(renderer, ox + kListX + 394, ry + 8, 6, 6, hud::kCyan);
            } else if (ctx.diplo->has_unilateral_rop(me, nid)) {
                hud::fill_rc(renderer, ox + kListX + 394, ry + 8, 6, 6, hud::kGood);
            }

            if (hov && ctx.tooltips != nullptr) {
                TooltipCard tc = build_diplo_opinion_card(ctx.tooltips->context(), me, nid);
                tc.add_drill_link("Confianza", TooltipDrillKind::DiploTrust, me, nid);
                tc.add_drill_link("Fricción", TooltipDrillKind::DiploFriction, me, nid);
                ctx.tooltips->set_hover(mouse_lx, mouse_ly, tc);
            }
        }

        char pg[48];
        std::snprintf(pg, sizeof(pg), "%zu naciones (mostrando %d-%d)",
                      list.size(), list.empty() ? 0 : sr + 1,
                      std::min(static_cast<int>(list.size()), sr + kMaxRows));
        hud::draw_text(renderer, ox + kListX + 4, oy + kWinY + 441, pg, hud::kMuted, 320);
        hud::draw_button_box(renderer, ox + kListX + kListW - 56, oy + kWinY + 436, 26, 18, "^", false, false, hud::kCream);
        hud::draw_button_box(renderer, ox + kListX + kListW - 26, oy + kWinY + 436, 26, 18, "v", false, false, hud::kCream);

        // Expediente diplomático derecho
        hud::draw_panel(renderer, ox + kDossierX, oy + kDossierY, kDossierW, kDossierH, false);
        if (ui.selected_nation < ctx.world->nations.size() && ui.selected_nation != me &&
            (ctx.world->provinces.empty() || !ctx.world->nations[ui.selected_nation].provinces.empty())) {
            const std::uint8_t tgt = ui.selected_nation;
            const auto& wn = ctx.world->nations[tgt];
            const auto& rel = ctx.diplo->relation(me, tgt);
            const auto& meta = ctx.diplo->political_meta(tgt);

            draw_flag_1908(renderer, ox + kDossierX + 14, oy + kDossierY + 14, 58, 38, tgt);
            hud::draw_rc(renderer, ox + kDossierX + 14, oy + kDossierY + 14, 58, 38, hud::kBrassDim);
            hud::draw_text(renderer, ox + kDossierX + 82, oy + kDossierY + 14, wn.name.c_str(), hud::kBrass, 314);
            char msub[96];
            std::snprintf(msub, sizeof(msub), "%s | %zu provincias",
                          ai::political_status_es(meta.status), wn.provinces.size());
            hud::draw_text(renderer, ox + kDossierX + 82, oy + kDossierY + 29, msub, hud::kMuted, 314);
            hud::draw_text(renderer, ox + kDossierX + 82, oy + kDossierY + 43,
                           ai::diplomatic_state_es(rel.state), state_color(rel.state), 170);

            if (ctx.victory != nullptr) {
                if (const auto* nst = ctx.victory->nation_state(tgt)) {
                    char rnk[48];
                    std::snprintf(rnk, sizeof(rnk), "Puesto #%d | IP: %d", nst->current_rank, nst->power.total_power_index);
                    hud::draw_text(renderer, ox + kDossierX + 260, oy + kDossierY + 43, rnk, hud::kCream, 140);
                }
            }

            // Personalidad diplomática marcada / descubierta
            const bool pers_known = is_personality_discovered(ctx, me, tgt);
            if (ctx.ai != nullptr) {
                char pline[96];
                if (pers_known) {
                    if (const auto* na = ctx.ai->nation_ai(tgt)) {
                        const auto ptype = na->personality.profile();
                        std::snprintf(pline, sizeof(pline), "Perfil: %s", ai::personality_name_es(ptype));
                        hud::draw_text(renderer, ox + kDossierX + 14, oy + kDossierY + 55,
                                       pline, personality_color(ptype), 380);
                    }
                } else {
                    hud::draw_text(renderer, ox + kDossierX + 14, oy + kDossierY + 55,
                                   "Perfil: Desconocido (interactúa o espía)", hud::kMuted, 380);
                }
            }

            // Barras de Opinión / Confianza / Fricción
            hud::fill_rc(renderer, ox + kDossierX + 14, oy + kDossierY + 66, kDossierW - 28, 1, hud::kBorder);
            char lb1[48], lb2[48], lb3[48];
            std::snprintf(lb1, sizeof(lb1), "Opinión: %+d", rel.opinion);
            std::snprintf(lb2, sizeof(lb2), "Confianza: %d%%", rel.trust);
            std::snprintf(lb3, sizeof(lb3), "Fricción fronteriza: %d%% | Fronteras: %u", rel.border_friction, rel.shared_borders);
            hud::draw_text(renderer, ox + kDossierX + 14, oy + kDossierY + 76, lb1, hud::kCream, 180);
            hud::draw_bar(renderer, ox + kDossierX + 14, oy + kDossierY + 89, 182, 8,
                          std::clamp((rel.opinion + 100) / 2, 0, 100),
                          rel.opinion >= 20 ? hud::kGood : (rel.opinion <= -20 ? hud::kBad : hud::kWarn));
            hud::draw_text(renderer, ox + kDossierX + 210, oy + kDossierY + 76, lb2, hud::kCream, 180);
            hud::draw_bar(renderer, ox + kDossierX + 210, oy + kDossierY + 89, 186, 8,
                          std::clamp(rel.trust, 0, 100), hud::kCyan);
            hud::draw_text(renderer, ox + kDossierX + 14, oy + kDossierY + 106, lb3, hud::kMuted, 380);

            char hist_s[96];
            std::snprintf(hist_s, sizeof(hist_s), "Guerras libradas: %u | Tratados cumplidos: %u | Rotos: %u",
                          rel.wars_fought, rel.treaties_honored, rel.treaties_broken);
            hud::draw_text(renderer, ox + kDossierX + 14, oy + kDossierY + 122, hist_s, hud::kMuted, 380);
            const bool rev_rop = ctx.diplo->has_unilateral_rop(tgt, me);
            const bool rev_vis = ctx.diplo->has_unilateral_vision(tgt, me);
            const bool rev_int = ctx.diplo->has_unilateral_intel(tgt, me);
            char rev_s[96];
            if (rev_rop || rev_vis || rev_int) {
                std::snprintf(rev_s, sizeof(rev_s), "Ellos nos dan: %s%s%s",
                              rev_rop ? "Paso " : "",
                              rev_vis ? "Mapa " : "",
                              rev_int ? "Intel " : "");
            } else {
                std::snprintf(rev_s, sizeof(rev_s), "Ellos nos dan: Ninguna concesión");
            }
            hud::draw_text(renderer, ox + kDossierX + 14, oy + kDossierY + 138, rev_s, hud::kCyan, 380);

            // Concesiones unilaterales
            hud::draw_text(renderer, ox + kDossierX + 14, oy + kDossierY + 162, "CONCESIONES Y EMBARGO (EFECTO INMEDIATO):", hud::kBrass, 380);
            const int dx = kDossierX + 14;
            draw_toggle_pill(renderer, ox + dx, oy + kDossierY + 178, 186, 24, "DERECHO DE PASO",
                             ctx.diplo->has_unilateral_rop(me, tgt),
                             hit(mouse_lx, mouse_ly, dx, kDossierY + 178, 186, 24), hud::kGood);
            draw_toggle_pill(renderer, ox + dx + 196, oy + kDossierY + 178, 186, 24, "COMPARTIR MAPA",
                             ctx.diplo->has_unilateral_vision(me, tgt),
                             hit(mouse_lx, mouse_ly, dx + 196, kDossierY + 178, 186, 24), hud::kCyan);
            draw_toggle_pill(renderer, ox + dx, oy + kDossierY + 208, 186, 24, "COMPARTIR INTEL",
                             ctx.diplo->has_unilateral_intel(me, tgt),
                             hit(mouse_lx, mouse_ly, dx, kDossierY + 208, 186, 24), hud::kBrass);
            draw_toggle_pill(renderer, ox + dx + 196, oy + kDossierY + 208, 186, 24, "EMBARGO COMERCIAL",
                             ctx.diplo->is_embargoed_by(me, tgt),
                             hit(mouse_lx, mouse_ly, dx + 196, kDossierY + 208, 186, 24), hud::kBad);

            // Propuestas formales
            hud::draw_text(renderer, ox + kDossierX + 14, oy + kDossierY + 244, "PROPUESTAS BILATERALES FORMALES:", hud::kBrass, 380);
            hud::draw_button_box(renderer, ox + dx, oy + kDossierY + 260, 186, 24,
                                 rel.state == ai::DiplomaticState::War ? "PROPONER PAZ" : "NO AGRESIÓN",
                                 false, hit(mouse_lx, mouse_ly, dx, kDossierY + 260, 186, 24), hud::kCream);
            hud::draw_button_box(renderer, ox + dx + 196, oy + kDossierY + 260, 186, 24, "DERECHO DE PASO",
                                 false, hit(mouse_lx, mouse_ly, dx + 196, kDossierY + 260, 186, 24), hud::kCream);
            hud::draw_button_box(renderer, ox + dx, oy + kDossierY + 290, 186, 24, "ALIANZA FORMAL",
                                 false, hit(mouse_lx, mouse_ly, dx, kDossierY + 290, 186, 24), hud::kGood);
            hud::draw_button_box(renderer, ox + dx + 196, oy + kDossierY + 290, 186, 24, "ROMPER TRATADO",
                                 false, hit(mouse_lx, mouse_ly, dx + 196, kDossierY + 290, 186, 24), hud::kWarn);

            const std::uint8_t call_enemy = (rel.state != ai::DiplomaticState::War)
                ? find_call_to_arms_target(ctx, me, tgt)
                : world::kNoNation;
            const bool can_call = (call_enemy != world::kNoNation);
            if (rel.state != ai::DiplomaticState::War) {
                const int war_w = can_call ? 186 : 382;
                hud::draw_button_box(renderer, ox + dx, oy + kDossierY + 326, war_w, 28,
                                     ui.confirm_war ? "CONFIRMAR GUERRA" : "DECLARAR GUERRA",
                                     ui.confirm_war, hit(mouse_lx, mouse_ly, dx, kDossierY + 326, war_w, 28),
                                     hud::kCream, true);
                if (can_call) {
                    hud::draw_button_box(renderer, ox + dx + 196, oy + kDossierY + 326, 186, 28,
                                         "LLAMAR A LAS ARMAS",
                                         false, hit(mouse_lx, mouse_ly, dx + 196, kDossierY + 326, 186, 28),
                                         hud::kBrass);
                }
            } else {
                hud::fill_rc(renderer, ox + dx, oy + kDossierY + 326, 382, 28, hud::Color{82, 30, 28, 255});
                hud::draw_rc(renderer, ox + dx, oy + kDossierY + 326, 382, 28, hud::kBad);
                hud::draw_text(renderer, ox + dx + 112, oy + kDossierY + 336, "EN ESTADO DE GUERRA", hud::kBad, 240);
            }

            // Tooltips contextuales y desgloses reales del expediente diplomático
            if (ctx.tooltips != nullptr && mouse_lx >= 0 && mouse_ly >= 0) {
                const auto& tctx = ctx.tooltips->context();
                if (hit(mouse_lx, mouse_ly, kDossierX + 256, kDossierY + 38, 148, 22)) {
                    ctx.tooltips->set_hover(mouse_lx, mouse_ly, build_power_index_card(tctx, tgt));
                } else if (ctx.ai != nullptr && hit(mouse_lx, mouse_ly, kDossierX + 14, kDossierY + 53, 380, 14)) {
                    TooltipCard tc;
                    if (is_personality_discovered(ctx, me, tgt)) {
                        if (const auto* na = ctx.ai->nation_ai(tgt)) {
                            const auto ptype = na->personality.profile();
                            tc.reset(TooltipCardKind::Info, "PERSONALIDAD DESCUBIERTA", ai::personality_name_es(ptype));
                            tc.add_wrap(personality_desc_es(ptype), TooltipTone::Text);
                            tc.add_pair("Fuente:", "Contacto diplomático / inteligencia", TooltipTone::Muted);
                        }
                    } else {
                        tc.reset(TooltipCardKind::Info, "PERSONALIDAD DESCONOCIDA", "Sin contacto");
                        tc.add_wrap("Negocia, comparte concesiones, declara hostilidad o envía un espía para descubrir su perfil.", TooltipTone::Muted);
                    }
                    ctx.tooltips->set_hover(mouse_lx, mouse_ly, tc);
                } else if (hit(mouse_lx, mouse_ly, kDossierX + 14, kDossierY + 72, 184, 30)) {
                    ctx.tooltips->set_hover(mouse_lx, mouse_ly, build_diplo_opinion_card(tctx, me, tgt));
                } else if (hit(mouse_lx, mouse_ly, kDossierX + 210, kDossierY + 72, 188, 30)) {
                    ctx.tooltips->set_hover(mouse_lx, mouse_ly, build_diplo_trust_card(tctx, me, tgt));
                } else if (hit(mouse_lx, mouse_ly, kDossierX + 14, kDossierY + 104, 382, 16)) {
                    ctx.tooltips->set_hover(mouse_lx, mouse_ly, build_diplo_friction_card(tctx, me, tgt));
                } else if (hit(mouse_lx, mouse_ly, dx, kDossierY + 178, 186, 24)) {
                    const bool active_rop = ctx.diplo->has_unilateral_rop(me, tgt);
                    TooltipCard tc;
                    tc.reset(TooltipCardKind::Action, "DERECHO DE PASO (UNILATERAL)", active_rop ? "ACTIVO" : "INACTIVO");
                    tc.add_wrap("Permite a las tropas extranjeras transitar por tu territorio sin declarar guerra.", TooltipTone::Muted);
                    tc.add_pair("Efecto al pulsar:", active_rop ? "Revocar permiso" : "Conceder paso inmediato", active_rop ? TooltipTone::Warn : TooltipTone::Good);
                    tc.add_concept_link("Opinión", ConceptId::DiplomaticOpinion);
                    ctx.tooltips->set_hover(mouse_lx, mouse_ly, tc);
                } else if (hit(mouse_lx, mouse_ly, dx + 196, kDossierY + 178, 186, 24)) {
                    const bool active_vis = ctx.diplo->has_unilateral_vision(me, tgt);
                    TooltipCard tc;
                    tc.reset(TooltipCardKind::Action, "COMPARTIR MAPA (VISIÓN)", active_vis ? "ACTIVO" : "INACTIVO");
                    tc.add_wrap("Revela tus provincias y movimientos de unidades visibles a esta nación.", TooltipTone::Muted);
                    tc.add_pair("Efecto al pulsar:", active_vis ? "Retirar visión" : "Compartir mapa inmediato", active_vis ? TooltipTone::Warn : TooltipTone::Cyan);
                    tc.add_concept_link("Niebla guerra", ConceptId::FogOfWar);
                    ctx.tooltips->set_hover(mouse_lx, mouse_ly, tc);
                } else if (hit(mouse_lx, mouse_ly, dx, kDossierY + 208, 186, 24)) {
                    const bool active_int = ctx.diplo->has_unilateral_intel(me, tgt);
                    TooltipCard tc;
                    tc.reset(TooltipCardKind::Action, "COMPARTIR INTELIGENCIA", active_int ? "ACTIVO" : "INACTIVO");
                    tc.add_wrap("Transfiere contactos y reportes obtenidos por tus redes de espionaje.", TooltipTone::Muted);
                    tc.add_pair("Efecto al pulsar:", active_int ? "Revocar inteligencia" : "Activar cooperación", active_int ? TooltipTone::Warn : TooltipTone::Brass);
                    tc.add_concept_link("Contraespionaje", ConceptId::CounterIntel);
                    ctx.tooltips->set_hover(mouse_lx, mouse_ly, tc);
                } else if (hit(mouse_lx, mouse_ly, dx + 196, kDossierY + 208, 186, 24)) {
                    const bool active_emb = ctx.diplo->is_embargoed_by(me, tgt);
                    TooltipCard tc;
                    tc.reset(TooltipCardKind::Action, "EMBARGO COMERCIAL", active_emb ? "IMPUESTO" : "INACTIVO");
                    tc.add_wrap("Suspende los acuerdos y rutas comerciales con esta nación, reduciendo la opinión mutua.", TooltipTone::Muted);
                    tc.add_pair("Efecto al pulsar:", active_emb ? "Levantar embargo" : "Imponer embargo", active_emb ? TooltipTone::Good : TooltipTone::Bad);
                    tc.add_concept_link("Embargo", ConceptId::TradeEmbargo);
                    tc.add_concept_link("Eficiencia", ConceptId::TradeEfficiency);
                    ctx.tooltips->set_hover(mouse_lx, mouse_ly, tc);
                } else if (hit(mouse_lx, mouse_ly, dx, kDossierY + 260, 186, 24)) {
                    TooltipCard tc;
                    const bool is_war = (rel.state == ai::DiplomaticState::War);
                    tc.reset(TooltipCardKind::Action, is_war ? "PROPONER PAZ" : "PACTO DE NO AGRESIÓN", "Propuesta formal");
                    tc.add_wrap(is_war ? "Envía una oferta para cesar hostilidades y pasar a tregua."
                                       : "Compromiso bilateral que reduce el riesgo de ataque y estabiliza la frontera.", TooltipTone::Muted);
                    tc.add_drill_link("Opinión", TooltipDrillKind::DiploOpinion, me, tgt);
                    tc.add_drill_link("Confianza", TooltipDrillKind::DiploTrust, me, tgt);
                    ctx.tooltips->set_hover(mouse_lx, mouse_ly, tc);
                } else if (hit(mouse_lx, mouse_ly, dx + 196, kDossierY + 260, 186, 24)) {
                    TooltipCard tc;
                    tc.reset(TooltipCardKind::Action, "PROPUESTA: DERECHO DE PASO", "Tratado bilateral");
                    tc.add_wrap("Solicita acceso mutuo de tránsito militar por las provincias del otro Estado.", TooltipTone::Muted);
                    tc.add_drill_link("Opinión", TooltipDrillKind::DiploOpinion, me, tgt);
                    ctx.tooltips->set_hover(mouse_lx, mouse_ly, tc);
                } else if (hit(mouse_lx, mouse_ly, dx, kDossierY + 290, 186, 24)) {
                    TooltipCard tc;
                    tc.reset(TooltipCardKind::Action, "PROPONER ALIANZA FORMAL", "Compromiso estratégico");
                    tc.add_wrap("Exige relación y confianza elevadas. Otorga defensa mutua y cooperación comercial.", TooltipTone::Muted);
                    tc.add_pair("Opinión actual:", rel.opinion >= 30 ? "Favorable" : "Posible rechazo", rel.opinion >= 30 ? TooltipTone::Good : TooltipTone::Warn);
                    tc.add_drill_link("Opinión", TooltipDrillKind::DiploOpinion, me, tgt);
                    tc.add_drill_link("Confianza", TooltipDrillKind::DiploTrust, me, tgt);
                    ctx.tooltips->set_hover(mouse_lx, mouse_ly, tc);
                } else if (hit(mouse_lx, mouse_ly, dx + 196, kDossierY + 290, 186, 24)) {
                    TooltipCard tc;
                    tc.reset(TooltipCardKind::Action, "ROMPER TRATADO", "Acción unilateral");
                    tc.add_wrap("Anula el acuerdo bilateral vigente. Penaliza tu confianza y popularidad internacional.", TooltipTone::Warn);
                    tc.add_concept_link("Confianza", ConceptId::DiplomaticTrust);
                    ctx.tooltips->set_hover(mouse_lx, mouse_ly, tc);
                } else if (rel.state != ai::DiplomaticState::War &&
                           hit(mouse_lx, mouse_ly, dx, kDossierY + 326, can_call ? 186 : 382, 28)) {
                    TooltipCard tc;
                    tc.reset(TooltipCardKind::Action, ui.confirm_war ? "CONFIRMAR GUERRA" : "DECLARAR GUERRA", "Doble clic requerido");
                    tc.add_wrap("Inicia hostilidades formales. Cancela acuerdos comerciales, hunde la opinión y añade fatiga bélica.", TooltipTone::Bad);
                    tc.add_pair("Estado:", ui.confirm_war ? "Pulsa para confirmar" : "Requiere confirmación", TooltipTone::Warn);
                    tc.add_concept_link("Moral prov.", ConceptId::MoraleProvincial);
                    tc.add_concept_link("Embargo", ConceptId::TradeEmbargo);
                    ctx.tooltips->set_hover(mouse_lx, mouse_ly, tc);
                } else if (can_call && hit(mouse_lx, mouse_ly, dx + 196, kDossierY + 326, 186, 28)) {
                    const bool is_def = !ctx.diplo->relation(me, call_enemy).initiated_war;
                    TooltipCard tc;
                    tc.reset(TooltipCardKind::Action, "LLAMAR A LAS ARMAS",
                             is_def ? "Defensa mutua" : "Campaña ofensiva");
                    tc.add_wrap("Solicita formalmente a este aliado que entre en la guerra activa; puede aceptar o rechazar.", TooltipTone::Muted);
                    tc.add_pair("Enemigo:", ctx.diplo->nation_name(call_enemy).c_str(), TooltipTone::Bad);
                    ctx.tooltips->set_hover(mouse_lx, mouse_ly, tc);
                }
            }
        }
    } else if (ui.tab == DiplomacyUiTab::Proposals) {
        const auto outp = ctx.diplo->pending_proposals_from(me);
        hud::draw_text(renderer, wx + 16, wy + 68, "PROPUESTAS RECIBIDAS:", hud::kBrass, 300);
        int ry = wy + 88;
        if (inc.empty()) {
            hud::draw_text(renderer, wx + 20, ry + 8, "No hay propuestas pendientes de respuesta.", hud::kMuted, 500);
        } else {
            for (const auto& pr : inc) {
                if (ry > wy + 240) break;
                hud::fill_rc(renderer, wx + 14, ry, kWinW - 28, 36, hud::kBgSub);
                hud::draw_rc(renderer, wx + 14, ry, kWinW - 28, 36, hud::kBorder);
                draw_flag_1908(renderer, wx + 20, ry + 10, 22, 14, pr.from_nation);
                char line[128];
                if (pr.kind == ai::DiplomaticProposalKind::CallToArms) {
                    std::snprintf(line, sizeof(line), "%s pide: Llamada a las armas vs %s (%s)",
                                  ctx.diplo->nation_name(pr.from_nation).c_str(),
                                  ctx.diplo->nation_name(pr.call_target_nation).c_str(),
                                  pr.call_is_defensive ? "defensiva" : "ofensiva");
                } else {
                    std::snprintf(line, sizeof(line), "%s propone: %s",
                                  ctx.diplo->nation_name(pr.from_nation).c_str(),
                                  ai::proposal_kind_es(pr.kind));
                }
                hud::draw_text(renderer, wx + 48, ry + 7, line, hud::kCream, 600);
                hud::draw_text(renderer, wx + 48, ry + 20, pr.reason, hud::kMuted, 600);
                hud::draw_button_box(renderer, wx + kWinW - 180, ry + 8, 76, 22, "ACEPTAR", false, false, hud::kGood);
                hud::draw_button_box(renderer, wx + kWinW - 98, ry + 8, 76, 22, "RECHAZAR", false, false, hud::kBad);
                ry += 40;
            }
        }

        hud::draw_text(renderer, wx + 16, wy + 276, "PROPUESTAS ENVIADAS POR TI:", hud::kBrass, 300);
        int oy2 = wy + 296;
        if (outp.empty()) {
            hud::draw_text(renderer, wx + 20, oy2 + 8, "No tienes propuestas enviadas esperando respuesta.", hud::kMuted, 500);
        } else {
            for (const auto& pr : outp) {
                if (oy2 > wy + kWinH - 58) break;
                hud::fill_rc(renderer, wx + 14, oy2, kWinW - 28, 30, hud::kBgRowAlt);
                hud::draw_rc(renderer, wx + 14, oy2, kWinW - 28, 30, hud::kBorder);
                draw_flag_1908(renderer, wx + 20, oy2 + 8, 22, 14, pr.to_nation);
                char line[128];
                if (pr.kind == ai::DiplomaticProposalKind::CallToArms) {
                    std::snprintf(line, sizeof(line), "Hacia %s: Llamada vs %s (pendiente)",
                                  ctx.diplo->nation_name(pr.to_nation).c_str(),
                                  ctx.diplo->nation_name(pr.call_target_nation).c_str());
                } else {
                    std::snprintf(line, sizeof(line), "Hacia %s: %s (pendiente)",
                                  ctx.diplo->nation_name(pr.to_nation).c_str(),
                                  ai::proposal_kind_es(pr.kind));
                }
                hud::draw_text(renderer, wx + 48, oy2 + 11, line, hud::kCream, 740);
                oy2 += 34;
            }
        }
    } else if (ui.tab == DiplomacyUiTab::Treaties) {
        hud::draw_text(renderer, wx + 16, wy + 68, "TRATADOS VIGENTES DE TU NACIÓN:", hud::kBrass, 420);
        int ry = wy + 88;
        int shown = 0;
        for (const auto& tr : ctx.diplo->active_treaties()) {
            if (tr.status != ai::TreatyStatus::Active) continue;
            if (tr.nation_a != me && tr.nation_b != me) continue;
            if (ry > wy + kWinH - 64) break;
            const std::uint8_t other = (tr.nation_a == me) ? tr.nation_b : tr.nation_a;
            hud::fill_rc(renderer, wx + 14, ry, kWinW - 28, 34, hud::kBgSub);
            hud::draw_rc(renderer, wx + 14, ry, kWinW - 28, 34, hud::kBorder);
            draw_flag_1908(renderer, wx + 20, ry + 10, 22, 14, other);
            hud::draw_text(renderer, wx + 48, ry + 6, ctx.diplo->nation_name(other).c_str(), hud::kCream, 260);
            hud::draw_text(renderer, wx + 48, ry + 19, tr.conditions_summary, hud::kMuted, 660);
            hud::draw_button_box(renderer, wx + kWinW - 110, ry + 7, 86, 20, "ROMPER", false, false, hud::kBad);
            ry += 38;
            ++shown;
        }
        if (shown == 0) {
            hud::draw_text(renderer, wx + 20, wy + 100, "No tienes tratados formales vigentes actualmente.", hud::kMuted, 500);
        }
    } else {
        hud::draw_text(renderer, wx + 16, wy + 68, "REGISTRO DIPLOMÁTICO RECIENTE:", hud::kBrass, 420);
        const std::size_t cnt = ctx.diplo->event_count();
        int ry = wy + 88;
        if (cnt == 0) {
            hud::draw_text(renderer, wx + 20, ry + 10, "Aún no se han registrado acontecimientos diplomáticos.", hud::kMuted, 600);
        } else {
            for (std::size_t i = 0; i < cnt && ry < wy + kWinH - 54; ++i) {
                const auto* ev = ctx.diplo->recent_event(i);
                if (ev == nullptr) break;
                hud::fill_rc(renderer, wx + 14, ry, kWinW - 28, 22, (i % 2 == 0) ? hud::kBgSub : hud::kBgRowAlt);
                hud::draw_text(renderer, wx + 22, ry + 7, ev->summary,
                               ev->is_betrayal ? hud::kBad : hud::kCream, kWinW - 50);
                ry += 24;
            }
        }
    }

    // Pie con mensaje de estado
    hud::fill_rc(renderer, wx + 1, wy + kWinH - 24, kWinW - 2, 23, hud::kBgDeep);
    hud::fill_rc(renderer, wx + 1, wy + kWinH - 25, kWinW - 2, 1, hud::kBorder);
    hud::draw_text(renderer, wx + 14, wy + kWinH - 16,
                   ui.status_msg[0] ? ui.status_msg : "Selecciona una nación para gestionar relaciones, concesiones y tratados.",
                   ui.status_msg[0] ? hud::kBrass : hud::kMuted, kWinW - 28);
}

} // namespace engine::runtime
