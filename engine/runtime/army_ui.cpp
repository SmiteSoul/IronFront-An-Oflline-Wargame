#include "engine/runtime/army_ui.hpp"

#include <SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "engine/military/generals_data.hpp"
#include "engine/military/military_data.hpp"
#include "engine/military/military_renderer.hpp"
#include "engine/runtime/flags_1908.hpp"
#include "engine/runtime/generals_ui.hpp"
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

void set_status(ArmyUiState& ui, const char* msg) noexcept {
    std::snprintf(ui.status_msg, sizeof(ui.status_msg), "%s", msg != nullptr ? msg : "");
}

bool is_checked(const std::vector<std::uint32_t>& v, std::uint32_t id) noexcept {
    return std::find(v.begin(), v.end(), id) != v.end();
}

void toggle_checked(std::vector<std::uint32_t>& v, std::uint32_t id) noexcept {
    auto it = std::find(v.begin(), v.end(), id);
    if (it != v.end()) v.erase(it);
    else v.push_back(id);
}

std::vector<std::uint32_t> merge_candidates_in_same_province(
    const ArmyUiContext& ctx,
    const military::Army& target) {
    std::vector<std::uint32_t> out;
    if (ctx.mil == nullptr) return out;
    const bool target_moving =
        (target.state == military::OperationalState::InTransit ||
         target.state == military::OperationalState::Retreating ||
         target.delay_until_time > 0 ||
         target.move_eta_time > target.move_start_time);
    const std::int64_t now = (ctx.sim != nullptr) ? ctx.sim->current_time() : 0;
    float tx = 0.0f, ty = 0.0f;
    ctx.mil->army_world_position(target, now, tx, ty);
    const float max_d = std::max(2.0f, ctx.mil->config().merge_max_distance_px);
    const float max_d2 = max_d * max_d;
    for (const auto& a : ctx.mil->armies()) {
        if (!a.is_alive() || a.id == target.id) continue;
        if (a.owner_nation != target.owner_nation) continue;
        if (a.domain != target.domain) continue;
        const bool a_moving =
            (a.state == military::OperationalState::InTransit ||
             a.state == military::OperationalState::Retreating ||
             a.delay_until_time > 0 ||
             a.move_eta_time > a.move_start_time);
        if (target_moving != a_moving) continue;
        if (a.domain == military::UnitDomain::Naval) {
            if (a.naval_node_id != target.naval_node_id) continue;
        } else {
            if (a.location_province != target.location_province) continue;
        }
        float ax = 0.0f, ay = 0.0f;
        ctx.mil->army_world_position(a, now, ax, ay);
        const float dx = tx - ax;
        const float dy = ty - ay;
        if ((dx * dx + dy * dy) > max_d2) continue;
        out.push_back(a.id);
    }
    return out;
}

void format_eta_es(std::int64_t secs, char* buf, std::size_t n) noexcept {
    if (buf == nullptr || n == 0U) return;
    if (secs <= 0) {
        std::snprintf(buf, n, "0m");
        return;
    }
    const long long total_m = static_cast<long long>((secs + 59) / 60);
    const long long total_h = total_m / 60;
    const long long rem_m = total_m % 60;
    if (total_h >= 48) {
        const long long d = total_h / 24;
        const long long h = total_h % 24;
        std::snprintf(buf, n, "%lldd %lldh", d, h);
    } else if (total_h >= 1) {
        std::snprintf(buf, n, "%lldh %02lldm", total_h, rem_m);
    } else {
        std::snprintf(buf, n, "%lldm", total_m);
    }
}

} // namespace

void reset_army_split_selection(ArmyUiState& ui, std::uint32_t army_id) noexcept {
    ui.last_army_id = army_id;
    ui.split_counts.fill(0);
    ui.merge_checked.clear();
    ui.scroll_row = 0;
}

void handle_army_ui_wheel(ArmyUiState& ui, int wheel_y) noexcept {
    if (wheel_y > 0) ui.scroll_row = std::max(0, ui.scroll_row - 1);
    else if (wheel_y < 0) ui.scroll_row += 1;
}

void handle_army_ui_click(
    ArmyUiState& ui,
    ArmyUiContext& ctx,
    int lx,
    int ly) noexcept {
    if (ctx.world == nullptr || ctx.mil == nullptr || ctx.selected_army_id == nullptr) return;
    if (hit(lx, ly, kCloseX, kCloseY, 22, 18)) {
        if (ctx.close_requested != nullptr) *ctx.close_requested = true;
        return;
    }

    for (int i = 0; i < 3; ++i) {
        if (hit(lx, ly, kWinX + 12 + i * 164, kWinY + 34, 158, 22)) {
            ui.tab = static_cast<ArmyUiTab>(i);
            ui.scroll_row = 0;
            return;
        }
    }

    const std::uint32_t aid = *ctx.selected_army_id;
    const auto* sa = ctx.mil->find_army(aid);
    if (sa == nullptr || !sa->is_alive()) {
        if (hit(lx, ly, kWinX + kWinW / 2 - 90, kWinY + kWinH / 2 + 16, 180, 28)) {
            if (ctx.close_requested != nullptr) *ctx.close_requested = true;
        }
        return;
    }
    const bool is_own = (sa->owner_nation == ctx.player_nation_id) || ctx.dev_mode;
    if (!is_own) return;

    if (ui.last_army_id != aid) {
        reset_army_split_selection(ui, aid);
    }

    if (ui.tab == ArmyUiTab::Details) {
        const bool is_naval = (sa->domain == military::UnitDomain::Naval);
        const bool is_air = (sa->domain == military::UnitDomain::Air);
        const bool is_balloon = is_air && ctx.mil->is_observation_balloon_only(*sa);
        const bool is_aircraft = is_air && !is_balloon;
        const bool has_ranged = (ctx.mil->army_bombard_range_px(aid) > 1.0f);
        bool has_fighter = false;
        if (is_aircraft) {
            for (const auto& ug : sa->units) {
                if (ug.quantity > 0 && ug.type == military::UnitType::Fighter) {
                    has_fighter = true;
                    break;
                }
            }
        }

        if (sa->general_id != military::kInvalidGeneralId &&
            hit(lx, ly, kWinX + 428, kWinY + 114, 86, 22)) {
            const auto err = ctx.mil->recall_general(sa->owner_nation, sa->general_id);
            if (err.is_ok()) {
                set_status(ui, "Comandante retirado al Cuartel General.");
            } else {
                set_status(ui, err.message != nullptr ? err.message : "No se pudo retirar al comandante.");
            }
            return;
        }
        // Postura táctica (solo Tierra y Naval; los escuadrones aéreos usan misión).
        if (!is_air) {
            for (int pi = 0; pi < 3; ++pi) {
                if (hit(lx, ly, kWinX + 544 + pi * 102, kWinY + 120, 96, 24)) {
                    const auto p = static_cast<military::CombatPosture>(pi);
                    ctx.mil->set_combat_posture(aid, p);
                    set_status(ui, is_naval ? "Regla de combate naval actualizada." : "Postura táctica actualizada.");
                    return;
                }
            }
        }
        // Botones de órdenes específicos por dominio
        const int ox_b = kWinX + 544;
        if (is_naval) {
            if (hit(lx, ly, ox_b, kWinY + 162, 148, 26)) {
                if (ctx.action_out != nullptr) *ctx.action_out = ArmyUiAction::StartMove;
                if (ctx.close_requested != nullptr) *ctx.close_requested = true;
                return;
            }
            if (hit(lx, ly, ox_b + 156, kWinY + 162, 148, 26)) {
                if (!has_ranged) {
                    set_status(ui, "Esta flota no tiene Cruceros ni Acorazados para bombardear.");
                    return;
                }
                if (ctx.action_out != nullptr) *ctx.action_out = ArmyUiAction::StartAttack;
                if (ctx.close_requested != nullptr) *ctx.close_requested = true;
                return;
            }
            if (hit(lx, ly, ox_b, kWinY + 194, 148, 26)) {
                if (!sa->is_carrying_troops()) {
                    set_status(ui, "No hay tropas embarcadas en esta flota.");
                    return;
                }
                if (ctx.action_out != nullptr) *ctx.action_out = ArmyUiAction::StartDisembark;
                if (ctx.close_requested != nullptr) *ctx.close_requested = true;
                return;
            }
            if (hit(lx, ly, ox_b + 156, kWinY + 194, 148, 26)) {
                if (ctx.action_out != nullptr) *ctx.action_out = ArmyUiAction::StartWaypoint;
                if (ctx.close_requested != nullptr) *ctx.close_requested = true;
                return;
            }
            if (hit(lx, ly, ox_b, kWinY + 226, 148, 26)) {
                if (sa->bombard_active) {
                    ctx.mil->stop_bombardment(aid);
                    set_status(ui, "Bombardeo naval detenido.");
                } else {
                    ctx.mil->clear_waypoints(aid);
                    set_status(ui, "Escalas navales eliminadas.");
                }
                return;
            }
            if (hit(lx, ly, ox_b + 156, kWinY + 226, 148, 26)) {
                ctx.mil->order_retreat(aid);
                set_status(ui, "Flota en retirada a aguas seguras.");
                return;
            }
            if (hit(lx, ly, ox_b, kWinY + 258, 148, 26)) {
                ctx.mil->cancel_all_orders(aid);
                set_status(ui, "Órdenes navales detenidas.");
                return;
            }
            if (hit(lx, ly, ox_b + 156, kWinY + 258, 148, 26)) {
                if (ctx.action_out != nullptr) *ctx.action_out = ArmyUiAction::CenterOnArmy;
                if (ctx.close_requested != nullptr) *ctx.close_requested = true;
                return;
            }
            if (hit(lx, ly, ox_b, kWinY + 300, 148, 28)) {
                ui.tab = ArmyUiTab::Split;
                return;
            }
            if (hit(lx, ly, ox_b + 156, kWinY + 300, 148, 28)) {
                ui.tab = ArmyUiTab::Merge;
                return;
            }
            if (hit(lx, ly, ox_b, kWinY + 336, 304, 26)) {
                if (sa->location_province < ctx.world->provinces.size()) {
                    if (ctx.action_out != nullptr) *ctx.action_out = ArmyUiAction::OpenProvinceCity;
                    if (ctx.close_requested != nullptr) *ctx.close_requested = true;
                } else {
                    set_status(ui, "La flota se encuentra en alta mar sin puerto.");
                }
                return;
            }
            if (hit(lx, ly, ox_b, kWinY + 368, 148, 26)) {
                const auto err = ctx.mil->set_move_delay(aid, 3600);
                set_status(ui, err.is_ok() ? "Zarpe pospuesto +1 hora (Delay)." : "Traza un rumbo antes de aplicar Delay.");
                return;
            }
            if (hit(lx, ly, ox_b + 156, kWinY + 368, 148, 26)) {
                if (sa->bombard_active) {
                    ctx.mil->stop_bombardment(aid);
                    set_status(ui, "Bombardeo naval detenido.");
                } else if (sa->delay_event_id != simulation::kInvalidEventId) {
                    ctx.mil->set_move_delay(aid, 0);
                    set_status(ui, "Delay anulado: zarpe inmediato.");
                } else {
                    const auto err = ctx.mil->set_move_delay(aid, 21600);
                    set_status(ui, err.is_ok() ? "Zarpe pospuesto +6 horas (Delay)." : "Traza un rumbo antes de aplicar Delay.");
                }
                return;
            }
            return;
        }

        if (is_aircraft) {
            if (hit(lx, ly, ox_b, kWinY + 162, 148, 26)) {
                if (ctx.action_out != nullptr) *ctx.action_out = ArmyUiAction::StartMove;
                if (ctx.close_requested != nullptr) *ctx.close_requested = true;
                return;
            }
            if (hit(lx, ly, ox_b + 156, kWinY + 162, 148, 26)) {
                if (ctx.action_out != nullptr) *ctx.action_out = ArmyUiAction::StartAirPatrol;
                if (ctx.close_requested != nullptr) *ctx.close_requested = true;
                return;
            }
            if (hit(lx, ly, ox_b, kWinY + 194, 148, 26)) {
                if (ctx.action_out != nullptr) *ctx.action_out = ArmyUiAction::StartAttack;
                if (ctx.close_requested != nullptr) *ctx.close_requested = true;
                return;
            }
            if (hit(lx, ly, ox_b + 156, kWinY + 194, 148, 26)) {
                if (!has_fighter) {
                    set_status(ui, "Solo los Cazas pueden realizar misiones de intercepción.");
                    return;
                }
                if (ctx.action_out != nullptr) *ctx.action_out = ArmyUiAction::StartAirIntercept;
                if (ctx.close_requested != nullptr) *ctx.close_requested = true;
                return;
            }
            if (hit(lx, ly, ox_b, kWinY + 226, 148, 26)) {
                // Regreso inmediato a base aérea amiga (RTB)
                std::uint16_t rtb_pid = world::kNoProvince;
                if (sa->home_airbase_province < ctx.world->provinces.size() &&
                    ctx.world->provinces[sa->home_airbase_province].nation_id == sa->owner_nation) {
                    rtb_pid = sa->home_airbase_province;
                } else {
                    float best_d = 999999.0f;
                    float ax = 0.0f, ay = 0.0f;
                    const std::int64_t now = (ctx.sim != nullptr) ? ctx.sim->current_time() : 0;
                    ctx.mil->army_world_position(*sa, now, ax, ay);
                    for (const auto& pr : ctx.world->provinces) {
                        if (pr.nation_id != sa->owner_nation) continue;
                        const float d = std::hypot(pr.center_x - ax, pr.center_y - ay);
                        if (d < best_d) {
                            best_d = d;
                            rtb_pid = pr.id;
                        }
                    }
                }
                ctx.mil->cancel_all_orders(aid);
                if (rtb_pid < ctx.world->provinces.size() && rtb_pid != sa->location_province) {
                    const auto err = ctx.mil->issue_move_order(aid, rtb_pid);
                    set_status(ui, err.is_ok() ? "Escuadrón regresando a base (RTB)." : "No se pudo trazar regreso a base.");
                } else {
                    set_status(ui, "Escuadrón en tierra listo para reabastecerse.");
                }
                return;
            }
            if (hit(lx, ly, ox_b + 156, kWinY + 226, 148, 26)) {
                ctx.mil->order_retreat(aid);
                set_status(ui, "Retirada aérea ordenada.");
                return;
            }
            if (hit(lx, ly, ox_b, kWinY + 258, 148, 26)) {
                ctx.mil->cancel_all_orders(aid);
                set_status(ui, "Misión aérea cancelada.");
                return;
            }
            if (hit(lx, ly, ox_b + 156, kWinY + 258, 148, 26)) {
                if (ctx.action_out != nullptr) *ctx.action_out = ArmyUiAction::CenterOnArmy;
                if (ctx.close_requested != nullptr) *ctx.close_requested = true;
                return;
            }
            if (hit(lx, ly, ox_b, kWinY + 300, 148, 28)) {
                ui.tab = ArmyUiTab::Split;
                return;
            }
            if (hit(lx, ly, ox_b + 156, kWinY + 300, 148, 28)) {
                ui.tab = ArmyUiTab::Merge;
                return;
            }
            if (hit(lx, ly, ox_b, kWinY + 336, 304, 26)) {
                if (ctx.action_out != nullptr) *ctx.action_out = ArmyUiAction::OpenProvinceCity;
                if (ctx.close_requested != nullptr) *ctx.close_requested = true;
                return;
            }
            if (sa->bombard_active && hit(lx, ly, ox_b, kWinY + 368, 304, 26)) {
                ctx.mil->stop_bombardment(aid);
                set_status(ui, "Bombardeo aéreo detenido.");
                return;
            }
            return;
        }

        if (is_balloon) {
            if (hit(lx, ly, ox_b, kWinY + 162, 148, 26)) {
                if (ctx.action_out != nullptr) *ctx.action_out = ArmyUiAction::StartMove;
                if (ctx.close_requested != nullptr) *ctx.close_requested = true;
                return;
            }
            if (hit(lx, ly, ox_b + 156, kWinY + 162, 148, 26)) {
                if (ctx.action_out != nullptr) *ctx.action_out = ArmyUiAction::StartAirPatrol;
                if (ctx.close_requested != nullptr) *ctx.close_requested = true;
                return;
            }
            if (hit(lx, ly, ox_b, kWinY + 258, 148, 26)) {
                ctx.mil->cancel_all_orders(aid);
                set_status(ui, "Desplazamiento del globo detenido.");
                return;
            }
            if (hit(lx, ly, ox_b + 156, kWinY + 258, 148, 26)) {
                if (ctx.action_out != nullptr) *ctx.action_out = ArmyUiAction::CenterOnArmy;
                if (ctx.close_requested != nullptr) *ctx.close_requested = true;
                return;
            }
            if (hit(lx, ly, ox_b, kWinY + 300, 148, 28)) {
                ui.tab = ArmyUiTab::Split;
                return;
            }
            if (hit(lx, ly, ox_b + 156, kWinY + 300, 148, 28)) {
                ui.tab = ArmyUiTab::Merge;
                return;
            }
            if (hit(lx, ly, ox_b, kWinY + 336, 304, 26)) {
                if (ctx.action_out != nullptr) *ctx.action_out = ArmyUiAction::OpenProvinceCity;
                if (ctx.close_requested != nullptr) *ctx.close_requested = true;
                return;
            }
            return;
        }

        // Tierra (Land)
        if (hit(lx, ly, ox_b, kWinY + 162, 148, 26)) {
            if (ctx.action_out != nullptr) *ctx.action_out = ArmyUiAction::StartMove;
            if (ctx.close_requested != nullptr) *ctx.close_requested = true;
            return;
        }
        if (hit(lx, ly, ox_b + 156, kWinY + 162, 148, 26)) {
            if (!has_ranged) {
                set_status(ui, "Este ejército no lleva Artillería ni Cañón ferroviario.");
                return;
            }
            if (ctx.action_out != nullptr) *ctx.action_out = ArmyUiAction::StartAttack;
            if (ctx.close_requested != nullptr) *ctx.close_requested = true;
            return;
        }
        if (hit(lx, ly, ox_b, kWinY + 194, 148, 26)) {
            if (ctx.action_out != nullptr) *ctx.action_out = ArmyUiAction::StartAttackMove;
            if (ctx.close_requested != nullptr) *ctx.close_requested = true;
            return;
        }
        if (hit(lx, ly, ox_b + 156, kWinY + 194, 148, 26)) {
            ctx.mil->set_forced_march(aid, !sa->forced_march);
            set_status(ui, !sa->forced_march ? "Marcha forzada activada (+50% vel.)." : "Marcha forzada desactivada.");
            return;
        }
        if (hit(lx, ly, ox_b, kWinY + 226, 148, 26)) {
            ctx.mil->set_garrison_mode(aid, !sa->garrison_mode, sa->location_province);
            set_status(ui, !sa->garrison_mode ? "Modo guarnición activado." : "Modo guarnición desactivado.");
            return;
        }
        if (hit(lx, ly, ox_b + 156, kWinY + 226, 148, 26)) {
            ctx.mil->order_retreat(aid);
            set_status(ui, "Orden de retirada emitida.");
            return;
        }
        if (hit(lx, ly, ox_b, kWinY + 258, 148, 26)) {
            ctx.mil->cancel_all_orders(aid);
            set_status(ui, "Órdenes activas detenidas.");
            return;
        }
        if (hit(lx, ly, ox_b + 156, kWinY + 258, 148, 26)) {
            if (ctx.action_out != nullptr) *ctx.action_out = ArmyUiAction::CenterOnArmy;
            if (ctx.close_requested != nullptr) *ctx.close_requested = true;
            return;
        }
        if (hit(lx, ly, ox_b, kWinY + 300, 148, 28)) {
            ui.tab = ArmyUiTab::Split;
            return;
        }
        if (hit(lx, ly, ox_b + 156, kWinY + 300, 148, 28)) {
            ui.tab = ArmyUiTab::Merge;
            return;
        }
        if (hit(lx, ly, ox_b, kWinY + 336, 304, 26)) {
            if (ctx.action_out != nullptr) *ctx.action_out = ArmyUiAction::OpenProvinceCity;
            if (ctx.close_requested != nullptr) *ctx.close_requested = true;
            return;
        }
        if (hit(lx, ly, ox_b, kWinY + 368, 148, 26)) {
            const auto err = ctx.mil->set_move_delay(aid, 3600);
            if (err.is_ok()) {
                set_status(ui, "Salida pospuesta +1 hora (comando Delay).");
            } else {
                set_status(ui, "Ordena una marcha antes de aplicar Delay.");
            }
            return;
        }
        if (hit(lx, ly, ox_b + 156, kWinY + 368, 148, 26)) {
            if (sa->bombard_active) {
                ctx.mil->stop_bombardment(aid);
                set_status(ui, "Bombardeo a distancia detenido.");
            } else if (sa->delay_event_id != simulation::kInvalidEventId) {
                ctx.mil->set_move_delay(aid, 0);
                set_status(ui, "Delay anulado: marcha inmediata iniciada.");
            } else {
                const auto err = ctx.mil->set_move_delay(aid, 21600);
                if (err.is_ok()) {
                    set_status(ui, "Salida pospuesta +6 horas (comando Delay).");
                } else {
                    set_status(ui, "Ordena una marcha antes de aplicar Delay.");
                }
            }
            return;
        }
        return;
    }

    if (ui.tab == ArmyUiTab::Split) {
        const std::size_t n = std::min<std::size_t>(sa->units.size(), ui.split_counts.size());
        int ry = kWinY + 104;
        for (std::size_t i = 0; i < n && ry < kWinY + 330; ++i) {
            const std::int32_t avail = sa->units[i].quantity;
            std::int32_t& sel = ui.split_counts[i];
            if (hit(lx, ly, kWinX + 260, ry + 5, 32, 22)) sel = std::max(0, sel - 5);
            else if (hit(lx, ly, kWinX + 296, ry + 5, 28, 22)) sel = std::max(0, sel - 1);
            else if (hit(lx, ly, kWinX + 394, ry + 5, 28, 22)) sel = std::min(avail, sel + 1);
            else if (hit(lx, ly, kWinX + 426, ry + 5, 32, 22)) sel = std::min(avail, sel + 5);
            else if (hit(lx, ly, kWinX + 464, ry + 5, 42, 22)) sel = std::max(0, avail / 2);
            else if (hit(lx, ly, kWinX + 510, ry + 5, 48, 22)) sel = avail;
            else if (hit(lx, ly, kWinX + 562, ry + 5, 28, 22)) sel = 0;
            ry += 34;
        }

        // Botón rápido: Dividir todo al 50%
        if (hit(lx, ly, kWinX + 14, kWinY + 412, 168, 28)) {
            for (std::size_t i = 0; i < n; ++i) {
                ui.split_counts[i] = sa->units[i].quantity / 2;
            }
            return;
        }
        // Limpiar selección
        if (hit(lx, ly, kWinX + 190, kWinY + 412, 140, 28)) {
            ui.split_counts.fill(0);
            return;
        }
        // Confirmar división exacta multi-tipo
        if (hit(lx, ly, kWinX + 610, kWinY + 412, 238, 28)) {
            std::int32_t total_avail = 0;
            std::int32_t total_split = 0;
            for (std::size_t i = 0; i < n; ++i) {
                total_avail += sa->units[i].quantity;
                total_split += std::clamp(ui.split_counts[i], 0, sa->units[i].quantity);
            }
            if (total_split <= 0) {
                set_status(ui, "Elige al menos 1 unidad para separar.");
                return;
            }
            if (total_split >= total_avail) {
                set_status(ui, "Debe quedar al menos 1 unidad en el regimiento original.");
                return;
            }
            // Copia local de los tipos y cantidades antes de ejecutar división atómica
            std::vector<std::pair<military::UnitType, std::int32_t>> reqs;
            reqs.reserve(n);
            for (std::size_t i = 0; i < n; ++i) {
                const std::int32_t q = std::clamp(ui.split_counts[i], 0, sa->units[i].quantity);
                if (q > 0) reqs.emplace_back(sa->units[i].type, q);
            }
            std::uint32_t new_id = military::kInvalidMilitaryId;
            char nname[48];
            std::snprintf(nname, sizeof(nname), "Destacamento %u", static_cast<unsigned int>(aid));
            const auto cerr = ctx.mil->split_army_batch(aid, reqs, nname, new_id);
            if (!cerr.is_ok() || new_id == military::kInvalidMilitaryId) {
                set_status(ui, cerr.message != nullptr ? cerr.message : "No se pudo dividir el regimiento.");
                return;
            }
            *ctx.selected_army_id = new_id;
            reset_army_split_selection(ui, new_id);
            set_status(ui, "¡Regimiento dividido! Seleccionado el nuevo destacamento.");
            return;
        }
        return;
    }

    if (ui.tab == ArmyUiTab::Merge) {
        const auto cands = merge_candidates_in_same_province(ctx, *sa);
        int ry = kWinY + 104;
        for (std::size_t i = 0; i < cands.size() && ry < kWinY + 370; ++i) {
            if (hit(lx, ly, kWinX + 14, ry, 540, 32)) {
                const auto* ca = ctx.mil->find_army(cands[i]);
                if (ca != nullptr &&
                    sa->general_id != military::kInvalidGeneralId &&
                    ca->general_id != military::kInvalidGeneralId) {
                    set_status(ui, "Bloqueado: no se pueden fusionar dos ejércitos con comandante asignado.");
                    return;
                }
                toggle_checked(ui.merge_checked, cands[i]);
                return;
            }
            ry += 36;
        }
        if (hit(lx, ly, kWinX + 14, kWinY + 412, 160, 28)) {
            ui.merge_checked.clear();
            for (std::uint32_t cid : cands) {
                const auto* ca = ctx.mil->find_army(cid);
                if (ca != nullptr &&
                    sa->general_id != military::kInvalidGeneralId &&
                    ca->general_id != military::kInvalidGeneralId) {
                    continue;
                }
                ui.merge_checked.push_back(cid);
            }
            return;
        }
        if (hit(lx, ly, kWinX + 182, kWinY + 412, 130, 28)) {
            ui.merge_checked.clear();
            return;
        }
        if (hit(lx, ly, kWinX + 610, kWinY + 412, 238, 28)) {
            if (ui.merge_checked.empty()) {
                set_status(ui, "Marca al menos un regimiento para fusionar.");
                return;
            }
            int merged = 0;
            const auto ids = ui.merge_checked;
            for (std::uint32_t src_id : ids) {
                if (src_id == aid) continue;
                if (ctx.mil->merge_armies(aid, src_id).is_ok()) {
                    ++merged;
                    if (ctx.multi_sel_armies != nullptr) {
                        auto it = std::find(ctx.multi_sel_armies->begin(), ctx.multi_sel_armies->end(), src_id);
                        if (it != ctx.multi_sel_armies->end()) ctx.multi_sel_armies->erase(it);
                    }
                }
            }
            ui.merge_checked.clear();
            char msg[80];
            std::snprintf(msg, sizeof(msg), "Fusión completada: %d regimiento(s) integrados.", merged);
            set_status(ui, msg);
            return;
        }
    }
}

void render_army_ui(
    SDL_Renderer* renderer,
    const ArmyUiState& ui,
    const ArmyUiContext& ctx,
    int ox,
    int oy,
    int mouse_lx,
    int mouse_ly) noexcept {
    if (renderer == nullptr || ctx.world == nullptr || ctx.mil == nullptr || ctx.selected_army_id == nullptr) return;
    const auto* sa = ctx.mil->find_army(*ctx.selected_army_id);

    const int wx = ox + kWinX;
    const int wy = oy + kWinY;

    hud::fill_rc(renderer, wx - 4, wy - 4, kWinW + 8, kWinH + 8, hud::Color{6, 10, 14, 185});
    hud::draw_panel(renderer, wx, wy, kWinW, kWinH, true);

    hud::fill_rc(renderer, wx + 1, wy + 1, kWinW - 2, 28, hud::kBgDeep);
    hud::fill_rc(renderer, wx + 1, wy + 29, kWinW - 2, 1, hud::kBrassDim);

    if (sa == nullptr || !sa->is_alive()) {
        hud::draw_text(renderer, wx + 16, wy + 11, "GESTOR DE REGIMIENTO", hud::kBrass, 560);
        hud::draw_button_box(renderer, ox + kCloseX, oy + kCloseY, 22, 18, "X", false,
                             hit(mouse_lx, mouse_ly, kCloseX, kCloseY, 22, 18), hud::kCream);
        hud::draw_text(renderer, wx + kWinW / 2 - 190, wy + kWinH / 2 - 20,
                       "El regimiento seleccionado ya no está operativo.", hud::kWarn, 420);
        hud::draw_button_box(renderer, wx + kWinW / 2 - 90, wy + kWinH / 2 + 16, 180, 28,
                             "VOLVER AL MAPA", false,
                             hit(mouse_lx, mouse_ly, kWinX + kWinW / 2 - 90, kWinY + kWinH / 2 + 16, 180, 28),
                             hud::kBrass);
        hud::fill_rc(renderer, wx + 1, wy + kWinH - 24, kWinW - 2, 23, hud::kBgDeep);
        hud::fill_rc(renderer, wx + 1, wy + kWinH - 25, kWinW - 2, 1, hud::kBorder);
        hud::draw_text(renderer, wx + 14, wy + kWinH - 16,
                       ui.status_msg[0] ? ui.status_msg : "Pulsa X o VOLVER AL MAPA para regresar.",
                       hud::kMuted, kWinW - 28);
        return;
    }

    const bool is_naval = (sa->domain == military::UnitDomain::Naval);
    const bool is_air = (sa->domain == military::UnitDomain::Air);
    const bool is_balloon = is_air && ctx.mil->is_observation_balloon_only(*sa);
    const bool is_aircraft = is_air && !is_balloon;
    const bool has_ranged = (ctx.mil->army_bombard_range_px(sa->id) > 1.0f);
    bool has_fighter = false;
    if (is_aircraft) {
        for (const auto& ug : sa->units) {
            if (ug.quantity > 0 && ug.type == military::UnitType::Fighter) {
                has_fighter = true;
                break;
            }
        }
    }

    draw_flag_1908(renderer, wx + 10, wy + 8, 22, 14, sa->owner_nation);
    char hdr[112];
    const char* dom_title = is_naval ? "FLOTA NAVAL"
                          : is_balloon ? "GLOBO DE OBSERVACIÓN"
                          : is_aircraft ? "ESCUADRÓN AÉREO"
                          : "EJÉRCITO TERRESTRE";
    const hud::Color dom_col = is_naval ? hud::kCyan
                             : is_air ? hud::Color{118, 224, 192, 255}
                             : hud::kBrass;
    std::snprintf(hdr, sizeof(hdr), "%s: %s (#%u)", dom_title, sa->name.c_str(), sa->id);
    hud::draw_text(renderer, wx + 38, wy + 11, hdr, dom_col, 560);
    hud::draw_button_box(renderer, ox + kCloseX, oy + kCloseY, 22, 18, "X", false,
                         hit(mouse_lx, mouse_ly, kCloseX, kCloseY, 22, 18), hud::kCream);

    const char* tabs[3] = {
        is_naval ? "FLOTA Y ÓRDENES" : is_air ? "ESCUADRÓN Y MISIONES" : "COMPOSICIÓN Y ÓRDENES",
        is_naval ? "DIVIDIR FLOTA" : is_air ? "DIVIDIR ESCUADRÓN" : "DIVIDIR REGIMIENTO",
        is_naval ? "FUSIONAR FLOTAS" : is_air ? "FUSIONAR ESCUADRONES" : "FUSIONAR UNIDADES"
    };
    for (int i = 0; i < 3; ++i) {
        const bool act = (static_cast<int>(ui.tab) == i);
        hud::draw_button_box(renderer, wx + 12 + i * 164, wy + 34, 158, 22, tabs[i], act,
                             hit(mouse_lx, mouse_ly, kWinX + 12 + i * 164, kWinY + 34, 158, 22),
                             act ? dom_col : hud::kCream);
    }

    const char* loc_n = (sa->location_province < ctx.world->provinces.size())
        ? ctx.world->provinces[sa->location_province].name.c_str() : "Alta mar";
    const auto atk_br = ctx.mil->evaluate_army_strength(sa->id, true, sa->location_province);
    const auto def_br = ctx.mil->evaluate_army_strength(sa->id, false, sa->location_province);
    const float spd = ctx.mil->effective_army_speed_px_h(sa->id, sa->location_province);
    const int spd_kmh = ctx.mil->effective_army_speed_kmh(sa->id, sa->location_province);
    const bool on_rail = (sa->domain == military::UnitDomain::Land) &&
                         ctx.mil->is_railroad_operational_for(sa->location_province, sa->owner_nation);
    const std::int64_t eta_sec = (ctx.sim != nullptr)
                                     ? ctx.mil->remaining_route_seconds(sa->id, ctx.sim->current_time())
                                     : 0;

    if (ui.tab == ArmyUiTab::Details) {
        // Resumen y lista de tropas (izquierda)
        hud::draw_panel(renderer, wx + 14, wy + 66, 514, 376, false);
        char suml[160];
        if (is_naval) {
            const std::uint32_t wc = (sa->naval_node_id != military::kInvalidNavalNode &&
                                      ctx.mil->naval_graph().node(sa->naval_node_id) != nullptr)
                                         ? ctx.mil->naval_graph().node(sa->naval_node_id)->water_component
                                         : 0U;
            const std::int32_t cap_tot = sa->transport_capacity_total(ctx.mil->config());
            const std::int32_t cap_used = sa->cargo_used(ctx.mil->config());
            std::snprintf(suml, sizeof(suml),
                          "Puerto/Mar: %s | Cuenca #%u | Carga: %d/%d | Vel: %.1f px/h (~%d km/h)",
                          loc_n, static_cast<unsigned>(wc), cap_used, cap_tot,
                          static_cast<double>(spd), spd_kmh);
        } else if (is_balloon) {
            std::snprintf(suml, sizeof(suml),
                          "Posición: %s | Recon.: 300 km | Defensa AA: +40%% | Vel: ~%d km/h",
                          loc_n, spd_kmh);
        } else if (is_aircraft) {
            const char* base_n = (sa->home_airbase_province < ctx.world->provinces.size())
                                     ? ctx.world->provinces[sa->home_airbase_province].name.c_str()
                                     : loc_n;
            std::snprintf(suml, sizeof(suml),
                          "Base: %s | Misión: %s | Combust.: %d%% | Vel: ~%d km/h",
                          base_n, military::air_mission_es(sa->air_mission), sa->air_autonomy_pct, spd_kmh);
        } else {
            std::snprintf(suml, sizeof(suml),
                          "Ubicación: %s | Moral: %d%% | Org: %d%% | Vel: %.1f px/h (~%d km/h)%s%s",
                          loc_n, sa->morale, sa->organization, static_cast<double>(spd), spd_kmh,
                          on_rail ? " [FERRO]" : "",
                          sa->forced_march ? " [M.FORZ]" : "");
        }
        hud::draw_text(renderer, wx + 24, wy + 76, suml, hud::kCream, 494);
        char stsl[160];
        if (sa->bombard_active) {
            const char* b_tgt = (sa->bombard_target_province < ctx.world->provinces.size())
                                    ? ctx.world->provinces[sa->bombard_target_province].name.c_str()
                                    : "ENEMIGO";
            const std::int64_t rem_b = (ctx.sim != nullptr && sa->bombard_next_fire_time > ctx.sim->current_time())
                                           ? (sa->bombard_next_fire_time - ctx.sim->current_time())
                                           : 0;
            std::snprintf(stsl, sizeof(stsl),
                          "BOMB. -> %s (R%d, %02lld:%02lld) | Unid.: %d | Sum: %d%% | Atq: %d | Def: %d",
                          b_tgt, sa->bombard_rounds_fired,
                          static_cast<long long>(rem_b / 60),
                          static_cast<long long>(rem_b % 60),
                          sa->total_quantity(), sa->supply_pct,
                          atk_br.effective_attack, def_br.effective_defense);
        } else if (is_aircraft) {
            const float rng_px = ctx.mil->army_bombard_range_px(sa->id);
            const int rng_km = static_cast<int>(std::lround(
                static_cast<double>(rng_px) * static_cast<double>(ctx.mil->config().map_km_per_px)));
            std::snprintf(stsl, sizeof(stsl),
                          "Alc. op.: ~%d km | Radio patr.: %d px | Unid.: %d | Atq: %d | Def: %d",
                          rng_km, sa->patrol_radius_px, sa->total_quantity(),
                          atk_br.effective_attack, def_br.effective_defense);
        } else if (is_balloon) {
            std::snprintf(stsl, sizeof(stsl),
                          "Spotter artillería amiga (+%d%%) | Embarcable | Def: %d | HP: %d",
                          ctx.mil->config().balloon_spotter_bonus_pct,
                          def_br.effective_defense, sa->total_hp());
        } else if (ctx.sim != nullptr && sa->delay_until_time > ctx.sim->current_time()) {
            char del_b[24], eta_b[24];
            format_eta_es(sa->delay_until_time - ctx.sim->current_time(), del_b, sizeof(del_b));
            format_eta_es(eta_sec, eta_b, sizeof(eta_b));
            std::snprintf(stsl, sizeof(stsl), "DELAY: %s (ETA: %s) | Unid.: %d | Sum: %d%% | Atq: %d | Def: %d",
                          del_b, eta_b, sa->total_quantity(), sa->supply_pct,
                          atk_br.effective_attack, def_br.effective_defense);
        } else if (eta_sec > 0) {
            char eta_b[24];
            format_eta_es(eta_sec, eta_b, sizeof(eta_b));
            std::snprintf(stsl, sizeof(stsl), "Estado: %s (ETA: %s) | Unid.: %d | Sum: %d%% | Atq: %d | Def: %d",
                          military::operational_state_es(sa->state), eta_b,
                          sa->total_quantity(), sa->supply_pct,
                          atk_br.effective_attack, def_br.effective_defense);
        } else if (has_ranged) {
            const float rng_px = ctx.mil->army_bombard_range_px(sa->id);
            const int rng_km = static_cast<int>(std::lround(
                static_cast<double>(rng_px) * static_cast<double>(ctx.mil->config().map_km_per_px)));
            std::snprintf(stsl, sizeof(stsl),
                          "Estado: %s | Alc. fuego: ~%d km | Unid.: %d | Atq: %d | Def: %d",
                          military::operational_state_es(sa->state), rng_km,
                          sa->total_quantity(), atk_br.effective_attack, def_br.effective_defense);
        } else {
            std::snprintf(stsl, sizeof(stsl), "Estado: %s | Unidades: %d | Sum: %d%% | Atq: %d | Def: %d",
                          military::operational_state_es(sa->state), sa->total_quantity(),
                          sa->supply_pct, atk_br.effective_attack, def_br.effective_defense);
        }
        hud::draw_text(renderer, wx + 24, wy + 92, stsl, sa->bombard_active ? hud::kWarn : dom_col, 494);
        if (ctx.tooltips != nullptr && hit(mouse_lx, mouse_ly, kWinX + 20, kWinY + 70, 502, 36)) {
            ctx.tooltips->set_hover(wx + 240, wy + 108, build_army_strength_card(ctx.tooltips->context(), sa->id));
        }

        int list_hdr_y = wy + 110;
        const military::GeneralSpec* gen_spec = (sa->general_id != military::kInvalidGeneralId)
            ? military::find_general_spec(sa->general_id)
            : nullptr;
        if (gen_spec != nullptr) {
            const auto* gstate = ctx.mil->find_general_state(sa->owner_nation, sa->general_id);
            const std::int32_t glvl = (gstate != nullptr) ? gstate->level : 1;
            hud::fill_rc(renderer, wx + 22, wy + 110, 498, 30, hud::Color{24, 34, 42, 255});
            hud::draw_rc(renderer, wx + 22, wy + 110, 498, 30, hud::kBrassDim);
            draw_general_portrait_pixel(renderer, wx + 25, wy + 113, 24, *gen_spec);
            char gtitle[96];
            std::snprintf(gtitle, sizeof(gtitle), "%s (Nv.%d) — %s",
                          gen_spec->name, glvl, military::general_specialty_es(gen_spec->specialty));
            hud::draw_text(renderer, wx + 55, wy + 114, gtitle, hud::kBrass, 362);
            const auto& sk0 = gen_spec->skills[0];
            char gsub[96];
            std::snprintf(gsub, sizeof(gsub), "%s +%d%%",
                          sk0.name_es, military::evaluate_general_skill_value(sk0, glvl));
            hud::draw_text(renderer, wx + 55, wy + 127, gsub, hud::kGood, 362);
            if ((sa->owner_nation == ctx.player_nation_id) || ctx.dev_mode) {
                hud::draw_button_box(renderer, wx + 428, wy + 114, 86, 22, "RETIRAR", false,
                                     hit(mouse_lx, mouse_ly, kWinX + 428, kWinY + 114, 86, 22), hud::kWarn);
            }
            if (ctx.tooltips != nullptr && hit(mouse_lx, mouse_ly, kWinX + 22, kWinY + 110, 402, 30)) {
                TooltipCard gc;
                gc.reset(TooltipCardKind::Info, gen_spec->name, gen_spec->title_es);
                for (const auto& sk : gen_spec->skills) {
                    char vb[24];
                    std::snprintf(vb, sizeof(vb), "+%d%%", military::evaluate_general_skill_value(sk, glvl));
                    gc.add_pair(sk.name_es, vb, TooltipTone::Good);
                }
                if (gen_spec->bio_es != nullptr && gen_spec->bio_es[0] != '\0') {
                    gc.add_wrap(gen_spec->bio_es, TooltipTone::Muted);
                }
                ctx.tooltips->set_hover(ox + mouse_lx, wy + 142, gc);
            }
            list_hdr_y = wy + 144;
        }

        hud::fill_rc(renderer, wx + 22, list_hdr_y, 498, 18, hud::kBgDeep);
        hud::draw_text(renderer, wx + 28, list_hdr_y + 5, "UNIDAD                CANT.   HP TOT.   ATQ   DEF   VEL    EXP", hud::kBrass, 486);

        int ry = list_hdr_y + 22;
        for (const auto& g : sa->units) {
            if (ry > wy + 408) break;
            const auto& ud = military::unit_def(ctx.mil->config(), g.type);
            hud::fill_rc(renderer, wx + 22, ry, 498, 28, hud::kBgSub);
            military::draw_unit_icon(renderer, g.type, wx + 28, ry + 8, hud::kCream, 1);
            hud::draw_text(renderer, wx + 42, ry + 10, ud.name_es, hud::kCream, 128);
            char row[96];
            std::snprintf(row, sizeof(row), "x%-4d   %-6d    %-3d   %-3d   %-4.1f  %d%%",
                          g.quantity, g.hp_total, ud.attack, ud.defense,
                          static_cast<double>(ud.speed_px_per_hour), g.experience);
            hud::draw_text(renderer, wx + 172, ry + 10, row, hud::kMuted, 340);
            if (ctx.tooltips != nullptr && hit(mouse_lx, mouse_ly, kWinX + 22, ry - oy, 498, 28)) {
                TooltipCard tc;
                tc.reset(TooltipCardKind::Breakdown, ud.name_es, "Especificaciones de unidad");
                char b[40];
                std::snprintf(b, sizeof(b), "%d", g.quantity);
                tc.add_pair("Cantidad", b, TooltipTone::Brass);
                std::snprintf(b, sizeof(b), "%d / %d", g.hp_total, g.quantity * ud.max_hp);
                tc.add_pair("Salud total", b, TooltipTone::Good);
                std::snprintf(b, sizeof(b), "%d / %d", ud.attack, ud.defense);
                tc.add_pair("Ataque / Defensa", b, TooltipTone::Text);
                std::snprintf(b, sizeof(b), "%.1f px/h", static_cast<double>(ud.speed_px_per_hour));
                tc.add_pair("Velocidad base", b, TooltipTone::Cyan);
                if (ud.range_hops > 0) {
                    const float r_px = ctx.mil->unit_bombard_range_px(g.type);
                    const int r_km = static_cast<int>(
                        std::lround(static_cast<double>(r_px) * static_cast<double>(ctx.mil->config().map_km_per_px)));
                    std::snprintf(b, sizeof(b), "%d km (%u s.)", r_km, static_cast<unsigned>(ud.range_hops));
                    tc.add_pair("Alcance", b, TooltipTone::Warn);
                }
                std::snprintf(b, sizeof(b), "%d%%", g.experience);
                tc.add_pair("Experiencia", b, TooltipTone::Good);
                if (ud.description_es != nullptr && ud.description_es[0] != '\0') {
                    tc.add_wrap(ud.description_es, TooltipTone::Muted);
                }
                tc.add_drill_link("Fuerza total", TooltipDrillKind::ArmyStrength, sa->id, 0U);
                ctx.tooltips->set_hover(ox + mouse_lx, ry + 28, tc);
            }
            ry += 30;
        }

        // Panel de órdenes diferenciado por dominio (derecha)
        hud::draw_panel(renderer, wx + 536, wy + 66, 314, 376, false);
        const int ox_b = wx + 544;
        const bool has_delay = (sa->delay_event_id != simulation::kInvalidEventId);

        if (is_naval) {
            hud::draw_text(renderer, wx + 544, wy + 78, "REGLA DE COMBATE NAVAL:", hud::kCyan, 240);
            const char* plbls[3] = {"PASIVA", "DEFENSIVA", "OFENSIVA"};
            for (int pi = 0; pi < 3; ++pi) {
                const bool act = (static_cast<int>(sa->posture) == pi);
                hud::draw_button_box(renderer, wx + 544 + pi * 102, wy + 120, 96, 24, plbls[pi],
                                     act, false, act ? hud::kCyan : hud::kCream);
            }
            hud::draw_text(renderer, wx + 544, wy + 100, military::combat_posture_es(sa->posture), hud::kCream, 220);
            hud::draw_text(renderer, wx + 544, wy + 149, "ÓRDENES DE FLOTA:", hud::kCyan, 240);
            hud::draw_button_box(renderer, ox_b, wy + 162, 148, 26, "ZARPAR / MOVER", false, false, hud::kCyan);
            hud::draw_button_box(renderer, ox_b + 156, wy + 162, 148, 26,
                                 has_ranged ? "BOMBARDEO COSTA" : "SIN CAÑONES",
                                 false, false, has_ranged ? hud::kWarn : hud::kMuted);
            hud::draw_button_box(renderer, ox_b, wy + 194, 148, 26,
                                 sa->is_carrying_troops() ? "DESEMBARCAR..." : "SIN CARGA",
                                 sa->is_carrying_troops(), false,
                                 sa->is_carrying_troops() ? hud::kGood : hud::kMuted);
            hud::draw_button_box(renderer, ox_b + 156, wy + 194, 148, 26, "RUTA / ESCALA", false, false, hud::kCyan);
            hud::draw_button_box(renderer, ox_b, wy + 226, 148, 26,
                                 sa->bombard_active ? "DETENER BOMB." : "LIMP. ESCALAS",
                                 sa->bombard_active, false, hud::kCream);
            hud::draw_button_box(renderer, ox_b + 156, wy + 226, 148, 26, "RETIRADA NAVAL", false, false, hud::kWarn);
            hud::draw_button_box(renderer, ox_b, wy + 258, 148, 26, "DETENER FLOTA", false, false, hud::kBad);
            hud::draw_button_box(renderer, ox_b + 156, wy + 258, 148, 26, "CENTRAR CÁMARA", false, false, hud::kBrass);
            hud::draw_button_box(renderer, ox_b, wy + 300, 148, 28, "DIVIDIR FLOTA...", false, false, hud::kGood);
            hud::draw_button_box(renderer, ox_b + 156, wy + 300, 148, 28, "FUSIONAR FLOTAS...", false, false, hud::kCyan);
            hud::draw_button_box(renderer, ox_b, wy + 336, 304, 26,
                                 sa->location_province < ctx.world->provinces.size()
                                     ? "IR A PUERTO ACTUAL" : "EN ALTA MAR (SIN PUERTO)",
                                 false, false, sa->location_province < ctx.world->provinces.size() ? hud::kCream : hud::kMuted);
            hud::draw_button_box(renderer, ox_b, wy + 368, 148, 26, "+1H DELAY", has_delay, false, hud::kBrass);
            if (sa->bombard_active) {
                hud::draw_button_box(renderer, ox_b + 156, wy + 368, 148, 26, "DETENER BOMB.", true, false, hud::kWarn);
            } else if (has_delay) {
                hud::draw_button_box(renderer, ox_b + 156, wy + 368, 148, 26, "ZARPAR AHORA", false, false, hud::kGood);
            } else {
                hud::draw_button_box(renderer, ox_b + 156, wy + 368, 148, 26, "+6H DELAY", false, false, hud::kBrass);
            }
        } else if (is_aircraft) {
            hud::draw_text(renderer, wx + 544, wy + 78, "AUTONOMÍA / COMBUSTIBLE:", dom_col, 260);
            hud::fill_rc(renderer, ox_b, wy + 98, 304, 14, hud::kBgDeep);
            const int fill_w = std::clamp((sa->air_autonomy_pct * 300) / 100, 0, 300);
            const hud::Color fuel_c = (sa->air_autonomy_pct <= 25) ? hud::kBad
                                    : (sa->air_autonomy_pct <= 55) ? hud::kWarn : hud::kGood;
            hud::fill_rc(renderer, ox_b + 2, wy + 100, fill_w, 10, fuel_c);
            hud::draw_rc(renderer, ox_b, wy + 98, 304, 14, hud::kBorder);
            char fb[48];
            std::snprintf(fb, sizeof(fb), "MISIÓN: %s | FUEL %d%%",
                          military::air_mission_es(sa->air_mission), sa->air_autonomy_pct);
            hud::draw_text(renderer, ox_b, wy + 118, fb, fuel_c, 300);

            hud::draw_text(renderer, wx + 544, wy + 149, "ÓRDENES DE ESCUADRÓN:", dom_col, 260);
            hud::draw_button_box(renderer, ox_b, wy + 162, 148, 26, "REUBICAR BASE", false, false, hud::kCream);
            hud::draw_button_box(renderer, ox_b + 156, wy + 162, 148, 26, "PATRULLA ARMADA",
                                 sa->air_mission == military::AirMission::Patrol, false, dom_col);
            hud::draw_button_box(renderer, ox_b, wy + 194, 148, 26, "ATAQUE DIRECTO", false, false, hud::kWarn);
            hud::draw_button_box(renderer, ox_b + 156, wy + 194, 148, 26,
                                 has_fighter ? "INTERCEPTAR" : "SOLO CAZAS",
                                 sa->air_mission == military::AirMission::Intercept, false,
                                 has_fighter ? hud::kBrass : hud::kMuted);
            hud::draw_button_box(renderer, ox_b, wy + 226, 148, 26, "REGRESAR (RTB)", false, false, hud::kCyan);
            hud::draw_button_box(renderer, ox_b + 156, wy + 226, 148, 26, "RETIRADA AÉREA", false, false, hud::kWarn);
            hud::draw_button_box(renderer, ox_b, wy + 258, 148, 26, "DETENER MISIÓN", false, false, hud::kBad);
            hud::draw_button_box(renderer, ox_b + 156, wy + 258, 148, 26, "CENTRAR CÁMARA", false, false, hud::kBrass);
            hud::draw_button_box(renderer, ox_b, wy + 300, 148, 28, "DIVIDIR ESC...", false, false, hud::kGood);
            hud::draw_button_box(renderer, ox_b + 156, wy + 300, 148, 28, "FUSIONAR ESC...", false, false, hud::kCyan);
            hud::draw_button_box(renderer, ox_b, wy + 336, 304, 26, "IR A BASE ACTUAL", false, false, hud::kCream);
            if (sa->bombard_active) {
                hud::draw_button_box(renderer, ox_b, wy + 368, 304, 26, "DETENER BOMBARDEO AÉREO", true, false, hud::kWarn);
            } else {
                hud::draw_text(renderer, ox_b, wy + 374,
                               "Patrulla ataca enemigos en su radio y RTB si <=20% fuel.", hud::kMuted, 300);
            }
        } else if (is_balloon) {
            hud::draw_text(renderer, wx + 544, wy + 78, "ROL DE GLOBO CAUTIVO:", dom_col, 260);
            hud::fill_rc(renderer, ox_b, wy + 98, 304, 44, hud::kBgDeep);
            hud::draw_rc(renderer, ox_b, wy + 98, 304, 44, hud::kBorder);
            hud::draw_text(renderer, ox_b + 8, wy + 105, "Reconocimiento activo: radio 300 km", dom_col, 288);
            hud::draw_text(renderer, ox_b + 8, wy + 121, "Defensa AA +40% | Embarcable por mar", hud::kGood, 288);

            hud::draw_text(renderer, wx + 544, wy + 149, "ÓRDENES DE OBSERVACIÓN:", dom_col, 260);
            hud::draw_button_box(renderer, ox_b, wy + 162, 148, 26, "MOVER / EMBARCAR", false, false, hud::kCream);
            hud::draw_button_box(renderer, ox_b + 156, wy + 162, 148, 26, "PATRULLA RECON.",
                                 sa->air_mission == military::AirMission::Patrol, false, dom_col);
            hud::draw_button_box(renderer, ox_b, wy + 258, 148, 26, "DETENER", false, false, hud::kBad);
            hud::draw_button_box(renderer, ox_b + 156, wy + 258, 148, 26, "CENTRAR CÁMARA", false, false, hud::kBrass);
            hud::draw_button_box(renderer, ox_b, wy + 300, 148, 28, "DIVIDIR...", false, false, hud::kGood);
            hud::draw_button_box(renderer, ox_b + 156, wy + 300, 148, 28, "FUSIONAR...", false, false, hud::kCyan);
            hud::draw_button_box(renderer, ox_b, wy + 336, 304, 26, "IR A PROVINCIA ACTUAL", false, false, hud::kCream);
            hud::draw_text(renderer, ox_b, wy + 374,
                           "Sin ataque ofensivo. Acompaña y protege tu artillería.", hud::kMuted, 300);
        } else {
            hud::draw_text(renderer, wx + 544, wy + 78, "POSTURA TÁCTICA:", hud::kBrass, 220);
            const char* plbls[3] = {"PASIVA", "DEFENSIVA", "OFENSIVA"};
            for (int pi = 0; pi < 3; ++pi) {
                const bool act = (static_cast<int>(sa->posture) == pi);
                hud::draw_button_box(renderer, wx + 544 + pi * 102, wy + 120, 96, 24, plbls[pi],
                                     act, false, act ? hud::kBrass : hud::kCream);
            }
            hud::draw_text(renderer, wx + 544, wy + 100, military::combat_posture_es(sa->posture), hud::kCyan, 220);
            hud::draw_text(renderer, wx + 544, wy + 149, "ÓRDENES DE CAMPAÑA:", hud::kBrass, 240);

            hud::draw_button_box(renderer, ox_b, wy + 162, 148, 26, "MOVER EN MAPA", false, false, hud::kCream);
            hud::draw_button_box(renderer, ox_b + 156, wy + 162, 148, 26,
                                 has_ranged ? "ATAQUE DIST." : "SIN ARTILL.",
                                 false, false, has_ranged ? hud::kWarn : hud::kMuted);
            hud::draw_button_box(renderer, ox_b, wy + 194, 148, 26, "MOVER + ATACAR", sa->attack_move, false, hud::kCream);
            hud::draw_button_box(renderer, ox_b + 156, wy + 194, 148, 26,
                                 sa->forced_march ? "M. FORZ.: ON" : "M. FORZ.: OFF",
                                 sa->forced_march, false, sa->forced_march ? hud::kWarn : hud::kCream);
            hud::draw_button_box(renderer, ox_b, wy + 226, 148, 26,
                                 sa->garrison_mode ? "GUARNICIÓN: ON" : "GUARNICIÓN: OFF",
                                 sa->garrison_mode, false, hud::kCyan);
            hud::draw_button_box(renderer, ox_b + 156, wy + 226, 148, 26, "RETIRADA", false, false, hud::kWarn);
            hud::draw_button_box(renderer, ox_b, wy + 258, 148, 26, "DETENER TODO", false, false, hud::kBad);
            hud::draw_button_box(renderer, ox_b + 156, wy + 258, 148, 26, "CENTRAR CÁMARA", false, false, hud::kBrass);

            hud::draw_button_box(renderer, ox_b, wy + 300, 148, 28, "DIVIDIR...", false, false, hud::kGood);
            hud::draw_button_box(renderer, ox_b + 156, wy + 300, 148, 28, "FUSIONAR...", false, false, hud::kCyan);
            hud::draw_button_box(renderer, ox_b, wy + 336, 304, 26, "IR A PROVINCIA ACTUAL", false, false, hud::kCream);
            hud::draw_button_box(renderer, ox_b, wy + 368, 148, 26, "+1H DELAY", has_delay, false, hud::kBrass);
            if (sa->bombard_active) {
                hud::draw_button_box(renderer, ox_b + 156, wy + 368, 148, 26, "DETENER BOMB.", true, false, hud::kWarn);
            } else if (has_delay) {
                hud::draw_button_box(renderer, ox_b + 156, wy + 368, 148, 26, "SALIR AHORA", false, false, hud::kGood);
            } else {
                hud::draw_button_box(renderer, ox_b + 156, wy + 368, 148, 26, "+6H DELAY", false, false, hud::kBrass);
            }
        }

        if (ctx.tooltips != nullptr && !is_air) {
            const bool is_moving = (sa->state == military::OperationalState::InTransit || eta_sec > 0 || has_delay);
            if (hit(mouse_lx, mouse_ly, kWinX + 544, kWinY + 120, 300, 24)) {
                ctx.tooltips->set_hover_concept(ox + mouse_lx, wy + 146, ConceptId::CombatPosture);
            } else if (!is_naval && hit(mouse_lx, mouse_ly, kWinX + 544 + 156, kWinY + 194, 148, 26)) {
                ctx.tooltips->set_hover_concept(ox + mouse_lx, wy + 222, ConceptId::ForcedMarch);
            } else if (hit(mouse_lx, mouse_ly, kWinX + 544, kWinY + 368, 148, 26) ||
                       hit(mouse_lx, mouse_ly, kWinX + 544 + 156, kWinY + 368, 148, 26)) {
                if (!sa->bombard_active && !is_moving) {
                    ctx.tooltips->set_hover_simple(ox + mouse_lx, wy + 360, "Delay no disponible",
                        "NO DISP: Ordene primero una marcha en el mapa.",
                        "El comando Delay retrasa una salida ya trazada.", nullptr, nullptr, TooltipCardKind::Action);
                } else {
                    ctx.tooltips->set_hover_concept(ox + mouse_lx, wy + 360, ConceptId::MoveDelay);
                }
            } else if (!is_naval && hit(mouse_lx, mouse_ly, kWinX + 544, kWinY + 226, 148, 26)) {
                ctx.tooltips->set_hover_simple(ox + mouse_lx, wy + 254, "Modo guarnición",
                    "Atrinchera la unidad en la provincia actual.",
                    "Aumenta defensa y estabiliza moral provincial baja.", nullptr, nullptr, TooltipCardKind::Action);
            } else if (hit(mouse_lx, mouse_ly, kWinX + 544, kWinY + 258, 148, 26)) {
                ctx.tooltips->set_hover_simple(ox + mouse_lx, wy + 286, "Detener todo",
                    "Cancela movimiento, waypoints, Delay y bombardeo.", nullptr, nullptr, nullptr, TooltipCardKind::Action);
            }
        }
    } else if (ui.tab == ArmyUiTab::Split) {
        hud::draw_text(renderer, wx + 16, wy + 68,
                       "ELIGE EXACTAMENTE CUÁNTAS UNIDADES DE CADA TIPO SEPARAR EN UN NUEVO REGIMIENTO:",
                       hud::kBrass, 820);
        hud::fill_rc(renderer, wx + 14, wy + 84, 586, 18, hud::kBgDeep);
        hud::draw_text(renderer, wx + 22, wy + 89, "UNIDAD                    DISP.   SELECCIÓN DE DIVISIÓN", hud::kMuted, 560);

        std::int32_t keep_u = 0, split_u = 0;
        std::int32_t keep_atk = 0, split_atk = 0;
        const std::size_t n = std::min<std::size_t>(sa->units.size(), ui.split_counts.size());
        int ry = wy + 104;
        for (std::size_t i = 0; i < n && ry < wy + 330; ++i) {
            const auto& g = sa->units[i];
            const auto& ud = military::unit_def(ctx.mil->config(), g.type);
            const std::int32_t sel = std::clamp(ui.split_counts[i], 0, g.quantity);
            keep_u += (g.quantity - sel);
            split_u += sel;
            keep_atk += (g.quantity - sel) * ud.attack;
            split_atk += sel * ud.attack;

            hud::fill_rc(renderer, wx + 14, ry, 586, 32, hud::kBgSub);
            hud::draw_rc(renderer, wx + 14, ry, 586, 32, sel > 0 ? hud::kBrassDim : hud::kBorder);
            military::draw_unit_icon(renderer, g.type, wx + 22, ry + 10, hud::kCream, 1);
            hud::draw_text(renderer, wx + 36, ry + 12, ud.name_es, hud::kCream, 148);
            char avb[16];
            std::snprintf(avb, sizeof(avb), "%d", g.quantity);
            hud::draw_text(renderer, wx + 194, ry + 12, avb, hud::kMuted, 46);

            hud::draw_button_box(renderer, wx + 260, ry + 5, 32, 22, "-5", false, false, hud::kCream);
            hud::draw_button_box(renderer, wx + 296, ry + 5, 28, 22, "-1", false, false, hud::kCream);
            hud::fill_rc(renderer, wx + 328, ry + 5, 62, 22, hud::kBgDeep);
            hud::draw_rc(renderer, wx + 328, ry + 5, 62, 22, sel > 0 ? hud::kBrass : hud::kBorder);
            char sb[16];
            std::snprintf(sb, sizeof(sb), "%d", sel);
            hud::draw_text(renderer, wx + 346, ry + 12, sb, sel > 0 ? hud::kBrass : hud::kMuted, 40);
            hud::draw_button_box(renderer, wx + 394, ry + 5, 28, 22, "+1", false, false, hud::kCream);
            hud::draw_button_box(renderer, wx + 426, ry + 5, 32, 22, "+5", false, false, hud::kCream);
            hud::draw_button_box(renderer, wx + 464, ry + 5, 42, 22, "50%", false, false, hud::kCyan);
            hud::draw_button_box(renderer, wx + 510, ry + 5, 48, 22, "TODO", false, false, hud::kBrass);
            hud::draw_button_box(renderer, wx + 562, ry + 5, 28, 22, "0", false, false, hud::kMuted);
            ry += 34;
        }

        // Vista previa comparativa derecha
        hud::draw_panel(renderer, wx + 610, wy + 84, 238, 316, true);
        hud::draw_text(renderer, wx + 622, wy + 96, "VISTA PREVIA DIVISIÓN:", hud::kBrass, 210);
        hud::fill_rc(renderer, wx + 622, wy + 120, 214, 96, hud::kBgSub);
        hud::draw_rc(renderer, wx + 622, wy + 120, 214, 96, hud::kBorder);
        hud::draw_text(renderer, wx + 632, wy + 130, "ORIGINAL (PERMANECE):", hud::kCream, 194);
        char kp[64], kpa[64];
        std::snprintf(kp, sizeof(kp), "Unidades: %d", keep_u);
        std::snprintf(kpa, sizeof(kpa), "Ataque base: %d", keep_atk);
        hud::draw_text(renderer, wx + 632, wy + 150, kp, hud::kCream, 194);
        hud::draw_text(renderer, wx + 632, wy + 166, kpa, hud::kMuted, 194);

        hud::fill_rc(renderer, wx + 622, wy + 230, 214, 96, hud::kBgBtnActive);
        hud::draw_rc(renderer, wx + 622, wy + 230, 214, 96, hud::kGood);
        hud::draw_text(renderer, wx + 632, wy + 240, "NUEVO REGIMIENTO:", hud::kGood, 194);
        char sp[64], spa[64];
        std::snprintf(sp, sizeof(sp), "Unidades: %d", split_u);
        std::snprintf(spa, sizeof(spa), "Ataque base: %d", split_atk);
        hud::draw_text(renderer, wx + 632, wy + 260, sp, hud::kCream, 194);
        hud::draw_text(renderer, wx + 632, wy + 276, spa, hud::kBrass, 194);

        hud::draw_button_box(renderer, wx + 14, wy + 412, 168, 28, "MITAD (50% TODO)", false, false, hud::kCyan);
        hud::draw_button_box(renderer, wx + 190, wy + 412, 140, 28, "LIMPIAR", false, false, hud::kMuted);
        hud::draw_button_box(renderer, wx + 610, wy + 412, 238, 28, "CONFIRMAR DIVISIÓN",
                             (split_u > 0 && keep_u > 0), false, hud::kGood);
    } else {
        const auto cands = merge_candidates_in_same_province(ctx, *sa);
        hud::draw_text(renderer, wx + 16, wy + 68,
                       "MARCA QUÉ REGIMIENTOS AMIGOS MUY CERCANOS DESEAS FUSIONAR EN ESTE:",
                       hud::kBrass, 820);
        hud::fill_rc(renderer, wx + 14, wy + 84, 540, 18, hud::kBgDeep);
        hud::draw_text(renderer, wx + 22, wy + 89, "SEL   REGIMIENTO                  UNIDADES   MORAL", hud::kMuted, 520);

        int add_units = 0;
        int add_armies = 0;
        int ry = wy + 104;
        if (cands.empty()) {
            hud::draw_text(renderer, wx + 24, ry + 14,
                           "No hay otros regimientos amigos suficientemente cerca de esta unidad.",
                           hud::kMuted, 520);
            hud::draw_text(renderer, wx + 24, ry + 34,
                           "Acércalos al mismo punto de carretera o ciudad para poder fusionarlos.",
                           hud::kCyan, 520);
        } else {
            for (std::uint32_t cid : cands) {
                if (ry > wy + 370) break;
                const auto* ca = ctx.mil->find_army(cid);
                if (ca == nullptr) continue;
                const bool dual_gen =
                    (sa->general_id != military::kInvalidGeneralId && ca->general_id != military::kInvalidGeneralId);
                const bool chk = !dual_gen && is_checked(ui.merge_checked, cid);
                if (chk) {
                    add_units += ca->total_quantity();
                    ++add_armies;
                }
                hud::fill_rc(renderer, wx + 14, ry, 540, 32,
                             dual_gen ? hud::Color{44, 24, 26, 255} : (chk ? hud::kBgBtnActive : hud::kBgSub));
                hud::draw_rc(renderer, wx + 14, ry, 540, 32,
                             dual_gen ? hud::kBad : (chk ? hud::kBrass : hud::kBorder));
                hud::fill_rc(renderer, wx + 24, ry + 10, 12, 12, chk ? hud::kGood : hud::kBgDeep);
                hud::draw_rc(renderer, wx + 24, ry + 10, 12, 12, chk ? hud::kCream : hud::kBorder);
                hud::draw_text(renderer, wx + 46, ry + 12, ca->name.c_str(), hud::kCream, 230);
                char inf[64];
                std::snprintf(inf, sizeof(inf), "%d unid.   %d%%", ca->total_quantity(), ca->morale);
                hud::draw_text(renderer, wx + 290, ry + 12, inf, hud::kBrass, 140);
                if (dual_gen) {
                    hud::draw_text(renderer, wx + 412, ry + 12, "[BLOQ: 2 GENERALES]", hud::kBad, 136);
                }
                ry += 36;
            }
        }

        hud::draw_panel(renderer, wx + 566, wy + 84, 282, 316, true);
        hud::draw_text(renderer, wx + 578, wy + 96, "RESULTADO DE FUSIÓN:", hud::kBrass, 250);
        char s1[64], s2[64], s3[64];
        std::snprintf(s1, sizeof(s1), "Base: %d unidades", sa->total_quantity());
        std::snprintf(s2, sizeof(s2), "Sumar: +%d (%d reg.)", add_units, add_armies);
        std::snprintf(s3, sizeof(s3), "TOTAL: %d unidades", sa->total_quantity() + add_units);
        hud::draw_text(renderer, wx + 578, wy + 130, s1, hud::kCream, 250);
        hud::draw_text(renderer, wx + 578, wy + 150, s2, hud::kCyan, 250);
        hud::fill_rc(renderer, wx + 578, wy + 178, 258, 1, hud::kBorder);
        hud::draw_text(renderer, wx + 578, wy + 194, s3, hud::kGood, 250);

        hud::draw_button_box(renderer, wx + 14, wy + 412, 160, 28, "MARCAR TODOS", false, false, hud::kCyan);
        hud::draw_button_box(renderer, wx + 182, wy + 412, 130, 28, "NINGUNO", false, false, hud::kMuted);
        hud::draw_button_box(renderer, wx + 610, wy + 412, 238, 28, "FUSIONAR SELECCIÓN",
                             add_armies > 0, false, hud::kGood);
    }

    hud::fill_rc(renderer, wx + 1, wy + kWinH - 24, kWinW - 2, 23, hud::kBgDeep);
    hud::fill_rc(renderer, wx + 1, wy + kWinH - 25, kWinW - 2, 1, hud::kBorder);
    hud::draw_text(renderer, wx + 14, wy + kWinH - 16,
                   ui.status_msg[0] ? ui.status_msg : "CTRL+CLIC o arrastre con SHIFT en el mapa para multiselección | Clic derecho: mover.",
                   ui.status_msg[0] ? hud::kBrass : hud::kMuted, kWinW - 28);
}

} // namespace engine::runtime
