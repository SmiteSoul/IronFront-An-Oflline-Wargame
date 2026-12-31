#include "engine/runtime/economy_ui.hpp"

#include <SDL.h>

#include <algorithm>
#include <cstdio>

#include "engine/runtime/flags_1908.hpp"
#include "engine/runtime/hud_theme.hpp"
#include "engine/runtime/tooltip_system.hpp"

namespace engine::runtime {

namespace {

using namespace engine::runtime::hud;

constexpr int kWinX = 96;
constexpr int kWinY = 54;
constexpr int kWinW = 768;
constexpr int kWinH = 420;

struct Rect { int x, y, w, h; };
bool in_r(int px, int py, Rect r) noexcept {
    return px >= r.x && px < r.x + r.w && py >= r.y && py < r.y + r.h;
}

constexpr Rect kBtnClose    {kWinX + kWinW - 28, kWinY + 8, 20, 18};
constexpr Rect kBtnTabInd   {kWinX + 14,  kWinY + 38, 112, 20};
constexpr Rect kBtnTabRes   {kWinX + 130, kWinY + 38, 112, 20};
constexpr Rect kBtnTabFisc  {kWinX + 246, kWinY + 38, 112, 20};
constexpr Rect kBtnTabHist  {kWinX + 362, kWinY + 38, 122, 20};
constexpr Rect kBtnGoMarket {kWinX + kWinW - 154, kWinY + 38, 140, 20};

constexpr Rect kBtnIcAuto     {kWinX + 114, kWinY + 332, 96, 22};
constexpr Rect kBtnIcPrioCg   {kWinX + 218, kWinY + 332, 134, 22};
constexpr Rect kBtnIcPrioRein {kWinX + 360, kWinY + 332, 146, 22};

constexpr Rect kBtnHistPrev {kWinX + kWinW - 96, kWinY + kWinH - 28, 38, 18};
constexpr Rect kBtnHistNext {kWinX + kWinW - 52, kWinY + kWinH - 28, 38, 18};
constexpr Rect kBtnHistSubTx   {kWinX + 16,  kWinY + 62, 168, 18};
constexpr Rect kBtnHistSubAi   {kWinX + 190, kWinY + 62, 184, 18};
constexpr Rect kBtnHistSubTrade{kWinX + 380, kWinY + 62, 184, 18};

Color reserve_status_color(engine::economy::ReserveStatus st) noexcept {
    switch (st) {
        case engine::economy::ReserveStatus::Critical: return kBad;
        case engine::economy::ReserveStatus::Low:      return kWarn;
        case engine::economy::ReserveStatus::Optimal:  return kGood;
        case engine::economy::ReserveStatus::Excess:   return kBrass;
        default:                                       return kMuted;
    }
}

Color crisis_stage_color(engine::economy::CrisisStage st) noexcept {
    if (st >= engine::economy::CrisisStage::ReviewHighUpkeepBuildings) return kBad;
    if (st >= engine::economy::CrisisStage::HaltNonEssential) return kWarn;
    if (st == engine::economy::CrisisStage::Caution) return kBrass;
    return kGood;
}

void draw_slider_row(
    SDL_Renderer* r,
    int x,
    int y,
    int ox,
    int oy,
    int w,
    engine::economy::ResourceId res,
    const engine::economy::ResourceLedger& st,
    std::int64_t crit_res,
    std::int64_t des_res,
    std::int64_t max_res,
    engine::economy::ReserveStatus status,
    bool has_slider,
    int slider_pct,
    bool focused,
    int mouse_lx,
    int mouse_ly) noexcept {
    const int h = 28;
    const int mlx = mouse_lx + ox;
    const int mly = mouse_ly + oy;
    fill_rc(r, x, y, w, h, focused ? Color{34, 48, 54, 255} : kBgSub);
    draw_rc(r, x, y, w, h, focused ? kBrass : kBorder);

    draw_resource_icon(r, x + 8, y + 9, res);
    draw_text(r, x + 24, y + 10, engine::economy::resource_name_es(res), kCream, 66);

    char num[40];
    std::snprintf(num, sizeof(num), "%lld", static_cast<long long>(st.stock));
    const Color stock_c = reserve_status_color(status);
    draw_text(r, x + 94, y + 10, num, stock_c, 64);

    const std::int64_t net = st.net_variation;
    std::snprintf(num, sizeof(num), "%+lld/d", static_cast<long long>(net));
    const Color net_c = (net > 0) ? kGood : ((net < 0) ? kBad : kMuted);
    draw_text(r, x + 162, y + 10, num, net_c, 72);

    char prod_s[24];
    std::snprintf(prod_s, sizeof(prod_s), "+%lld", static_cast<long long>(st.production));
    draw_text(r, x + 238, y + 10, prod_s, kGood, 56);

    char cons_s[24];
    std::snprintf(cons_s, sizeof(cons_s), "-%lld", static_cast<long long>(st.consumption));
    draw_text(r, x + 298, y + 10, cons_s, kMuted, 56);

    char days_s[32];
    if (st.net_variation < 0 && st.stock > 0) {
        std::snprintf(days_s, sizeof(days_s), "%lld d", static_cast<long long>(st.stock / (-st.net_variation)));
        draw_text(r, x + 362, y + 10, days_s, kWarn, 62);
    } else if (st.stock <= 0 && st.net_variation < 0) {
        draw_text(r, x + 362, y + 10, "0 d!", kBad, 62);
    } else {
        draw_text(r, x + 362, y + 10, "Estable", kMuted, 62);
    }
    (void)crit_res;
    (void)des_res;
    (void)max_res;

    draw_text(r, x + 436, y + 10, engine::economy::reserve_status_es(status), stock_c, 64);

    if (has_slider) {
        const int sx = x + 508;
        const int sw = 128;
        const Rect b_min{sx, y + 5, 22, 18};
        const Rect b_pls{sx + sw + 28, y + 5, 22, 18};
        draw_button_box(r, b_min.x, b_min.y, b_min.w, b_min.h, "-", false, in_r(mlx, mly, b_min), kCream);
        draw_bar(r, sx + 26, y + 10, sw - 2, 8, slider_pct, kBrass);
        draw_button_box(r, b_pls.x, b_pls.y, b_pls.w, b_pls.h, "+", false, in_r(mlx, mly, b_pls), kCream);
        char pct_s[16];
        std::snprintf(pct_s, sizeof(pct_s), "%d%%", slider_pct);
        draw_text(r, sx + sw + 54, y + 10, pct_s, kBrass, 42);
    } else {
        char extra[48];
        if (st.net_variation < 0 && st.stock > 0) {
            const std::int64_t days = st.stock / (-st.net_variation);
            std::snprintf(extra, sizeof(extra), "AGOTA EN %lld d", static_cast<long long>(days));
            draw_text(r, x + 512, y + 10, extra, kWarn, 200);
        } else if (st.stock <= 0 && st.net_variation < 0) {
            draw_text(r, x + 512, y + 10, "ESCASEZ ACTIVA", kBad, 200);
        } else if (status == engine::economy::ReserveStatus::Excess) {
            draw_text(r, x + 512, y + 10, "EXCEDENTE", kBrass, 200);
        } else {
            draw_text(r, x + 512, y + 10, "ESTABLE", kGood, 200);
        }
    }

    if (st.last_deficit > 0 || st.consecutive_shortages > 0U) {
        fill_rc(r, x + w - 11, y + 11, 6, 6, kBad);
    }
}

} // namespace

void handle_economy_ui_click(
    EconomyUiState& ui,
    EconomyUiContext& ctx,
    int lx,
    int ly) noexcept {
    if (ctx.econ == nullptr) return;
    const std::uint8_t nid = ctx.player_nation_id;
    const auto* ne = ctx.econ->nation_economy(nid);
    if (ne == nullptr) return;

    if (in_r(lx, ly, kBtnClose)) {
        if (ctx.close_requested != nullptr) *ctx.close_requested = true;
        return;
    }
    if (in_r(lx, ly, kBtnTabInd))  { ui.tab = EconomyUiTab::Industry; return; }
    if (in_r(lx, ly, kBtnTabRes))  { ui.tab = EconomyUiTab::Resources; return; }
    if (in_r(lx, ly, kBtnTabFisc)) { ui.tab = EconomyUiTab::Fiscal; return; }
    if (in_r(lx, ly, kBtnTabHist)) { ui.tab = EconomyUiTab::History; ui.history_page = 0; return; }
    if (in_r(lx, ly, kBtnGoMarket)) {
        if (ctx.open_market_requested != nullptr) *ctx.open_market_requested = true;
        return;
    }

    if (ui.tab == EconomyUiTab::Industry) {
        if (in_r(lx, ly, kBtnIcAuto)) {
            (void)ctx.econ->set_ic_auto_manage(nid, !ne->ic_sliders.auto_manage);
            return;
        }
        if (in_r(lx, ly, kBtnIcPrioCg)) {
            (void)ctx.econ->set_ic_priorities(
                nid, !ne->ic_sliders.prioritize_consumer_goods, ne->ic_sliders.prioritize_reinforcements);
            return;
        }
        if (in_r(lx, ly, kBtnIcPrioRein)) {
            (void)ctx.econ->set_ic_priorities(
                nid, ne->ic_sliders.prioritize_consumer_goods, !ne->ic_sliders.prioritize_reinforcements);
            return;
        }

        const int rx = kWinX + 14;
        for (std::size_t c = 0; c < engine::economy::kIcCategoryCount; ++c) {
            const int ry = kWinY + 132 + static_cast<int>(c) * 38;
            const auto cat = static_cast<engine::economy::IcCategory>(c);
            const Rect b_lock{rx + 6, ry + 7, 26, 20};
            const Rect b_min {rx + 188, ry + 7, 24, 20};
            const Rect bar   {rx + 216, ry + 9, 176, 16};
            const Rect b_pls {rx + 396, ry + 7, 24, 20};
            if (in_r(lx, ly, b_lock)) {
                (void)ctx.econ->set_ic_slider_locked(nid, cat, !ne->ic_sliders.locked[c]);
                return;
            }
            if (in_r(lx, ly, b_min)) {
                (void)ctx.econ->set_ic_slider(nid, cat, ne->ic_sliders.share_pct[c] - 5);
                return;
            }
            if (in_r(lx, ly, b_pls)) {
                (void)ctx.econ->set_ic_slider(nid, cat, ne->ic_sliders.share_pct[c] + 5);
                return;
            }
            if (in_r(lx, ly, bar)) {
                const int pct = std::clamp(((lx - bar.x) * 100 + bar.w / 2) / bar.w, 0, 100);
                (void)ctx.econ->set_ic_slider(nid, cat, pct);
                return;
            }
        }
    } else if (ui.tab == EconomyUiTab::Resources) {
        const auto& sl = ne->sliders;
        struct RowSpec { engine::economy::ResourceId res; int y; int kind; };
        const RowSpec rows[] = {
            {engine::economy::ResourceId::Grain, kWinY + 102, 1},
            {engine::economy::ResourceId::Fish,  kWinY + 132, 2},
            {engine::economy::ResourceId::Iron,  kWinY + 180, 0},
            {engine::economy::ResourceId::Wood,  kWinY + 210, 0},
            {engine::economy::ResourceId::Coal,  kWinY + 258, 3},
            {engine::economy::ResourceId::Oil,   kWinY + 288, 4},
            {engine::economy::ResourceId::Gas,   kWinY + 318, 5},
            {engine::economy::ResourceId::Money, kWinY + 366, 0},
        };
        const int rx = kWinX + 14;
        const int rw = kWinW - 28;
        const int sx = rx + 508;
        const int sw = 128;
        for (const auto& row : rows) {
            if (ly < row.y || ly >= row.y + 28 || lx < rx || lx >= rx + rw) continue;
            ui.focused_resource = row.res;
            if (row.kind == 0) return;
            const bool is_min = in_r(lx, ly, Rect{sx, row.y + 5, 22, 18});
            const bool is_pls = in_r(lx, ly, Rect{sx + sw + 28, row.y + 5, 22, 18});
            if (!is_min && !is_pls) return;
            const int delta = is_pls ? 5 : -5;
            if (row.kind == 1) {
                (void)ctx.econ->set_food_consumption_slider(nid, sl.grain_share_pct + delta);
            } else if (row.kind == 2) {
                (void)ctx.econ->set_food_consumption_slider(nid, sl.grain_share_pct - delta);
            } else if (row.kind == 3) {
                (void)ctx.econ->set_energy_consumption_sliders(nid, sl.coal_share_pct + delta, sl.oil_share_pct);
            } else if (row.kind == 4) {
                (void)ctx.econ->set_energy_consumption_sliders(nid, sl.coal_share_pct, sl.oil_share_pct + delta);
            } else if (row.kind == 5) {
                (void)ctx.econ->set_energy_consumption_sliders(nid, sl.coal_share_pct - delta, sl.oil_share_pct);
            }
            return;
        }
    } else if (ui.tab == EconomyUiTab::Fiscal) {
        const auto& sl = ne->sliders;
        const Rect tax_m{kWinX + 310, kWinY + 106, 30, 22};
        const Rect tax_p{kWinX + 540, kWinY + 106, 30, 22};
        const Rect rat_m{kWinX + 310, kWinY + 148, 30, 22};
        const Rect rat_p{kWinX + 540, kWinY + 148, 30, 22};
        if (in_r(lx, ly, tax_m)) (void)ctx.econ->set_tax_rate_pct(nid, sl.tax_rate_pct - 5);
        else if (in_r(lx, ly, tax_p)) (void)ctx.econ->set_tax_rate_pct(nid, sl.tax_rate_pct + 5);
        else if (in_r(lx, ly, rat_m)) (void)ctx.econ->set_rationing_pct(nid, sl.rationing_pct - 5);
        else if (in_r(lx, ly, rat_p)) (void)ctx.econ->set_rationing_pct(nid, sl.rationing_pct + 5);
    } else if (ui.tab == EconomyUiTab::History) {
        if (in_r(lx, ly, kBtnHistSubTx))    { ui.history_subtab = 0; ui.history_page = 0; return; }
        if (in_r(lx, ly, kBtnHistSubAi))    { ui.history_subtab = 1; ui.history_page = 0; return; }
        if (in_r(lx, ly, kBtnHistSubTrade)) { ui.history_subtab = 2; ui.history_page = 0; return; }
        if (in_r(lx, ly, kBtnHistPrev) && ui.history_page > 0) --ui.history_page;
        else if (in_r(lx, ly, kBtnHistNext)) ++ui.history_page;
    }
}

void handle_economy_ui_wheel(EconomyUiState& ui, int wheel_y) noexcept {
    if (ui.tab != EconomyUiTab::History) return;
    if (wheel_y > 0 && ui.history_page > 0) --ui.history_page;
    else if (wheel_y < 0) ++ui.history_page;
}

void render_economy_ui(
    SDL_Renderer* r,
    const EconomyUiState& ui,
    const EconomyUiContext& ctx,
    int ox,
    int oy,
    int mouse_lx,
    int mouse_ly) noexcept {
    if (r == nullptr || ctx.econ == nullptr || ctx.world == nullptr) return;
    const std::uint8_t nid = ctx.player_nation_id;
    const auto* ne = ctx.econ->nation_economy(nid);
    if (ne == nullptr) return;

    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    fill_rc(r, ox, oy + kTopBarH, kLogicalW, kLogicalH - kTopBarH, Color{8, 12, 16, 175});
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);

    const int x = ox + kWinX;
    const int y = oy + kWinY;
    draw_panel(r, x, y, kWinW, kWinH, true);

    // Cabecera
    fill_rc(r, x + 2, y + 2, kWinW - 4, 30, kBgDeep);
    set_col(r, kBorder);
    SDL_RenderDrawLine(r, x + 2, y + 32, x + kWinW - 2, y + 32);
    draw_flag_1908(r, x + 12, y + 9, 24, 16, nid);
    const char* nat_name = (nid < ctx.world->nations.size()) ? ctx.world->nations[nid].name.c_str() : "Nación";
    char title[96];
    std::snprintf(title, sizeof(title), "ECONOMÍA NACIONAL — %s", nat_name);
    draw_text(r, x + 44, y + 13, title, kBrass, 560);

    draw_button_box(r, ox + kBtnClose.x, oy + kBtnClose.y, kBtnClose.w, kBtnClose.h, "", false,
                    in_r(mouse_lx, mouse_ly, kBtnClose), kCream);
    draw_action_icon(r, ox + kBtnClose.x + 5, oy + kBtnClose.y + 4, ActionIcon::Close, kCream);

    // Pestañas internas
    draw_button_box(r, ox + kBtnTabInd.x, oy + kBtnTabInd.y, kBtnTabInd.w, kBtnTabInd.h, "INDUSTRIA",
                    ui.tab == EconomyUiTab::Industry, in_r(mouse_lx, mouse_ly, kBtnTabInd), kCream);
    draw_button_box(r, ox + kBtnTabRes.x, oy + kBtnTabRes.y, kBtnTabRes.w, kBtnTabRes.h, "RECURSOS",
                    ui.tab == EconomyUiTab::Resources, in_r(mouse_lx, mouse_ly, kBtnTabRes), kCream);
    draw_button_box(r, ox + kBtnTabFisc.x, oy + kBtnTabFisc.y, kBtnTabFisc.w, kBtnTabFisc.h, "FISCALIDAD",
                    ui.tab == EconomyUiTab::Fiscal, in_r(mouse_lx, mouse_ly, kBtnTabFisc), kCream);
    draw_button_box(r, ox + kBtnTabHist.x, oy + kBtnTabHist.y, kBtnTabHist.w, kBtnTabHist.h, "MOVIMIENTOS",
                    ui.tab == EconomyUiTab::History, in_r(mouse_lx, mouse_ly, kBtnTabHist), kCream);
    draw_button_box(r, ox + kBtnGoMarket.x, oy + kBtnGoMarket.y, kBtnGoMarket.w, kBtnGoMarket.h, "IR A COMERCIO",
                    false, in_r(mouse_lx, mouse_ly, kBtnGoMarket), kBrass);

    if (ui.tab == EconomyUiTab::Industry) {
        const auto& ic = ne->ic;
        const auto& is = ne->ic_sliders;
        const auto& cr = ne->crisis;
        const int rx = x + 14;
        const int rw = kWinW - 28;

        // Tarjeta de resumen de Capacidad Industrial
        fill_rc(r, rx, y + 66, rw, 46, kBgSub);
        draw_rc(r, rx, y + 66, rw, 46, kBorder);

        char l1[160];
        if (ic.raw_material_throttle_pct < 100) {
            std::snprintf(l1, sizeof(l1),
                          "CI Base: %d   |   CI Efectiva: %d   |   Fábricas: %d   |   Cuello: %s (%d%%)",
                          ic.base_ic, ic.effective_ic, ic.factory_levels,
                          engine::economy::resource_name_es(ic.limiting_resource),
                          ic.raw_material_throttle_pct);
        } else {
            std::snprintf(l1, sizeof(l1),
                          "CI Base: %d   |   CI Efectiva: %d   |   Fábricas: %d   |   Mat. primas: 100%%",
                          ic.base_ic, ic.effective_ic, ic.factory_levels);
        }
        draw_text(r, rx + 10, y + 75, l1, (ic.raw_material_throttle_pct < 100) ? kWarn : kCream, rw - 20);

        char l2[160];
        std::snprintf(l2, sizeof(l2),
                      "Disenso: %d%% (%+d/d)   |   Suministros: %lld (+%lld/-%lld)   |   Crisis: %s",
                      ic.dissent_pct, ic.dissent_delta_day,
                      static_cast<long long>(ic.supplies_stock),
                      static_cast<long long>(ic.supplies_produced),
                      static_cast<long long>(ic.supplies_consumed),
                      engine::economy::crisis_stage_es(cr.stage));
        draw_text(r, rx + 10, y + 95, l2, crisis_stage_color(cr.stage), rw - 20);
        if (ctx.tooltips != nullptr && mouse_lx >= kWinX + 14 && mouse_lx < kWinX + kWinW - 14 &&
            mouse_ly >= kWinY + 66 && mouse_ly < kWinY + 112) {
            ctx.tooltips->set_hover(rx + 260, y + 114, build_ic_card(ctx.tooltips->context(), nid));
        }

        // Cabecera de sliders
        draw_text(r, rx + 8,   y + 118, "FIJ", kMuted, 30);
        draw_text(r, rx + 40,  y + 118, "CATEGORÍA (CI)", kMuted, 140);
        draw_text(r, rx + 218, y + 118, "ASIGNACIÓN (CLIC EN BARRA)", kMuted, 180);
        draw_text(r, rx + 428, y + 118, "PCT", kMuted, 40);
        draw_text(r, rx + 474, y + 118, "ASIG/NEC", kMuted, 80);
        draw_text(r, rx + 562, y + 118, "EFECTO REAL", kMuted, 160);

        int pct_sum = 0;
        for (std::size_t c = 0; c < engine::economy::kIcCategoryCount; ++c) {
            const int ry = y + 132 + static_cast<int>(c) * 38;
            const auto cat = static_cast<engine::economy::IcCategory>(c);
            const bool locked = is.locked[c];
            const int share = is.share_pct[c];
            pct_sum += share;

            fill_rc(r, rx, ry, rw, 34, kBgSub);
            draw_rc(r, rx, ry, rw, 34, (ic.deficit_ic[c] > 0) ? kBad : kBorder);

            const Rect b_lock{kWinX + 20, kWinY + 139 + static_cast<int>(c) * 38, 26, 20};
            draw_button_box(r, rx + 6, ry + 7, 26, 20, locked ? "L" : ".", locked,
                            in_r(mouse_lx, mouse_ly, b_lock), locked ? kBrass : kMuted);

            draw_text(r, rx + 38, ry + 13, engine::economy::ic_category_name_es(cat), kCream, 146);

            const Rect b_min{kWinX + 202, kWinY + 139 + static_cast<int>(c) * 38, 24, 20};
            const Rect b_pls{kWinX + 410, kWinY + 139 + static_cast<int>(c) * 38, 24, 20};
            draw_button_box(r, rx + 188, ry + 7, 24, 20, "-", false, in_r(mouse_lx, mouse_ly, b_min), kCream);
            const Color bar_col = (ic.deficit_ic[c] > 0) ? kWarn : (locked ? kMuted : kBrass);
            draw_bar(r, rx + 216, ry + 12, 176, 10, share, bar_col);
            draw_button_box(r, rx + 396, ry + 7, 24, 20, "+", false, in_r(mouse_lx, mouse_ly, b_pls), kCream);

            char pct_s[16];
            std::snprintf(pct_s, sizeof(pct_s), "%d%%", share);
            draw_text(r, rx + 428, ry + 13, pct_s, kBrass, 42);

            char ratio_s[32];
            if (ic.deficit_ic[c] > 0) {
                std::snprintf(ratio_s, sizeof(ratio_s), "%d/%d (-%d)",
                              ic.allocated_ic[c], ic.needed_ic[c], ic.deficit_ic[c]);
            } else {
                std::snprintf(ratio_s, sizeof(ratio_s), "%d/%d", ic.allocated_ic[c], ic.needed_ic[c]);
            }
            draw_text(r, rx + 474, ry + 13, ratio_s, (ic.deficit_ic[c] > 0) ? kBad : kGood, 86);

            char fx_s[64];
            switch (cat) {
                case engine::economy::IcCategory::ConsumerGoods:
                    std::snprintf(fx_s, sizeof(fx_s), "+%lld $/d", static_cast<long long>(ic.consumer_goods_revenue));
                    break;
                case engine::economy::IcCategory::Production:
                    std::snprintf(fx_s, sizeof(fx_s), "Vel. %d%% (%d colas)",
                                  ic.production_speed_pct, ic.active_construction_count + ic.active_unit_order_count);
                    break;
                case engine::economy::IcCategory::Supplies:
                    std::snprintf(fx_s, sizeof(fx_s), "Efic. %d%% (+%lld/d)",
                                  ic.supply_efficiency_pct, static_cast<long long>(ic.supplies_produced));
                    break;
                case engine::economy::IcCategory::Reinforcements:
                    std::snprintf(fx_s, sizeof(fx_s), "Tasa %d%% (HP -%d)",
                                  ic.reinforcement_rate_pct, ic.damaged_army_hp_missing);
                    break;
                case engine::economy::IcCategory::Upgrades:
                    std::snprintf(fx_s, sizeof(fx_s), "Prog. %d%% (%d unid.)",
                                  ic.upgrade_progress_pct, ic.upgrade_backlog_units);
                    break;
                default:
                    fx_s[0] = '\0';
                    break;
            }
            draw_text(r, rx + 562, ry + 13, fx_s, kMuted, 170);

            if (ctx.tooltips != nullptr && mouse_lx >= kWinX + 14 && mouse_lx < kWinX + kWinW - 14 &&
                mouse_ly >= kWinY + 132 + static_cast<int>(c) * 38 &&
                mouse_ly < kWinY + 166 + static_cast<int>(c) * 38) {
                TooltipCard tc;
                tc.reset(TooltipCardKind::Breakdown, engine::economy::ic_category_name_es(cat), "Prioridad industrial (CI)");
                char b[40];
                std::snprintf(b, sizeof(b), "%d%%", share);
                tc.add_pair("Asignación actual", b, TooltipTone::Brass);
                std::snprintf(b, sizeof(b), "%d / %d", ic.allocated_ic[c], ic.needed_ic[c]);
                tc.add_pair("CI asignada / nec.", b, ic.deficit_ic[c] > 0 ? TooltipTone::Bad : TooltipTone::Good);
                if (ic.deficit_ic[c] > 0) {
                    tc.add_signed_pair("Déficit de CI", -ic.deficit_ic[c]);
                }
                tc.add_pair("Efecto actual", fx_s, TooltipTone::Cyan);
                tc.add_pair("Bloqueada ('L')", locked ? "SÍ" : "NO", locked ? TooltipTone::Brass : TooltipTone::Muted);
                if (cat == engine::economy::IcCategory::ConsumerGoods) {
                    tc.add_wrap("Genera ingresos fiscales y reduce el disenso civil diario.", TooltipTone::Muted);
                    tc.add_concept_link("Disenso", ConceptId::Dissent);
                } else if (cat == engine::economy::IcCategory::Supplies) {
                    tc.add_wrap("Produce suministros militares diarios para sostener ejércitos.", TooltipTone::Muted);
                    tc.add_concept_link("Suministros", ConceptId::Supplies);
                } else if (cat == engine::economy::IcCategory::Production) {
                    tc.add_wrap("Acelera obras provinciales y producción militar en cola.", TooltipTone::Muted);
                } else if (cat == engine::economy::IcCategory::Reinforcements) {
                    tc.add_wrap("Repone bajas en regimientos dañados según tasa diaria.", TooltipTone::Muted);
                } else if (cat == engine::economy::IcCategory::Upgrades) {
                    tc.add_wrap("Moderniza unidades y equipo disponible progresivamente.", TooltipTone::Muted);
                }
                tc.add_drill_link("Resumen CI", TooltipDrillKind::IndustrialCapacity, nid, 0U);
                ctx.tooltips->set_hover(ox + mouse_lx, ry + 34, tc);
            }
        }

        // Botones de control automático y prioridades
        char tot_s[28];
        std::snprintf(tot_s, sizeof(tot_s), "TOTAL: %d%%", pct_sum);
        draw_text(r, rx + 8, y + 339, tot_s, (pct_sum == 100) ? kGood : kBad, 96);

        draw_button_box(r, ox + kBtnIcAuto.x, oy + kBtnIcAuto.y, kBtnIcAuto.w, kBtnIcAuto.h,
                        is.auto_manage ? "AUTO: SÍ" : "AUTO: NO",
                        is.auto_manage, in_r(mouse_lx, mouse_ly, kBtnIcAuto), kBrass);
        draw_button_box(r, ox + kBtnIcPrioCg.x, oy + kBtnIcPrioCg.y, kBtnIcPrioCg.w, kBtnIcPrioCg.h,
                        is.prioritize_consumer_goods ? "PRIO. CONS.: SÍ" : "PRIO. CONS.: NO",
                        is.prioritize_consumer_goods, in_r(mouse_lx, mouse_ly, kBtnIcPrioCg), kCream);
        draw_button_box(r, ox + kBtnIcPrioRein.x, oy + kBtnIcPrioRein.y, kBtnIcPrioRein.w, kBtnIcPrioRein.h,
                        is.prioritize_reinforcements ? "PRIO. REFU.: SÍ" : "PRIO. REFU.: NO",
                        is.prioritize_reinforcements, in_r(mouse_lx, mouse_ly, kBtnIcPrioRein), kCream);

        draw_text(r, rx + 518, y + 339, ic.at_war ? "ESTADO: EN GUERRA" : "ESTADO: EN PAZ",
                  ic.at_war ? kBad : kGood, 210);

        char mat_s[160];
        std::snprintf(mat_s, sizeof(mat_s),
                      "Consumo real CI -> Car: %lld/%lld  Hie: %lld/%lld  Mad: %lld/%lld  Gas: %lld/%lld",
                      static_cast<long long>(ic.raw_input_used[4]), static_cast<long long>(ic.raw_input_demand[4]),
                      static_cast<long long>(ic.raw_input_used[3]), static_cast<long long>(ic.raw_input_demand[3]),
                      static_cast<long long>(ic.raw_input_used[2]), static_cast<long long>(ic.raw_input_demand[2]),
                      static_cast<long long>(ic.raw_input_used[6]), static_cast<long long>(ic.raw_input_demand[6]));
        draw_text(r, rx + 8, y + 368, mat_s, kMuted, rw - 16);
        draw_text(r, rx + 8, y + 392,
                  "Sin materias primas la CI se estrangula: nunca se produce gratis. 'L' fija una categoría.",
                  kMuted, rw - 16);
    } else if (ui.tab == EconomyUiTab::Resources) {
        draw_text(r, x + 38,  y + 68, "RECURSO", kMuted, 64);
        draw_text(r, x + 108, y + 68, "RESERVA", kMuted, 64);
        draw_text(r, x + 176, y + 68, "BALANCE", kMuted, 70);
        draw_text(r, x + 252, y + 68, "PROD.", kMuted, 56);
        draw_text(r, x + 312, y + 68, "CONS.", kMuted, 56);
        draw_text(r, x + 376, y + 68, "DURACIÓN", kMuted, 64);
        draw_text(r, x + 450, y + 68, "ESTADO", kMuted, 58);
        draw_text(r, x + 524, y + 68, "REPARTO / PREVISIÓN", kMuted, 220);

        const int rx = x + 14;
        const int rw = kWinW - 28;
        const auto& sl = ne->sliders;
        const auto& fc = ne->forecast;

        fill_rc(r, rx, y + 84, rw, 16, kBgDeep);
        draw_text(r, rx + 8, y + 89, "ALIMENTACIÓN (REPARTO GRANO / PESCA — SEPARADOS)", kBrass, 420);
        draw_slider_row(r, rx, y + 102, ox, oy, rw, engine::economy::ResourceId::Grain,
                        ne->resources[0], fc.critical_reserve[0], fc.desired_reserve[0], fc.max_reserve[0],
                        fc.reserve_status[0], true, sl.grain_share_pct,
                        ui.focused_resource == engine::economy::ResourceId::Grain, mouse_lx, mouse_ly);
        draw_slider_row(r, rx, y + 132, ox, oy, rw, engine::economy::ResourceId::Fish,
                        ne->resources[1], fc.critical_reserve[1], fc.desired_reserve[1], fc.max_reserve[1],
                        fc.reserve_status[1], true, 100 - sl.grain_share_pct,
                        ui.focused_resource == engine::economy::ResourceId::Fish, mouse_lx, mouse_ly);

        fill_rc(r, rx, y + 162, rw, 16, kBgDeep);
        draw_text(r, rx + 8, y + 167, "MATERIALES INDUSTRIALES", kBrass, 400);
        draw_slider_row(r, rx, y + 180, ox, oy, rw, engine::economy::ResourceId::Iron,
                        ne->resources[3], fc.critical_reserve[3], fc.desired_reserve[3], fc.max_reserve[3],
                        fc.reserve_status[3], false, 0,
                        ui.focused_resource == engine::economy::ResourceId::Iron, mouse_lx, mouse_ly);
        draw_slider_row(r, rx, y + 210, ox, oy, rw, engine::economy::ResourceId::Wood,
                        ne->resources[2], fc.critical_reserve[2], fc.desired_reserve[2], fc.max_reserve[2],
                        fc.reserve_status[2], false, 0,
                        ui.focused_resource == engine::economy::ResourceId::Wood, mouse_lx, mouse_ly);

        fill_rc(r, rx, y + 240, rw, 16, kBgDeep);
        draw_text(r, rx + 8, y + 245, "ENERGÍA (CARBÓN / PETRÓLEO / GAS)", kBrass, 400);
        const int gas_pct = std::max(0, 100 - sl.coal_share_pct - sl.oil_share_pct);
        draw_slider_row(r, rx, y + 258, ox, oy, rw, engine::economy::ResourceId::Coal,
                        ne->resources[4], fc.critical_reserve[4], fc.desired_reserve[4], fc.max_reserve[4],
                        fc.reserve_status[4], true, sl.coal_share_pct,
                        ui.focused_resource == engine::economy::ResourceId::Coal, mouse_lx, mouse_ly);
        draw_slider_row(r, rx, y + 288, ox, oy, rw, engine::economy::ResourceId::Oil,
                        ne->resources[5], fc.critical_reserve[5], fc.desired_reserve[5], fc.max_reserve[5],
                        fc.reserve_status[5], true, sl.oil_share_pct,
                        ui.focused_resource == engine::economy::ResourceId::Oil, mouse_lx, mouse_ly);
        draw_slider_row(r, rx, y + 318, ox, oy, rw, engine::economy::ResourceId::Gas,
                        ne->resources[6], fc.critical_reserve[6], fc.desired_reserve[6], fc.max_reserve[6],
                        fc.reserve_status[6], true, gas_pct,
                        ui.focused_resource == engine::economy::ResourceId::Gas, mouse_lx, mouse_ly);

        fill_rc(r, rx, y + 348, rw, 16, kBgDeep);
        draw_text(r, rx + 8, y + 353, "TESORERÍA NACIONAL", kBrass, 400);
        draw_slider_row(r, rx, y + 366, ox, oy, rw, engine::economy::ResourceId::Money,
                        ne->resources[7], fc.critical_reserve[7], fc.desired_reserve[7], fc.max_reserve[7],
                        fc.reserve_status[7], false, 0,
                        ui.focused_resource == engine::economy::ResourceId::Money, mouse_lx, mouse_ly);

        draw_text(r, rx, y + 400,
                  "Pase el cursor por cada fila para ver umbrales Crít/Des/Máx, consumo detallado y conceptos (F2 para fijar).",
                  kMuted, rw);

        if (ctx.tooltips != nullptr && mouse_lx >= kWinX + 14 && mouse_lx < kWinX + kWinW - 14) {
            struct TipRow { engine::economy::ResourceId res; int ry; };
            const TipRow tip_rows[] = {
                {engine::economy::ResourceId::Grain, kWinY + 102},
                {engine::economy::ResourceId::Fish,  kWinY + 132},
                {engine::economy::ResourceId::Iron,  kWinY + 180},
                {engine::economy::ResourceId::Wood,  kWinY + 210},
                {engine::economy::ResourceId::Coal,  kWinY + 258},
                {engine::economy::ResourceId::Oil,   kWinY + 288},
                {engine::economy::ResourceId::Gas,   kWinY + 318},
                {engine::economy::ResourceId::Money, kWinY + 366},
            };
            for (const auto& tr : tip_rows) {
                if (mouse_ly >= tr.ry && mouse_ly < tr.ry + 28) {
                    ctx.tooltips->set_hover(ox + mouse_lx, oy + tr.ry + 28,
                                            build_resource_card(ctx.tooltips->context(), nid, tr.res));
                    break;
                }
            }
        }
    } else if (ui.tab == EconomyUiTab::Fiscal) {
        const auto& sl = ne->sliders;
        const auto& fc = ne->forecast;
        const auto& b  = ne->budget;
        const auto& cr = ne->crisis;

        fill_rc(r, x + 20, y + 72, kWinW - 40, 114, kBgSub);
        draw_rc(r, x + 20, y + 72, kWinW - 40, 114, kBorder);
        draw_text(r, x + 36, y + 84, "POLÍTICA FISCAL Y RACIONAMIENTO", kBrass, 400);

        char buf[160];
        std::snprintf(buf, sizeof(buf), "Impuestos nacionales: %d%%", sl.tax_rate_pct);
        draw_text(r, x + 36, y + 112, buf, kCream, 260);
        draw_button_box(r, x + 310, y + 106, 30, 22, "-", false, false, kCream);
        draw_bar(r, x + 346, y + 112, 188, 10, std::clamp(sl.tax_rate_pct - 50, 0, 100), kBrass);
        draw_button_box(r, x + 540, y + 106, 30, 22, "+", false, false, kCream);
        draw_text(r, x + 584, y + 112, "Moral / ingresos", kMuted, 150);

        std::snprintf(buf, sizeof(buf), "Racionamiento civil: %d%%", sl.rationing_pct);
        draw_text(r, x + 36, y + 154, buf, kCream, 260);
        draw_button_box(r, x + 310, y + 148, 30, 22, "-", false, false, kCream);
        draw_bar(r, x + 346, y + 154, 188, 10, std::clamp((sl.rationing_pct - 50) * 4 / 3, 0, 100), kWarn);
        draw_button_box(r, x + 540, y + 148, 30, 22, "+", false, false, kCream);
        draw_text(r, x + 584, y + 154, "Demanda / moral", kMuted, 150);

        // Tarjetas KPI compactas (detalles completos y fórmulas en tooltips anidados Victoria 3 / CK3)
        const int card_w = (kWinW - 56) / 2;
        const int cx1 = x + 20;
        const int cx2 = x + 36 + card_w;

        // KPI Izquierda: Presupuesto diario
        fill_rc(r, cx1, y + 198, card_w, 118, kBgSub);
        draw_rc(r, cx1, y + 198, card_w, 118, kBorder);
        draw_text(r, cx1 + 12, y + 208, "PRESUPUESTO DIARIO", kBrass, card_w - 24);
        std::snprintf(buf, sizeof(buf), "Ingresos netos: +%lld", static_cast<long long>(b.net_income));
        draw_text(r, cx1 + 12, y + 228, buf, kGood, card_w - 24);
        std::snprintf(buf, sizeof(buf), "Gastos recurr.: -%lld", static_cast<long long>(b.total_recurring_expenses));
        draw_text(r, cx1 + 12, y + 246, buf, kBad, card_w - 24);
        std::snprintf(buf, sizeof(buf), "Corrupción: -%lld (%d%%)", static_cast<long long>(b.corruption_loss), b.corruption_pct);
        draw_text(r, cx1 + 12, y + 264, buf, b.corruption_loss > 0 ? kWarn : kMuted, card_w - 24);
        std::snprintf(buf, sizeof(buf), "Balance diario: %+lld", static_cast<long long>(ne->balance));
        draw_text(r, cx1 + 12, y + 288, buf, (ne->balance >= 0) ? kGood : kBad, card_w - 24);

        // KPI Derecha: Riesgo fiscal y deuda
        const Color risk_c = (fc.insolvency_risk == engine::economy::InsolvencyRisk::Healthy) ? kGood
            : ((fc.insolvency_risk == engine::economy::InsolvencyRisk::Warning) ? kWarn : kBad);
        fill_rc(r, cx2, y + 198, card_w, 118, kBgSub);
        draw_rc(r, cx2, y + 198, card_w, 118, (cr.stage != engine::economy::CrisisStage::Normal) ? risk_c : kBorder);
        draw_text(r, cx2 + 12, y + 208, "ESTABILIDAD Y DEUDA", kBrass, card_w - 24);
        std::snprintf(buf, sizeof(buf), "Riesgo: %s (%d/100)", engine::economy::insolvency_risk_es(fc.insolvency_risk), static_cast<int>(fc.insolvency_risk_score));
        draw_text(r, cx2 + 12, y + 228, buf, risk_c, card_w - 24);
        std::snprintf(buf, sizeof(buf), "Etapa crisis: %s", engine::economy::crisis_stage_es(cr.stage));
        draw_text(r, cx2 + 12, y + 246, buf, crisis_stage_color(cr.stage), card_w - 24);
        std::snprintf(buf, sizeof(buf), "Deuda: %lld / %lld", static_cast<long long>(cr.debt_balance), static_cast<long long>(cr.max_debt_limit));
        draw_text(r, cx2 + 12, y + 264, buf, (cr.debt_balance > 0) ? kWarn : kCream, card_w - 24);
        std::snprintf(buf, sizeof(buf), "Salud econ.: %d%%  |  Compr.: %lld", static_cast<int>(ne->economic_health_pct), static_cast<long long>(b.obligations_committed));
        draw_text(r, cx2 + 12, y + 288, buf, kCyan, card_w - 24);

        // Franja de previsión resumida
        fill_rc(r, x + 20, y + 328, kWinW - 40, 62, kBgDeep);
        draw_rc(r, x + 20, y + 328, kWinW - 40, 62, kBorder);
        if (ne->balance < 0 && ne->resources[7].stock > 0) {
            const std::int64_t days_left = ne->resources[7].stock / (-ne->balance);
            std::snprintf(buf, sizeof(buf),
                          "Previsión: tesorería agotada en ~%lld día(s). Prioriza Bienes de consumo o reduce gasto.",
                          static_cast<long long>(days_left));
            draw_text(r, x + 34, y + 344, buf, kWarn, kWinW - 68);
        } else if (cr.debt_balance > 0) {
            draw_text(r, x + 34, y + 344,
                      "Recuperación activa: el superávit diario amortiza la deuda pública automáticamente.",
                      kBrass, kWinW - 68);
        } else {
            draw_text(r, x + 34, y + 344,
                      "Previsión: solvencia fiscal estable sin riesgo inmediato de impago.",
                      kGood, kWinW - 68);
        }
        draw_text(r, x + 34, y + 366,
                  "Pase el cursor por cada tarjeta o control para desglosar ingresos, gastos, corrupción y deuda.",
                  kMuted, kWinW - 68);

        if (ctx.tooltips != nullptr) {
            if (mouse_lx >= kWinX + 20 && mouse_lx < kWinX + kWinW - 20 &&
                mouse_ly >= kWinY + 100 && mouse_ly < kWinY + 136) {
                ctx.tooltips->set_hover_concept(ox + mouse_lx, y + 136, ConceptId::Taxation);
            } else if (mouse_lx >= kWinX + 20 && mouse_lx < kWinX + kWinW - 20 &&
                       mouse_ly >= kWinY + 142 && mouse_ly < kWinY + 178) {
                ctx.tooltips->set_hover_concept(ox + mouse_lx, y + 178, ConceptId::Rationing);
            } else if (mouse_lx >= kWinX + 20 && mouse_lx < kWinX + 20 + card_w &&
                       mouse_ly >= kWinY + 198 && mouse_ly < kWinY + 316) {
                ctx.tooltips->set_hover(ox + mouse_lx, y + 204, build_fiscal_budget_card(ctx.tooltips->context(), nid));
            } else if (mouse_lx >= kWinX + 36 + card_w && mouse_lx < kWinX + kWinW - 20 &&
                       mouse_ly >= kWinY + 198 && mouse_ly < kWinY + 316) {
                ctx.tooltips->set_hover(ox + mouse_lx, y + 204, build_fiscal_crisis_card(ctx.tooltips->context(), nid));
            }
        }
    } else {
        // Subpestañas: Movimientos | Decisiones IA | Comercio IA (siempre filtradas a nid por niebla de guerra)
        const int rx = x + 16;
        const int rw = kWinW - 32;
        draw_button_box(r, ox + kBtnHistSubTx.x, oy + kBtnHistSubTx.y, kBtnHistSubTx.w, kBtnHistSubTx.h,
                        "TRANSACCIONES", ui.history_subtab == 0, in_r(mouse_lx, mouse_ly, kBtnHistSubTx), kCream);
        draw_button_box(r, ox + kBtnHistSubAi.x, oy + kBtnHistSubAi.y, kBtnHistSubAi.w, kBtnHistSubAi.h,
                        "DECISIONES IA ECON.", ui.history_subtab == 1, in_r(mouse_lx, mouse_ly, kBtnHistSubAi), kCyan);
        draw_button_box(r, ox + kBtnHistSubTrade.x, oy + kBtnHistSubTrade.y, kBtnHistSubTrade.w, kBtnHistSubTrade.h,
                        "COMERCIO AUTOMÁTICO", ui.history_subtab == 2, in_r(mouse_lx, mouse_ly, kBtnHistSubTrade), kBrass);

        if (ui.history_subtab == 0) {
            fill_rc(r, rx, y + 84, rw, 20, kBgDeep);
            draw_text(r, rx + 8, y + 90, "TIPO         RECURSO     DELTA       SALDO       DETALLE", kBrass, rw - 16);

            const std::size_t tc = ctx.econ->transaction_log_count();
            int shown = 0;
            const int skip = ui.history_page * 9;
            int idx_own = 0;
            for (std::size_t i = 0; i < tc && shown < 9; ++i) {
                const auto* tx = ctx.econ->recent_transaction(i);
                if (tx == nullptr || tx->nation_id != nid) continue;
                if (idx_own < skip) { ++idx_own; continue; }
                ++idx_own;
                const int ry = y + 108 + shown * 26;
                fill_rc(r, rx, ry, rw, 24, (shown % 2 == 0) ? kBgSub : kBgRowAlt);
                char row[144];
                std::snprintf(row, sizeof(row), "%-12s %-10s  %+10lld  %10lld  %s",
                              engine::economy::transaction_kind_es(tx->kind),
                              engine::economy::resource_name_es(tx->resource),
                              static_cast<long long>(tx->delta),
                              static_cast<long long>(tx->resulting_stock),
                              tx->error_flag ? "Alerta" : "OK");
                const Color rc = tx->error_flag ? kBad : (tx->delta >= 0 ? kGood : kCream);
                draw_text(r, rx + 8, ry + 8, row, rc, rw - 16);
                ++shown;
            }
            if (shown == 0) {
                draw_text(r, rx + 12, y + 124, "No hay movimientos registrados todavía para tu nación.", kMuted, rw - 24);
            }
        } else if (ui.history_subtab == 1) {
            const auto* nai = (ctx.ai != nullptr) ? ctx.ai->nation_ai(nid) : nullptr;
            const std::size_t dc = (nai != nullptr) ? nai->decisions.count() : 0U;
            constexpr int kPerPage = 5;
            const int skip = ui.history_page * kPerPage;
            int shown = 0;
            int idx_own = 0;
            for (std::size_t i = 0; i < dc && shown < kPerPage; ++i) {
                const auto* rec = nai->decisions.recent(i);
                if (rec == nullptr) continue;
                if (!ctx.devtools_enabled && rec->nation_id != nid) continue;
                if (idx_own < skip) { ++idx_own; continue; }
                ++idx_own;
                const int ry = y + 88 + shown * 54;
                fill_rc(r, rx, ry, rw, 50, (shown % 2 == 0) ? kBgSub : kBgRowAlt);
                draw_rc(r, rx, ry, rw, 50, (rec->error_note[0] != '\0') ? kWarn : kBorder);
                const auto day = static_cast<long long>(rec->world_time / simulation::kSecondsPerDay) + 1LL;
                char l1[192], l2[192];
                std::snprintf(l1, sizeof(l1), "D%lld [%s] %s  (Punt:%d)",
                              day, rec->category, rec->action_summary, rec->winning_score);
                std::snprintf(l2, sizeof(l2), "Det: %s  |  Obj: %s",
                              rec->detected[0] != '\0' ? rec->detected : rec->doctrine_ref,
                              rec->objective[0] != '\0' ? rec->objective : rec->rejected_reason);
                draw_text(r, rx + 8, ry + 6, l1, kCream, rw - 16);
                draw_text(r, rx + 8, ry + 20, l2, kMuted, rw - 16);
                if (rec->rejected_reason[0] != '\0' || rec->error_note[0] != '\0') {
                    draw_text(r, rx + 8, ry + 34,
                              rec->error_note[0] != '\0' ? rec->error_note : rec->rejected_reason,
                              rec->error_note[0] != '\0' ? kWarn : kCyan, rw - 16);
                }
                ++shown;
            }
            if (shown == 0) {
                draw_text(r, rx + 12, y + 124,
                          "Sin decisiones de IA económica registradas para esta nación.", kMuted, rw - 24);
            }
        } else {
            const auto actor_id = static_cast<std::uint16_t>(nid);
            const std::size_t tc = (ctx.market != nullptr) ? ctx.market->decision_log_count() : 0U;
            constexpr int kPerPage = 5;
            const int skip = ui.history_page * kPerPage;
            int shown = 0;
            int idx_own = 0;
            for (std::size_t i = 0; i < tc && shown < kPerPage; ++i) {
                const auto* dec = ctx.market->recent_decision(i);
                if (dec == nullptr || dec->actor_id != actor_id) continue;
                if (idx_own < skip) { ++idx_own; continue; }
                ++idx_own;
                const int ry = y + 88 + shown * 54;
                fill_rc(r, rx, ry, rw, 50, (shown % 2 == 0) ? kBgSub : kBgRowAlt);
                draw_rc(r, rx, ry, rw, 50, kBrassDim);
                const auto day = static_cast<long long>(dec->world_time / simulation::kSecondsPerDay) + 1LL;
                const char* pnm = (dec->partner_id != engine::economy::kInvalidTraderActorId)
                    ? ctx.market->actor_name_es(dec->partner_id) : "—";
                char l1[192], l2[192];
                std::snprintf(l1, sizeof(l1), "D%lld [%s] %s (%s)  P:%+d",
                              day, engine::economy::trade_decision_kind_es(dec->kind),
                              dec->decision_es, pnm, dec->score);
                std::snprintf(l2, sizeof(l2), "Motivo: %s  |  Res: %s",
                              dec->reason_es,
                              dec->real_result_es[0] != '\0' ? dec->real_result_es : dec->expected_result_es);
                draw_text(r, rx + 8, ry + 8, l1, kBrass, rw - 16);
                draw_text(r, rx + 8, ry + 26, l2, kCream, rw - 16);
                ++shown;
            }
            if (shown == 0) {
                draw_text(r, rx + 12, y + 124,
                          "Sin decisiones comerciales automáticas registradas para tu nación.", kMuted, rw - 24);
            }
        }

        draw_button_box(r, ox + kBtnHistPrev.x, oy + kBtnHistPrev.y, kBtnHistPrev.w, kBtnHistPrev.h,
                        "<", false, in_r(mouse_lx, mouse_ly, kBtnHistPrev), kCream);
        draw_button_box(r, ox + kBtnHistNext.x, oy + kBtnHistNext.y, kBtnHistNext.w, kBtnHistNext.h,
                        ">", false, in_r(mouse_lx, mouse_ly, kBtnHistNext), kCream);
        char pg[24];
        std::snprintf(pg, sizeof(pg), "Pág. %d", ui.history_page + 1);
        draw_text(r, rx + 8, y + kWinH - 22, pg, kMuted, 120);
    }
}

} // namespace engine::runtime
