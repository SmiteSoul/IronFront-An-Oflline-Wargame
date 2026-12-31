#include "engine/runtime/generals_ui.hpp"

#include <SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

#include "engine/runtime/flags_1908.hpp"
#include "engine/runtime/hud_theme.hpp"
#include "engine/runtime/tooltip_system.hpp"

namespace engine::runtime {
namespace {

using hud::Color;

constexpr int kWinX = 48;
constexpr int kWinY = 40;
constexpr int kWinW = 864;
constexpr int kWinH = 484;
constexpr int kCloseX = kWinX + kWinW - 30;
constexpr int kCloseY = kWinY + 7;

constexpr int kRosterX = kWinX + 12;
constexpr int kRosterY = kWinY + 34;
constexpr int kRosterW = 488;
constexpr int kRosterH = 352;
constexpr int kCardW = 232;
constexpr int kCardH = 82;
constexpr int kCardGapX = 8;
constexpr int kCardGapY = 6;
constexpr int kVisibleRows = 4;

constexpr int kSlotsX = kWinX + 12;
constexpr int kSlotsY = kWinY + 392;
constexpr int kSlotsW = 488;
constexpr int kSlotsH = 62;

constexpr int kInspX = kWinX + 508;
constexpr int kInspY = kWinY + 34;
constexpr int kInspW = 344;
constexpr int kInspH = 420;

bool hit_box(int lx, int ly, int x, int y, int w, int h) noexcept {
    return lx >= x && lx < (x + w) && ly >= y && ly < (y + h);
}

void set_gen_status(GeneralsUiState& ui, const char* msg) noexcept {
    std::snprintf(ui.status_msg, sizeof(ui.status_msg), "%s", msg != nullptr ? msg : "");
}

void format_hms_es(std::int64_t secs, char* buf, std::size_t n) noexcept {
    if (buf == nullptr || n == 0U) return;
    if (secs <= 0) {
        std::snprintf(buf, n, "0m");
        return;
    }
    const long long total_m = static_cast<long long>((secs + 59) / 60);
    const long long h = total_m / 60;
    const long long m = total_m % 60;
    if (h > 0) {
        std::snprintf(buf, n, "%lldh %02lldm", h, m);
    } else {
        std::snprintf(buf, n, "%lldm", total_m);
    }
}

void draw_star_glyph(SDL_Renderer* r, int cx, int cy, Color c) noexcept {
    hud::fill_rc(r, cx - 1, cy - 3, 2, 6, c);
    hud::fill_rc(r, cx - 3, cy - 1, 6, 2, c);
    hud::fill_rc(r, cx - 2, cy - 2, 4, 4, c);
}

struct SortedGeneralEntry {
    const military::GeneralState* state = nullptr;
    const military::GeneralSpec* spec = nullptr;
};

std::vector<SortedGeneralEntry> collect_nation_roster(const GeneralsUiContext& ctx) {
    std::vector<SortedGeneralEntry> out;
    if (ctx.mil == nullptr || ctx.player_nation_id == world::kNoNation) return out;
    const auto list = ctx.mil->generals_for_nation(ctx.player_nation_id);
    out.reserve(list.size());
    for (const military::GeneralState* st : list) {
        if (st == nullptr) continue;
        const military::GeneralSpec* sp = military::find_general_spec(st->general_id);
        if (sp == nullptr) continue;
        out.push_back({st, sp});
    }
    std::sort(out.begin(), out.end(), [](const SortedGeneralEntry& a, const SortedGeneralEntry& b) {
        if (a.spec->unlock_day != b.spec->unlock_day) return a.spec->unlock_day < b.spec->unlock_day;
        return a.spec->id < b.spec->id;
    });
    return out;
}

void ensure_valid_selection(GeneralsUiState& ui, const std::vector<SortedGeneralEntry>& roster) noexcept {
    for (const auto& e : roster) {
        if (e.spec->id == ui.selected_general_id) return;
    }
    if (!roster.empty()) {
        ui.selected_general_id = roster.front().spec->id;
    } else {
        ui.selected_general_id = military::kInvalidGeneralId;
    }
}

Color status_color(military::GeneralStatus st) noexcept {
    switch (st) {
        case military::GeneralStatus::Locked:     return hud::kMuted;
        case military::GeneralStatus::Ready:      return hud::kGood;
        case military::GeneralStatus::Mobilizing: return hud::kWarn;
        case military::GeneralStatus::Deployed:   return hud::kCyan;
        case military::GeneralStatus::Recovering: return hud::kBad;
        default:                                  return hud::kMuted;
    }
}

} // namespace

void draw_general_portrait_pixel(
    SDL_Renderer* r,
    int x,
    int y,
    int size,
    const military::GeneralSpec& spec,
    std::uint8_t border_r,
    std::uint8_t border_g,
    std::uint8_t border_b) noexcept {
    if (r == nullptr || size < 10) return;

    const auto& p = spec.portrait;
    auto px = [&](float u, float v, float w, float h, Color c) noexcept {
        const int rx = x + static_cast<int>(u * static_cast<float>(size));
        const int ry = y + static_cast<int>(v * static_cast<float>(size));
        const int rw = std::max(1, static_cast<int>(w * static_cast<float>(size) + 0.5f));
        const int rh = std::max(1, static_cast<int>(h * static_cast<float>(size) + 0.5f));
        hud::fill_rc(r, rx, ry, rw, rh, c);
    };

    // Fondo de retrato sobrio según especialidad
    Color bg{24, 34, 42, 255};
    if (spec.specialty == military::GeneralSpecialty::Naval) bg = Color{18, 34, 52, 255};
    else if (spec.specialty == military::GeneralSpecialty::Air) bg = Color{28, 42, 54, 255};
    else if (spec.specialty == military::GeneralSpecialty::Artillery) bg = Color{36, 30, 26, 255};
    hud::fill_rc(r, x, y, size, size, bg);

    const Color uniform{p.uniform_r, p.uniform_g, p.uniform_b, 255};
    const Color unif_dark{
        static_cast<std::uint8_t>(std::max(0, static_cast<int>(p.uniform_r) - 24)),
        static_cast<std::uint8_t>(std::max(0, static_cast<int>(p.uniform_g) - 24)),
        static_cast<std::uint8_t>(std::max(0, static_cast<int>(p.uniform_b) - 24)), 255};
    const Color trim{p.trim_r, p.trim_g, p.trim_b, 255};
    const Color skin{p.skin_r, p.skin_g, p.skin_b, 255};
    const Color skin_sh{
        static_cast<std::uint8_t>(std::max(0, static_cast<int>(p.skin_r) - 26)),
        static_cast<std::uint8_t>(std::max(0, static_cast<int>(p.skin_g) - 26)),
        static_cast<std::uint8_t>(std::max(0, static_cast<int>(p.skin_b) - 24)), 255};
    const Color hair{p.hair_r, p.hair_g, p.hair_b, 255};

    // Hombros, guerrera, cuello y charreteras
    px(0.10f, 0.72f, 0.80f, 0.28f, uniform);
    px(0.14f, 0.72f, 0.16f, 0.08f, trim); // charretera izquierda
    px(0.70f, 0.72f, 0.16f, 0.08f, trim); // charretera derecha
    px(0.36f, 0.65f, 0.28f, 0.10f, unif_dark);
    px(0.41f, 0.74f, 0.18f, 0.24f, unif_dark);
    px(0.44f, 0.75f, 0.12f, 0.06f, trim); // medalla/cuello

    // Cuello y rostro
    px(0.42f, 0.58f, 0.16f, 0.10f, skin_sh);
    px(0.32f, 0.28f, 0.36f, 0.36f, skin);
    px(0.30f, 0.40f, 0.05f, 0.12f, skin_sh); // oreja izq
    px(0.65f, 0.40f, 0.05f, 0.12f, skin_sh); // oreja der

    // Cabello lateral
    px(0.31f, 0.29f, 0.05f, 0.12f, hair);
    px(0.64f, 0.29f, 0.05f, 0.12f, hair);

    // Ojos y cejas
    px(0.37f, 0.38f, 0.09f, 0.04f, hair);
    px(0.54f, 0.38f, 0.09f, 0.04f, hair);
    px(0.39f, 0.43f, 0.06f, 0.05f, Color{24, 28, 32, 255});
    px(0.55f, 0.43f, 0.06f, 0.05f, Color{24, 28, 32, 255});
    if (p.glasses && size >= 24) {
        px(0.36f, 0.41f, 0.11f, 0.09f, Color{190, 210, 224, 150});
        px(0.53f, 0.41f, 0.11f, 0.09f, Color{190, 210, 224, 150});
        px(0.47f, 0.44f, 0.06f, 0.02f, trim);
    }

    // Boca y vello facial histórico
    px(0.45f, 0.56f, 0.10f, 0.03f, skin_sh);
    if (p.facial_hair == 1) {
        px(0.40f, 0.52f, 0.20f, 0.04f, hair);
    } else if (p.facial_hair == 2) {
        // Bigote káiser / mariscal
        px(0.36f, 0.51f, 0.28f, 0.05f, hair);
        px(0.34f, 0.48f, 0.05f, 0.04f, hair);
        px(0.61f, 0.48f, 0.05f, 0.04f, hair);
    } else if (p.facial_hair == 3) {
        px(0.38f, 0.52f, 0.24f, 0.05f, hair);
        px(0.42f, 0.58f, 0.16f, 0.08f, hair);
    } else if (p.facial_hair >= 4) {
        px(0.33f, 0.50f, 0.34f, 0.16f, hair);
    }

    // Cubrecabeza histórico específico de país y época
    switch (p.headgear) {
        case military::HeadgearStyle::Pickelhaube:
            px(0.47f, 0.04f, 0.06f, 0.11f, trim); // punta prusiana
            px(0.28f, 0.15f, 0.44f, 0.16f, Color{42, 46, 48, 255});
            px(0.26f, 0.28f, 0.48f, 0.05f, trim);
            break;
        case military::HeadgearStyle::Kepi:
            px(0.30f, 0.14f, 0.40f, 0.15f, uniform);
            px(0.30f, 0.22f, 0.40f, 0.04f, trim);
            px(0.25f, 0.28f, 0.50f, 0.04f, Color{24, 24, 28, 255});
            break;
        case military::HeadgearStyle::NavalCap:
            px(0.24f, 0.12f, 0.52f, 0.12f, Color{234, 236, 238, 255}); // plato blanco almirante
            px(0.28f, 0.23f, 0.44f, 0.06f, Color{24, 34, 54, 255});
            px(0.46f, 0.18f, 0.08f, 0.06f, trim);
            px(0.26f, 0.28f, 0.48f, 0.04f, Color{18, 22, 28, 255});
            break;
        case military::HeadgearStyle::Kalpak:
            px(0.28f, 0.10f, 0.44f, 0.20f, Color{56, 44, 34, 255}); // astracán / kalpak otomano
            px(0.32f, 0.12f, 0.36f, 0.05f, Color{78, 62, 48, 255});
            break;
        case military::HeadgearStyle::Keffiyeh:
            px(0.26f, 0.12f, 0.48f, 0.18f, Color{234, 228, 212, 255});
            px(0.28f, 0.18f, 0.44f, 0.05f, Color{168, 134, 62, 255}); // agal dorado
            px(0.24f, 0.28f, 0.09f, 0.38f, Color{226, 220, 202, 255}); // paños laterales
            px(0.67f, 0.28f, 0.09f, 0.38f, Color{226, 220, 202, 255});
            break;
        case military::HeadgearStyle::AviatorCap:
            px(0.28f, 0.14f, 0.44f, 0.16f, Color{84, 58, 40, 255}); // cuero aviador
            px(0.32f, 0.22f, 0.36f, 0.07f, Color{140, 184, 206, 255}); // gafas vuelo
            px(0.46f, 0.22f, 0.08f, 0.07f, Color{52, 40, 32, 255});
            break;
        case military::HeadgearStyle::Busby:
            px(0.26f, 0.05f, 0.48f, 0.25f, Color{38, 36, 40, 255}); // colbac húsar
            px(0.44f, 0.15f, 0.12f, 0.09f, Color{226, 222, 214, 255}); // insignia blanca
            break;
        case military::HeadgearStyle::Helmet:
            px(0.24f, 0.15f, 0.52f, 0.15f, Color{94, 102, 108, 255}); // casco de acero
            px(0.20f, 0.26f, 0.60f, 0.05f, Color{72, 80, 86, 255});
            break;
        case military::HeadgearStyle::PeakedCap:
        default:
            px(0.24f, 0.13f, 0.52f, 0.12f, uniform);
            px(0.28f, 0.24f, 0.44f, 0.05f, trim);
            px(0.46f, 0.18f, 0.08f, 0.05f, trim);
            px(0.26f, 0.28f, 0.48f, 0.04f, Color{20, 22, 26, 255});
            break;
    }

    hud::draw_rc(r, x, y, size, size, Color{border_r, border_g, border_b, 255});
}

void handle_generals_ui_wheel(GeneralsUiState& ui, int wheel_y) noexcept {
    if (wheel_y > 0) ui.scroll_row = std::max(0, ui.scroll_row - 1);
    else if (wheel_y < 0) ui.scroll_row += 1;
}

void handle_generals_ui_click(
    GeneralsUiState& ui,
    GeneralsUiContext& ctx,
    int lx,
    int ly) noexcept {
    if (ctx.mil == nullptr || ctx.world == nullptr) return;
    if (hit_box(lx, ly, kCloseX, kCloseY, 22, 18)) {
        if (ctx.close_requested != nullptr) *ctx.close_requested = true;
        return;
    }

    const auto roster = collect_nation_roster(ctx);
    ensure_valid_selection(ui, roster);
    if (roster.empty()) return;

    const int total_rows = static_cast<int>((roster.size() + 1U) / 2U);
    const int max_scroll = std::max(0, total_rows - kVisibleRows);
    ui.scroll_row = std::clamp(ui.scroll_row, 0, max_scroll);

    // Clic en tarjetas de la lista izquierda
    const int start_idx = ui.scroll_row * 2;
    for (int i = start_idx; i < static_cast<int>(roster.size()); ++i) {
        const int rel = i - start_idx;
        const int row = rel / 2;
        const int col = rel % 2;
        if (row >= kVisibleRows) break;
        const int cx = kRosterX + 8 + col * (kCardW + kCardGapX);
        const int cy = kRosterY + 8 + row * (kCardH + kCardGapY);
        if (hit_box(lx, ly, cx, cy, kCardW, kCardH)) {
            ui.selected_general_id = roster[static_cast<std::size_t>(i)].spec->id;
            ui.status_msg[0] = '\0';
            return;
        }
    }

    // Clic en los 5 espacios activos inferiores
    std::vector<SortedGeneralEntry> active_slots;
    for (const auto& e : roster) {
        if (e.state->status == military::GeneralStatus::Deployed ||
            e.state->status == military::GeneralStatus::Mobilizing ||
            e.state->status == military::GeneralStatus::Recovering) {
            active_slots.push_back(e);
        }
    }
    for (int s = 0; s < military::kMaxActiveGeneralsPerNation; ++s) {
        const int sx = kSlotsX + 8 + s * 95;
        const int sy = kSlotsY + 18;
        if (hit_box(lx, ly, sx, sy, 90, 38) && s < static_cast<int>(active_slots.size())) {
            ui.selected_general_id = active_slots[static_cast<std::size_t>(s)].spec->id;
            ui.status_msg[0] = '\0';
            return;
        }
    }

    // Acciones del inspector derecho
    const SortedGeneralEntry* sel = nullptr;
    for (const auto& e : roster) {
        if (e.spec->id == ui.selected_general_id) {
            sel = &e;
            break;
        }
    }
    if (sel == nullptr) return;

    const int btn_y = kInspY + kInspH - 42;
    const std::int32_t act_cnt = ctx.mil->active_general_count(ctx.player_nation_id);
    const std::int64_t now = (ctx.sim != nullptr) ? ctx.sim->current_time() : 0;

    if (sel->state->status == military::GeneralStatus::Ready) {
        if (hit_box(lx, ly, kInspX + 12, btn_y, kInspW - 24, 30)) {
            if (act_cnt >= military::kMaxActiveGeneralsPerNation) {
                set_gen_status(ui, "Ya tienes 5 generales activos; retira primero a uno.");
                return;
            }
            if (ctx.deploy_general_id_out != nullptr) *ctx.deploy_general_id_out = sel->spec->id;
            if (ctx.start_deploy_target_requested != nullptr) *ctx.start_deploy_target_requested = true;
            if (ctx.close_requested != nullptr) *ctx.close_requested = true;
            return;
        }
    } else if (sel->state->status == military::GeneralStatus::Deployed) {
        if (hit_box(lx, ly, kInspX + 12, btn_y, 148, 30)) {
            const auto* army = ctx.mil->find_army(sel->state->attached_army_id);
            if (army != nullptr) {
                float ax = 0.0f, ay = 0.0f;
                ctx.mil->army_world_position(*army, now, ax, ay);
                if (ctx.focus_army_id_out != nullptr) *ctx.focus_army_id_out = army->id;
                if (ctx.center_x_out != nullptr) *ctx.center_x_out = ax;
                if (ctx.center_y_out != nullptr) *ctx.center_y_out = ay;
                if (ctx.center_requested_out != nullptr) *ctx.center_requested_out = true;
                if (ctx.close_requested != nullptr) *ctx.close_requested = true;
            }
            return;
        }
        if (hit_box(lx, ly, kInspX + 168, btn_y, 164, 30)) {
            const auto err = ctx.mil->recall_general(ctx.player_nation_id, sel->spec->id);
            set_gen_status(ui, err.is_ok()
                                   ? "General retirado al cuartel general."
                                   : (err.message != nullptr ? err.message : "Error al retirar."));
            return;
        }
    } else if (sel->state->status == military::GeneralStatus::Mobilizing) {
        if (hit_box(lx, ly, kInspX + 12, btn_y, 148, 30)) {
            if (sel->state->deploy_province_id < ctx.world->provinces.size()) {
                const auto& pr = ctx.world->provinces[sel->state->deploy_province_id];
                if (ctx.center_x_out != nullptr) *ctx.center_x_out = pr.center_x;
                if (ctx.center_y_out != nullptr) *ctx.center_y_out = pr.center_y;
                if (ctx.center_requested_out != nullptr) *ctx.center_requested_out = true;
                if (ctx.close_requested != nullptr) *ctx.close_requested = true;
            }
            return;
        }
        if (hit_box(lx, ly, kInspX + 168, btn_y, 164, 30)) {
            const auto err = ctx.mil->recall_general(ctx.player_nation_id, sel->spec->id);
            set_gen_status(ui, err.is_ok()
                                   ? "Movilización cancelada."
                                   : (err.message != nullptr ? err.message : "Error al cancelar."));
            return;
        }
    }
}

void render_generals_ui(
    SDL_Renderer* renderer,
    GeneralsUiState& ui,
    GeneralsUiContext& ctx,
    int ox,
    int oy,
    int mouse_lx,
    int mouse_ly) noexcept {
    if (renderer == nullptr || ctx.mil == nullptr || ctx.world == nullptr) return;

    const int wx = ox + kWinX;
    const int wy = oy + kWinY;
    hud::draw_panel(renderer, wx, wy, kWinW, kWinH, true);
    hud::fill_rc(renderer, wx + 1, wy + 1, kWinW - 2, 28, hud::kBgDeep);
    hud::fill_rc(renderer, wx + 1, wy + 28, kWinW - 2, 1, hud::kBorder);

    const char* nname = (ctx.player_nation_id < ctx.world->nations.size())
                            ? ctx.world->nations[ctx.player_nation_id].name.c_str()
                            : "NACIÓN";
    const std::int32_t act_cnt = ctx.mil->active_general_count(ctx.player_nation_id);
    const std::int32_t rdy_cnt = ctx.mil->ready_general_count(ctx.player_nation_id);
    const std::int64_t now = (ctx.sim != nullptr) ? ctx.sim->current_time() : 0;

    if (ctx.player_nation_id < ctx.world->nations.size()) {
        draw_flag_1908(renderer, wx + 10, wy + 5, 28, 18, ctx.player_nation_id);
    }
    char title[128];
    std::snprintf(title, sizeof(title),
                  "ALTO MANDO HISTÓRICO — %s  |  ACTIVOS: %d / %d  |  LISTOS: %d",
                  nname, act_cnt, military::kMaxActiveGeneralsPerNation, rdy_cnt);
    hud::draw_text(renderer, wx + 46, wy + 11, title, hud::kBrass, kWinW - 96);
    hud::draw_button_box(renderer, ox + kCloseX, oy + kCloseY, 22, 18, "X", false, false, hud::kBad);

    const auto roster = collect_nation_roster(ctx);
    ensure_valid_selection(ui, roster);

    // Panel izquierdo: plantilla de generales de la nación
    hud::draw_panel(renderer, ox + kRosterX, oy + kRosterY, kRosterW, kRosterH, false);
    const int total_rows = static_cast<int>((roster.size() + 1U) / 2U);
    const int max_scroll = std::max(0, total_rows - kVisibleRows);
    ui.scroll_row = std::clamp(ui.scroll_row, 0, max_scroll);
    const int start_idx = ui.scroll_row * 2;

    for (int i = start_idx; i < static_cast<int>(roster.size()); ++i) {
        const int rel = i - start_idx;
        const int row = rel / 2;
        const int col = rel % 2;
        if (row >= kVisibleRows) break;

        const auto& entry = roster[static_cast<std::size_t>(i)];
        const bool is_sel = (entry.spec->id == ui.selected_general_id);
        const int lx = kRosterX + 8 + col * (kCardW + kCardGapX);
        const int ly = kRosterY + 8 + row * (kCardH + kCardGapY);
        const int cx = ox + lx;
        const int cy = oy + ly;
        const bool hov = hit_box(mouse_lx, mouse_ly, lx, ly, kCardW, kCardH);

        hud::fill_rc(renderer, cx, cy, kCardW, kCardH,
                     is_sel ? hud::kBgBtnActive : (hov ? hud::kBgBtnHover : hud::kBgSub));
        hud::draw_rc(renderer, cx, cy, kCardW, kCardH,
                     is_sel ? hud::kBrass : hud::kBorder);

        draw_general_portrait_pixel(
            renderer, cx + 6, cy + 8, 52, *entry.spec,
            is_sel ? hud::kBrass.r : hud::kBorderLight.r,
            is_sel ? hud::kBrass.g : hud::kBorderLight.g,
            is_sel ? hud::kBrass.b : hud::kBorderLight.b);

        // Estrellas de rango histórico
        for (int s = 0; s < static_cast<int>(entry.spec->rarity); ++s) {
            draw_star_glyph(renderer, cx + 10 + s * 9, cy + 68, hud::kBrass);
        }
        char lvl_b[16];
        std::snprintf(lvl_b, sizeof(lvl_b), "Nv.%d", entry.state->level);
        hud::draw_text(renderer, cx + 40, cy + 65, lvl_b, hud::kCream, 32);

        hud::draw_text(renderer, cx + 64, cy + 9, entry.spec->name, hud::kCream, 162);
        hud::draw_text(renderer, cx + 64, cy + 23,
                       military::general_specialty_es(entry.spec->specialty), hud::kCyan, 162);

        char st_line[64];
        if (entry.state->status == military::GeneralStatus::Locked) {
            std::snprintf(st_line, sizeof(st_line), "DESBLOQUEA DÍA %d", entry.spec->unlock_day);
        } else if (entry.state->status == military::GeneralStatus::Mobilizing ||
                   entry.state->status == military::GeneralStatus::Recovering) {
            char tbuf[24];
            format_hms_es(entry.state->ready_at_time - now, tbuf, sizeof(tbuf));
            std::snprintf(st_line, sizeof(st_line), "%s (%s)",
                          military::general_status_es(entry.state->status), tbuf);
        } else if (entry.state->status == military::GeneralStatus::Deployed) {
            const auto* army = ctx.mil->find_army(entry.state->attached_army_id);
            std::snprintf(st_line, sizeof(st_line), "EN %s",
                          (army != nullptr && !army->name.empty()) ? army->name.c_str() : "EL FRENTE");
        } else {
            std::snprintf(st_line, sizeof(st_line), "LISTO PARA DESPLEGAR");
        }
        hud::draw_text(renderer, cx + 64, cy + 40, st_line, status_color(entry.state->status), 162);

        // Micro resumen del primer bono
        const auto& sk0 = entry.spec->skills[0];
        const std::int32_t v0 = military::evaluate_general_skill_value(sk0, entry.state->level);
        char b0[64];
        std::snprintf(b0, sizeof(b0), "+%d%% %s", v0, sk0.name_es);
        hud::draw_text(renderer, cx + 64, cy + 56, b0, hud::kMuted, 162);
    }

    // Barra inferior de 5 espacios activos
    hud::draw_panel(renderer, ox + kSlotsX, oy + kSlotsY, kSlotsW, kSlotsH, false);
    hud::draw_text(renderer, ox + kSlotsX + 8, oy + kSlotsY + 5,
                   "CUERPO ACTIVO EN CAMPAÑA (MÁX. 5 SIMULTÁNEOS):", hud::kBrass, 460);

    std::vector<SortedGeneralEntry> active_slots;
    for (const auto& e : roster) {
        if (e.state->status == military::GeneralStatus::Deployed ||
            e.state->status == military::GeneralStatus::Mobilizing ||
            e.state->status == military::GeneralStatus::Recovering) {
            active_slots.push_back(e);
        }
    }
    for (int s = 0; s < military::kMaxActiveGeneralsPerNation; ++s) {
        const int sx = ox + kSlotsX + 8 + s * 95;
        const int sy = oy + kSlotsY + 18;
        hud::fill_rc(renderer, sx, sy, 90, 38, hud::kBgDeep);
        if (s < static_cast<int>(active_slots.size())) {
            const auto& e = active_slots[static_cast<std::size_t>(s)];
            const bool is_sel = (e.spec->id == ui.selected_general_id);
            hud::draw_rc(renderer, sx, sy, 90, 38, is_sel ? hud::kBrass : status_color(e.state->status));
            draw_general_portrait_pixel(renderer, sx + 3, sy + 4, 30, *e.spec);
            hud::draw_text(renderer, sx + 36, sy + 6, e.spec->name, hud::kCream, 51);
            char sb[16];
            if (e.state->status == military::GeneralStatus::Deployed) {
                std::snprintf(sb, sizeof(sb), "Nv.%d", e.state->level);
            } else {
                format_hms_es(e.state->ready_at_time - now, sb, sizeof(sb));
            }
            hud::draw_text(renderer, sx + 36, sy + 20, sb, status_color(e.state->status), 51);
        } else {
            hud::draw_rc(renderer, sx, sy, 90, 38, hud::kBorder);
            hud::draw_text(renderer, sx + 22, sy + 15, "VACÍO", hud::kMuted, 54);
        }
    }

    // Inspector derecho del general seleccionado
    hud::draw_panel(renderer, ox + kInspX, oy + kInspY, kInspW, kInspH, true);
    const SortedGeneralEntry* sel = nullptr;
    for (const auto& e : roster) {
        if (e.spec->id == ui.selected_general_id) {
            sel = &e;
            break;
        }
    }
    if (sel != nullptr) {
        const int ix = ox + kInspX;
        const int iy = oy + kInspY;

        draw_general_portrait_pixel(renderer, ix + 14, iy + 14, 72, *sel->spec,
                                    hud::kBrass.r, hud::kBrass.g, hud::kBrass.b);
        hud::draw_text(renderer, ix + 96, iy + 16, sel->spec->name, hud::kBrass, kInspW - 108);
        hud::draw_text(renderer, ix + 96, iy + 32, sel->spec->title_es, hud::kCream, kInspW - 108);
        char sp_line[64];
        std::snprintf(sp_line, sizeof(sp_line), "%s | Día %d | %s",
                      military::general_specialty_es(sel->spec->specialty),
                      sel->spec->unlock_day,
                      military::general_status_es(sel->state->status));
        hud::draw_text(renderer, ix + 96, iy + 48, sp_line, status_color(sel->state->status), kInspW - 108);

        // Barra de nivel y experiencia
        const std::int32_t next_xp = military::general_xp_threshold_for_next_level(sel->state->level);
        char xp_b[64];
        if (next_xp > 0) {
            std::snprintf(xp_b, sizeof(xp_b), "NIVEL %d/%d (%d/%d XP) | Batallas: %d (%d vic.)",
                          sel->state->level, military::kMaxGeneralLevel,
                          sel->state->xp, next_xp,
                          sel->state->battles_fought, sel->state->battles_won);
        } else {
            std::snprintf(xp_b, sizeof(xp_b), "NIVEL MÁXIMO (5/5) | Batallas: %d (%d vic.)",
                          sel->state->battles_fought, sel->state->battles_won);
        }
        hud::draw_text(renderer, ix + 14, iy + 96, xp_b, hud::kCyan, kInspW - 28);
        hud::fill_rc(renderer, ix + 14, iy + 111, kInspW - 28, 7, hud::kBgDeep);
        hud::draw_rc(renderer, ix + 14, iy + 111, kInspW - 28, 7, hud::kBorder);
        const int fill_w = (next_xp > 0)
            ? std::clamp((sel->state->xp * (kInspW - 30)) / std::max<std::int32_t>(1, next_xp), 0, kInspW - 30)
            : (kInspW - 30);
        if (fill_w > 0) {
            hud::fill_rc(renderer, ix + 15, iy + 112, fill_w, 5, hud::kBrass);
        }

        // Biografía breve
        hud::draw_text(renderer, ix + 14, iy + 126, sel->spec->bio_es, hud::kMuted, kInspW - 28);
        hud::fill_rc(renderer, ix + 14, iy + 146, kInspW - 28, 1, hud::kBorder);
        hud::draw_text(renderer, ix + 14, iy + 154, "DOCTRINAS Y HABILIDADES DE MANDO:", hud::kBrass, kInspW - 28);

        // 3 tarjetas de habilidades con progresión Lv 1..5
        int sy = iy + 172;
        for (int k = 0; k < 3; ++k) {
            const auto& sk = sel->spec->skills[static_cast<std::size_t>(k)];
            const std::int32_t cur_v = military::evaluate_general_skill_value(sk, sel->state->level);
            const std::int32_t max_v = military::evaluate_general_skill_value(sk, military::kMaxGeneralLevel);
            hud::fill_rc(renderer, ix + 14, sy, kInspW - 28, 56, hud::kBgSub);
            hud::draw_rc(renderer, ix + 14, sy, kInspW - 28, 56, hud::kBorder);

            hud::draw_text(renderer, ix + 22, sy + 8, sk.name_es, hud::kCream, 200);
            char val_b[48];
            if (sel->state->level < military::kMaxGeneralLevel) {
                const std::int32_t nxt_v = military::evaluate_general_skill_value(sk, sel->state->level + 1);
                std::snprintf(val_b, sizeof(val_b), "+%d%% (-> +%d%%)", cur_v, nxt_v);
            } else {
                std::snprintf(val_b, sizeof(val_b), "+%d%% (MÁX)", cur_v);
            }
            hud::draw_text(renderer, ix + 206, sy + 8, val_b, hud::kGood, 114);
            hud::draw_text(renderer, ix + 22, sy + 24, sk.desc_es, hud::kMuted, kInspW - 44);

            hud::fill_rc(renderer, ix + 22, sy + 42, kInspW - 44, 6, hud::kBgDeep);
            const int sw = std::clamp((cur_v * (kInspW - 44)) / std::max<std::int32_t>(1, max_v), 2, kInspW - 44);
            hud::fill_rc(renderer, ix + 22, sy + 42, sw, 6, hud::kCyan);
            sy += 62;
        }

        // Info de requisitos y botón de acción
        if (sel->spec->specialty == military::GeneralSpecialty::Naval) {
            hud::draw_text(renderer, ix + 14, iy + kInspH - 64,
                           "Req.: Provincia costera (>=65% moral) con flota libre.", hud::kMuted, kInspW - 28);
        } else {
            hud::draw_text(renderer, ix + 14, iy + kInspH - 64,
                           "Req.: Provincia propia con moral >=65% (movil.: 2h).", hud::kMuted, kInspW - 28);
        }

        const int btn_y = iy + kInspH - 42;
        if (sel->state->status == military::GeneralStatus::Ready) {
            const bool can_slot = (act_cnt < military::kMaxActiveGeneralsPerNation);
            hud::draw_button_box(renderer, ix + 12, btn_y, kInspW - 24, 30,
                                 can_slot ? "DESPLEGAR EN MAPA..." : "LÍMITE 5/5 ALCANZADO",
                                 can_slot, false, can_slot ? hud::kGood : hud::kMuted);
        } else if (sel->state->status == military::GeneralStatus::Deployed) {
            hud::draw_button_box(renderer, ix + 12, btn_y, 148, 30, "CENTRAR EN MAPA", false, false, hud::kCyan);
            hud::draw_button_box(renderer, ix + 168, btn_y, 164, 30, "RETIRAR AL CUARTEL", false, false, hud::kWarn);
        } else if (sel->state->status == military::GeneralStatus::Mobilizing) {
            hud::draw_button_box(renderer, ix + 12, btn_y, 148, 30, "VER DESTINO", false, false, hud::kCyan);
            hud::draw_button_box(renderer, ix + 168, btn_y, 164, 30, "CANCELAR MOVIL.", false, false, hud::kBad);
        } else if (sel->state->status == military::GeneralStatus::Recovering) {
            char rec_b[64];
            char tbuf[24];
            format_hms_es(sel->state->ready_at_time - now, tbuf, sizeof(tbuf));
            std::snprintf(rec_b, sizeof(rec_b), "RECUPERANDO (%s)", tbuf);
            hud::draw_button_box(renderer, ix + 12, btn_y, kInspW - 24, 30, rec_b, false, false, hud::kBad);
        } else {
            char lck_b[64];
            std::snprintf(lck_b, sizeof(lck_b), "SE DESBLOQUEA EN EL DÍA %d", sel->spec->unlock_day);
            hud::draw_button_box(renderer, ix + 12, btn_y, kInspW - 24, 30, lck_b, false, false, hud::kMuted);
        }
    }

    // Barra inferior de estado
    hud::fill_rc(renderer, wx + 1, wy + kWinH - 24, kWinW - 2, 23, hud::kBgDeep);
    hud::fill_rc(renderer, wx + 1, wy + kWinH - 25, kWinW - 2, 1, hud::kBorder);
    hud::draw_text(renderer, wx + 14, wy + kWinH - 16,
                   ui.status_msg[0] ? ui.status_msg
                                    : "Desbloqueo por día de campaña (sin compras). Máx. 1 general por ejército; gana XP combatiendo.",
                   ui.status_msg[0] ? hud::kBrass : hud::kMuted, kWinW - 28);
}

} // namespace engine::runtime
