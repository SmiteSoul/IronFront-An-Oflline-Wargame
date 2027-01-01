#include "engine/runtime/market_ui.hpp"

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

using namespace engine::runtime::hud;

constexpr int kWinX = 24;
constexpr int kWinY = 40;
constexpr int kWinW = 912;
constexpr int kWinH = 472;

constexpr int kHeaderH = 32;
constexpr int kTabY = kWinY + kHeaderH + 3;    // 75
constexpr int kTabH = 22;
constexpr int kBodyY = kTabY + kTabH + 5;     // 102
constexpr int kBodyH = 374;                   // 102..476
constexpr int kFooterY = kBodyY + kBodyH + 4; // 480
constexpr int kFooterH = 24;                  // 480..504

struct UiRect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

bool in_rect(int px, int py, UiRect r) noexcept {
    return px >= r.x && px < (r.x + r.w) && py >= r.y && py < (r.y + r.h);
}

// Botones globales de cabecera y pestañas
constexpr UiRect kBtnClose       {kWinX + kWinW - 30, kWinY + 7, 20, 18};
constexpr UiRect kBtnTabPartners {kWinX + 10,  kTabY, 96, kTabH};
constexpr UiRect kBtnTabAgree    {kWinX + 110, kTabY, 102, kTabH};
constexpr UiRect kBtnTabSpot     {kWinX + 216, kTabY, 100, kTabH};
constexpr UiRect kBtnTabOffers   {kWinX + 320, kTabY, 136, kTabH};
constexpr UiRect kBtnTabPolicies {kWinX + 460, kTabY, 108, kTabH};
constexpr UiRect kBtnGoEconomy   {kWinX + kWinW - 126, kTabY, 116, kTabH};

// Paneles pestaña SOCIOS (izquierda: lista de socios; derecha: ficha detallada y reservas propias)
constexpr int kPtLeftX  = kWinX + 10; // 34
constexpr int kPtLeftW  = 436;        // 34..470
constexpr int kPtRightX = kPtLeftX + kPtLeftW + 8; // 478
constexpr int kPtRightW = 448;        // 478..926

constexpr UiRect kBtnPtFilter    {kPtLeftX + 186, kBodyY + 6, 126, 18};
constexpr UiRect kBtnPtPrev      {kPtLeftX + 320, kBodyY + 6, 52, 18};
constexpr UiRect kBtnPtNext      {kPtLeftX + 376, kBodyY + 6, 52, 18};

constexpr UiRect kBtnPtEmbargo   {kPtRightX + 10,  kBodyY + 132, 140, 20};
constexpr UiRect kBtnPtRestrict  {kPtRightX + 154, kBodyY + 132, 140, 20};
constexpr UiRect kBtnPtBlockade  {kPtRightX + 298, kBodyY + 132, 140, 20};
constexpr UiRect kBtnPtNewAgree  {kPtRightX + 10,  kBodyY + 158, 212, 22};
constexpr UiRect kBtnPtNewSpot   {kPtRightX + 226, kBodyY + 158, 212, 22};

// Paneles pestaña ACUERDOS (izquierda: contratos activos/suspendidos; derecha: editor multi-recurso)
constexpr int kAgLeftX  = kWinX + 10; // 34
constexpr int kAgLeftW  = 450;        // 34..484
constexpr int kAgRightX = kAgLeftX + kAgLeftW + 8; // 492
constexpr int kAgRightW = 434;        // 492..926

constexpr UiRect kBtnAgPrev      {kAgLeftX + kAgLeftW - 110, kBodyY + 6, 48, 18};
constexpr UiRect kBtnAgNext      {kAgLeftX + kAgLeftW - 58,  kBodyY + 6, 48, 18};

constexpr UiRect kBtnAgPartPrev  {kAgRightX + 10,  kBodyY + 28, 28, 20};
constexpr UiRect kBtnAgPartNext  {kAgRightX + 396, kBodyY + 28, 28, 20};

constexpr UiRect kBtnAgFreq      {kAgRightX + 10,  kBodyY + 258, 134, 19};
constexpr UiRect kBtnAgDur       {kAgRightX + 150, kBodyY + 258, 134, 19};
constexpr UiRect kBtnAgPrio      {kAgRightX + 290, kBodyY + 258, 134, 19};
constexpr UiRect kBtnAgAlliedAid {kAgRightX + 294, kBodyY + 299, 130, 16};
constexpr UiRect kBtnAgClear     {kAgRightX + 10,  kBodyY + 318, 96, 24};
constexpr UiRect kBtnAgSubmit    {kAgRightX + 112, kBodyY + 318, 312, 24};

// Paneles pestaña PUNTUAL (izquierda: intercambio atómico; derecha: estado de reservas y evaluación)
constexpr int kSpLeftX  = kWinX + 10; // 34
constexpr int kSpLeftW  = 484;        // 34..518
constexpr int kSpRightX = kSpLeftX + kSpLeftW + 8; // 526
constexpr int kSpRightW = 400;        // 526..926

constexpr UiRect kBtnSpPartPrev  {kSpLeftX + 10,  kBodyY + 30, 28, 20};
constexpr UiRect kBtnSpPartNext  {kSpLeftX + 446, kBodyY + 30, 28, 20};
constexpr UiRect kBtnSpExp       {kSpLeftX + 10,  kBodyY + 266, 150, 20};
constexpr UiRect kBtnSpClear     {kSpLeftX + 10,  kBodyY + 318, 110, 24};
constexpr UiRect kBtnSpSubmit    {kSpLeftX + 126, kBodyY + 318, 348, 24};

// Pestaña OFERTAS / HISTORIAL
constexpr int kOfX = kWinX + 10; // 34
constexpr int kOfW = 892;        // 34..926
constexpr UiRect kBtnOfSubRecv   {kOfX + 10,  kBodyY + 8, 178, 20};
constexpr UiRect kBtnOfSubSent   {kOfX + 194, kBodyY + 8, 166, 20};
constexpr UiRect kBtnOfSubHist   {kOfX + 366, kBodyY + 8, 186, 20};
constexpr UiRect kBtnOfPrev      {kOfX + kOfW - 114, kBodyY + 8, 50, 20};
constexpr UiRect kBtnOfNext      {kOfX + kOfW - 60,  kBodyY + 8, 50, 20};

// Pestaña POLÍTICAS DH y DECISIONES DE IA
constexpr int kPolLeftX  = kWinX + 10; // 34
constexpr int kPolLeftW  = 412;        // 34..446
constexpr int kPolRightX = kPolLeftX + kPolLeftW + 8; // 454
constexpr int kPolRightW = 472;        // 454..926

constexpr UiRect kBtnPolAutoInit {kPolLeftX + 10,  kBodyY + 26, 192, 20};
constexpr UiRect kBtnPolAutoResp {kPolLeftX + 210, kBodyY + 26, 192, 20};
constexpr UiRect kBtnPolAutoCanc {kPolLeftX + 10,  kBodyY + 50, 192, 20};
constexpr UiRect kBtnPolHelpAlly {kPolLeftX + 210, kBodyY + 50, 192, 20};
constexpr UiRect kBtnPolDecRun   {kPolRightX + kPolRightW - 252, kBodyY + 6, 132, 18};
constexpr UiRect kBtnPolDecPrev  {kPolRightX + kPolRightW - 114, kBodyY + 6, 50, 18};
constexpr UiRect kBtnPolDecNext  {kPolRightX + kPolRightW - 60,  kBodyY + 6, 50, 18};

// Barra inferior de depuración (solo si devtools_enabled)
constexpr UiRect kBtnDevPrevNat  {kWinX + 54,  kFooterY + 3, 22, 18};
constexpr UiRect kBtnDevNextNat  {kWinX + 228, kFooterY + 3, 22, 18};
constexpr UiRect kBtnDevStep1D   {kWinX + 262, kFooterY + 3, 56, 18};
constexpr UiRect kBtnDevStep5D   {kWinX + 322, kFooterY + 3, 56, 18};

void set_feedback(MarketUiState& ui, const char* msg, bool err) noexcept {
    ui.feedback_msg = (msg != nullptr) ? msg : "";
    ui.feedback_timer = 4.5;
    ui.feedback_is_error = err;
}

const char* filter_label_es(int mode) noexcept {
    switch (mode & 3) {
        case 1:  return "FILTRO: EN MAPA";
        case 2:  return "FILTRO: EXTERIOR";
        case 3:  return "FILTRO: COLONIAS";
        default: return "FILTRO: TODOS";
    }
}

std::vector<std::uint16_t> build_partner_list(
    const MarketUiContext& ctx,
    std::uint8_t self_nid,
    int filter_mode) {
    std::vector<std::uint16_t> list;
    if (ctx.market == nullptr) return list;
    const int fm = filter_mode & 3;
    if (fm == 0 || fm == 1) {
        for (std::size_t i = 0; i < ctx.market->onmap_nation_count(); ++i) {
            const auto aid = static_cast<std::uint16_t>(i);
            if (i != self_nid && ctx.market->is_valid_actor(aid)) {
                list.push_back(aid);
            }
        }
    }
    if (fm == 0 || fm == 2 || fm == 3) {
        for (std::size_t i = 0; i < ctx.market->outmap_nation_count(); ++i) {
            const auto* om = ctx.market->outmap_nation(i);
            if (om == nullptr || !om->active) continue;
            if (fm == 3 && !om->is_colonial_subject()) continue;
            list.push_back(om->actor_id);
        }
    }
    return list;
}

std::uint16_t ensure_valid_partner(
    const MarketUiState& ui,
    const std::vector<std::uint16_t>& list) noexcept {
    if (list.empty()) return economy::kInvalidTraderActorId;
    for (std::uint16_t id : list) {
        if (id == ui.selected_partner_id) return id;
    }
    return list.front();
}

const char* partner_status_es(
    const MarketUiContext& ctx,
    std::uint8_t self_nid,
    std::uint16_t partner_id,
    Color& out_col) noexcept {
    if (ctx.market == nullptr || partner_id == economy::kInvalidTraderActorId) {
        out_col = kMuted;
        return "—";
    }
    if (ctx.market->is_war_blocked(self_nid, partner_id)) {
        out_col = kBad;
        return "GUERRA";
    }
    if (ctx.market->is_embargoed(self_nid, partner_id)) {
        out_col = kBad;
        return "EMBARGO";
    }
    if (ctx.market->is_blockaded(self_nid, partner_id)) {
        const auto ef = ctx.market->compute_trade_efficiency_detail(self_nid, partner_id);
        if (!ctx.market->physical_blockade_tracking() ||
            ef.restriction == economy::TradeRestrictionKind::MaritimeBlockade ||
            ef.route_kind == economy::TradeRouteKind::Maritime ||
            ef.route_kind == economy::TradeRouteKind::Blocked) {
            out_col = kWarn;
            return "BLOQUEO";
        }
    }
    if (ctx.market->is_restricted(self_nid, partner_id)) {
        out_col = kWarn;
        return "RESTR.";
    }
    if (economy::is_outmap_actor(partner_id)) {
        if (const auto* om = ctx.market->outmap_nation_by_actor(partner_id)) {
            if (om->is_colonial_subject() && om->overlord_actor_id == self_nid) {
                out_col = kGood;
            } else if (om->is_colonial_subject()) {
                out_col = kCyan;
            } else {
                out_col = kBrass;
            }
            return economy::outmap_status_short_es(om->status);
        }
        out_col = kBrass;
        return "EXT";
    }
    if (ctx.diplo != nullptr) {
        const auto other = static_cast<std::uint8_t>(partner_id);
        if (ctx.diplo->are_allied(self_nid, other)) {
            out_col = kGood;
            return "ALIADO";
        }
        if (ctx.diplo->has_non_aggression(self_nid, other)) {
            out_col = kCyan;
            return "PNA";
        }
    }
    out_col = kMuted;
    return "PAZ";
}

const char* short_res_es(economy::ResourceId r) noexcept {
    switch (r) {
        case economy::ResourceId::Grain: return "Gra";
        case economy::ResourceId::Fish:  return "Pes";
        case economy::ResourceId::Wood:  return "Mad";
        case economy::ResourceId::Iron:  return "Hie";
        case economy::ResourceId::Coal:  return "Car";
        case economy::ResourceId::Oil:   return "Pet";
        case economy::ResourceId::Gas:   return "Gas";
        case economy::ResourceId::Money: return "$";
        default:                         return "?";
    }
}

void format_bundle_compact(const economy::ResourceBundle& b, char* buf, std::size_t sz) noexcept {
    if (sz == 0) return;
    buf[0] = '\0';
    std::size_t pos = 0;
    int shown = 0;
    for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
        const std::int64_t v = b.amounts[r];
        if (v <= 0) continue;
        if (pos + 2U >= sz) break;
        const auto rid = static_cast<economy::ResourceId>(r);
        const int n = std::snprintf(
            buf + pos, sz - pos,
            (shown == 0) ? "%lld%s" : " %lld%s",
            static_cast<long long>(v), short_res_es(rid));
        if (n <= 0) break;
        pos += static_cast<std::size_t>(std::min<int>(n, static_cast<int>(sz - pos - 1U)));
        ++shown;
    }
    if (shown == 0) {
        std::snprintf(buf, sz, "—");
    }
}

std::int64_t bundle_step_for(economy::ResourceId r, bool big) noexcept {
    if (r == economy::ResourceId::Money) return big ? 100 : 25;
    return big ? 10 : 1;
}

std::int32_t next_duration(std::int32_t cur) noexcept {
    if (cur <= 0) return 30;
    if (cur <= 30) return 90;
    if (cur <= 90) return 180;
    return 0;
}

std::int32_t next_expiration(std::int32_t cur) noexcept {
    if (cur <= 3) return 5;
    if (cur <= 5) return 10;
    if (cur <= 10) return 15;
    return 3;
}

void draw_bundle_editor(
    SDL_Renderer* renderer,
    int ox,
    int oy,
    int x,
    int y_top,
    int row_h,
    int w,
    const economy::ResourceBundle& give,
    const economy::ResourceBundle& recv,
    int mouse_lx,
    int mouse_ly,
    const char* left_col_title,
    const char* right_col_title) noexcept {
    draw_text(renderer, ox + x + 6, oy + y_top, "REC.", kMuted, 56);
    draw_text(renderer, ox + x + 86, oy + y_top, left_col_title, kWarn, 150);
    draw_text(renderer, ox + x + 258, oy + y_top, right_col_title, kGood, 160);

    const int half_w = (w - 84) / 2;
    for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
        const auto rid = static_cast<economy::ResourceId>(r);
        const int ry = y_top + 14 + static_cast<int>(r) * row_h;
        fill_rc(renderer, ox + x + 4, oy + ry, w - 8, row_h - 2, (r % 2 == 0) ? kBgSub : kBgRowAlt);
        draw_resource_icon(renderer, ox + x + 8, oy + ry + 5, rid);
        draw_text(renderer, ox + x + 22, oy + ry + 7, economy::resource_name_es(rid), kCream, 54);

        auto draw_side_ctrl = [&](int sx, std::int64_t val, Color vc) {
            const UiRect b_m10{sx, ry + 2, 24, row_h - 6};
            const UiRect b_m1 {sx + 26, ry + 2, 20, row_h - 6};
            const UiRect b_p1 {sx + half_w - 48, ry + 2, 20, row_h - 6};
            const UiRect b_p10{sx + half_w - 26, ry + 2, 24, row_h - 6};
            const bool is_money = (rid == economy::ResourceId::Money);
            draw_button_box(renderer, ox + b_m10.x, oy + b_m10.y, b_m10.w, b_m10.h,
                            is_money ? "--" : "-10", false, in_rect(mouse_lx, mouse_ly, b_m10), kMuted);
            draw_button_box(renderer, ox + b_m1.x, oy + b_m1.y, b_m1.w, b_m1.h,
                            "-", false, in_rect(mouse_lx, mouse_ly, b_m1), kCream);
            char vb[20];
            std::snprintf(vb, sizeof(vb), "%lld", static_cast<long long>(val));
            const int vtw = engine::platform::utf8_glyph_count(vb) * 6 - 1;
            const int mid_w = half_w - 98;
            draw_text(renderer, ox + sx + 48 + std::max(0, (mid_w - vtw) / 2), oy + ry + 7,
                      vb, (val > 0) ? vc : kMuted, mid_w);
            draw_button_box(renderer, ox + b_p1.x, oy + b_p1.y, b_p1.w, b_p1.h,
                            "+", false, in_rect(mouse_lx, mouse_ly, b_p1), kCream);
            draw_button_box(renderer, ox + b_p10.x, oy + b_p10.y, b_p10.w, b_p10.h,
                            is_money ? "++" : "+10", false, in_rect(mouse_lx, mouse_ly, b_p10), kCream);
        };

        draw_side_ctrl(x + 76, give.amounts[r], kWarn);
        draw_side_ctrl(x + 76 + half_w + 4, recv.amounts[r], kGood);
    }
}

bool handle_bundle_editor_click(
    int lx,
    int ly,
    int x,
    int y_top,
    int row_h,
    int w,
    economy::ResourceBundle& give,
    economy::ResourceBundle& recv) noexcept {
    const int half_w = (w - 84) / 2;
    for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
        const auto rid = static_cast<economy::ResourceId>(r);
        const int ry = y_top + 14 + static_cast<int>(r) * row_h;
        const std::int64_t step1 = bundle_step_for(rid, false);
        const std::int64_t step2 = bundle_step_for(rid, true);
        const std::int64_t cap = (rid == economy::ResourceId::Money) ? 100000LL : 5000LL;

        auto hit_side = [&](int sx, economy::ResourceBundle& b) -> bool {
            const UiRect b_m10{sx, ry + 2, 24, row_h - 6};
            const UiRect b_m1 {sx + 26, ry + 2, 20, row_h - 6};
            const UiRect b_p1 {sx + half_w - 48, ry + 2, 20, row_h - 6};
            const UiRect b_p10{sx + half_w - 26, ry + 2, 24, row_h - 6};
            if (in_rect(lx, ly, b_m10)) { b.amounts[r] = std::max<std::int64_t>(0, b.amounts[r] - step2); return true; }
            if (in_rect(lx, ly, b_m1))  { b.amounts[r] = std::max<std::int64_t>(0, b.amounts[r] - step1); return true; }
            if (in_rect(lx, ly, b_p1))  { b.amounts[r] = std::min<std::int64_t>(cap, b.amounts[r] + step1); return true; }
            if (in_rect(lx, ly, b_p10)) { b.amounts[r] = std::min<std::int64_t>(cap, b.amounts[r] + step2); return true; }
            return false;
        };

        if (hit_side(x + 76, give)) return true;
        if (hit_side(x + 76 + half_w + 4, recv)) return true;
    }
    return false;
}

std::string actor_surpluses_line(const economy::WorldMarket& mkt, std::uint16_t actor_id, bool surpluses) {
    char buf[160];
    buf[0] = '\0';
    std::size_t pos = 0;
    int shown = 0;
    for (std::size_t r = 0; r < economy::kTradableResourceCount; ++r) {
        const auto rid = static_cast<economy::ResourceId>(r);
        const std::int64_t net = mkt.actor_daily_net_before_trade(actor_id, rid);
        const bool match = surpluses ? (net > 0) : (net < 0);
        if (!match) continue;
        const int n = std::snprintf(
            buf + pos, sizeof(buf) - pos,
            (shown == 0) ? "%s(%+lld)" : " %s(%+lld)",
            short_res_es(rid), static_cast<long long>(net));
        if (n <= 0 || pos + static_cast<std::size_t>(n) >= sizeof(buf)) break;
        pos += static_cast<std::size_t>(n);
        ++shown;
        if (shown >= 4) break;
    }
    if (shown == 0) return surpluses ? "Sin excedente diario" : "Sin déficit diario";
    return std::string(buf);
}

struct PendingEntry {
    bool is_spot = false;
    std::uint64_t id = 0;
    std::uint16_t partner = economy::kInvalidTraderActorId;
    bool we_are_a = false;
    economy::ResourceBundle we_give = {};
    economy::ResourceBundle we_receive = {};
    std::int32_t frequency_days = 1;
    std::int32_t duration_days = 0;
    std::int32_t efficiency_pct = 0;
    std::uint64_t supersedes_id = 0;
};

std::vector<PendingEntry> gather_pending_entries(
    const economy::WorldMarket& mkt,
    std::uint16_t self_actor,
    bool incoming) {
    std::vector<PendingEntry> out;
    for (const auto& ag : mkt.agreements()) {
        if (!ag.is_pending_proposal()) continue;
        if (incoming ? (ag.actor_b == self_actor) : (ag.actor_a == self_actor)) {
            PendingEntry e{};
            e.is_spot = false;
            e.id = ag.agreement_id;
            e.we_are_a = (ag.actor_a == self_actor);
            e.partner = e.we_are_a ? ag.actor_b : ag.actor_a;
            e.we_give = e.we_are_a ? ag.a_gives : ag.b_gives;
            e.we_receive = e.we_are_a ? ag.b_gives : ag.a_gives;
            e.frequency_days = ag.frequency_days;
            e.duration_days = ag.duration_days;
            e.efficiency_pct = ag.efficiency_pct;
            e.supersedes_id = ag.supersedes_agreement_id;
            out.push_back(e);
        }
    }
    for (const auto& sp : mkt.spot_offers()) {
        if (!sp.is_pending()) continue;
        if (incoming ? (sp.actor_b == self_actor) : (sp.actor_a == self_actor)) {
            PendingEntry e{};
            e.is_spot = true;
            e.id = sp.offer_id;
            e.we_are_a = (sp.actor_a == self_actor);
            e.partner = e.we_are_a ? sp.actor_b : sp.actor_a;
            e.we_give = e.we_are_a ? sp.a_gives : sp.b_gives;
            e.we_receive = e.we_are_a ? sp.b_gives : sp.a_gives;
            e.efficiency_pct = sp.efficiency_pct;
            out.push_back(e);
        }
    }
    return out;
}

bool can_inspect_partner_private(
    const MarketUiContext& ctx,
    std::uint8_t self_nid,
    std::uint16_t partner_id) noexcept {
    if (ctx.devtools_enabled || ctx.market == nullptr) return ctx.devtools_enabled;
    const auto self_actor = static_cast<std::uint16_t>(self_nid);
    if (partner_id == self_actor) return true;
    if (ctx.market->is_vassal_of(partner_id, self_actor)) return true;
    if (!economy::is_outmap_actor(partner_id) && ctx.diplo != nullptr &&
        ctx.diplo->are_allied(self_nid, static_cast<std::uint8_t>(partner_id))) {
        return true;
    }
    return false;
}

std::vector<const economy::TradeDeliveryRecord*> gather_visible_deliveries(
    const MarketUiContext& ctx,
    std::uint16_t self_actor) {
    std::vector<const economy::TradeDeliveryRecord*> out;
    if (ctx.market == nullptr) return out;
    const std::size_t total = ctx.market->delivery_log_count();
    out.reserve(total);
    for (std::size_t i = 0; i < total; ++i) {
        const auto* rec = ctx.market->recent_delivery(i);
        if (rec == nullptr) continue;
        if (!ctx.devtools_enabled) {
            bool visible = (rec->actor_a == self_actor || rec->actor_b == self_actor);
            if (!visible && ctx.diplo != nullptr && self_actor < economy::kMaxMarketOnMapNations) {
                const auto s8 = static_cast<std::uint8_t>(self_actor);
                if (!economy::is_outmap_actor(rec->actor_a) &&
                    ctx.diplo->are_allied(s8, static_cast<std::uint8_t>(rec->actor_a))) {
                    visible = true;
                }
                if (!economy::is_outmap_actor(rec->actor_b) &&
                    ctx.diplo->are_allied(s8, static_cast<std::uint8_t>(rec->actor_b))) {
                    visible = true;
                }
            }
            if (!visible) continue;
        }
        out.push_back(rec);
    }
    return out;
}

std::vector<const economy::TradeDecisionRecord*> gather_visible_decisions(
    const MarketUiContext& ctx,
    std::uint16_t self_actor) {
    std::vector<const economy::TradeDecisionRecord*> out;
    if (ctx.market == nullptr) return out;
    const std::size_t total = ctx.market->decision_log_count();
    out.reserve(total);
    for (std::size_t i = 0; i < total; ++i) {
        const auto* dec = ctx.market->recent_decision(i);
        if (dec == nullptr) continue;
        if (!ctx.devtools_enabled && dec->actor_id != self_actor) continue;
        out.push_back(dec);
    }
    return out;
}

int rule_mode_index(const economy::ResourceTradeRule& rl) noexcept {
    if (rl.auto_policy) return 0;
    if (rl.stockpile) return 3;
    if (rl.allow_import && !rl.allow_export) return 1;
    if (!rl.allow_import && rl.allow_export) return 2;
    return 4;
}

void format_rule_mode_label(const economy::ResourceTradeRule& rl, char* buf, std::size_t sz) noexcept {
    switch (rule_mode_index(rl)) {
        case 0:
            std::snprintf(buf, sz, "AUTO (%s)", economy::resource_trade_intent_short_es(rl.intent));
            break;
        case 1:
            std::snprintf(buf, sz, "SOLO IMP");
            break;
        case 2:
            std::snprintf(buf, sz, "SOLO EXP");
            break;
        case 3:
            std::snprintf(buf, sz, "ACOPIO");
            break;
        default:
            std::snprintf(buf, sz, "LIBRE");
            break;
    }
}

} // namespace

void sync_market_ui_defaults(MarketUiState& ui, const MarketUiContext& ctx) noexcept {
    if (ctx.market == nullptr || ctx.selected_nation == nullptr) return;
    const auto list = build_partner_list(ctx, *ctx.selected_nation, ui.partner_filter);
    ui.selected_partner_id = ensure_valid_partner(ui, list);
}

void handle_market_ui_wheel(MarketUiState& ui, int wheel_y) noexcept {
    if (ui.tab == MarketScreenTab::Partners) {
        if (wheel_y < 0) ++ui.partner_page;
        else if (wheel_y > 0 && ui.partner_page > 0) --ui.partner_page;
    } else if (ui.tab == MarketScreenTab::Agreements) {
        if (wheel_y < 0) ++ui.agreements_page;
        else if (wheel_y > 0 && ui.agreements_page > 0) --ui.agreements_page;
    } else if (ui.tab == MarketScreenTab::Offers) {
        if (ui.offers_subtab == 2) {
            if (wheel_y < 0) ++ui.history_page;
            else if (wheel_y > 0 && ui.history_page > 0) --ui.history_page;
        } else {
            if (wheel_y < 0) ++ui.offers_page;
            else if (wheel_y > 0 && ui.offers_page > 0) --ui.offers_page;
        }
    } else if (ui.tab == MarketScreenTab::Policies) {
        if (wheel_y < 0) ++ui.decision_page;
        else if (wheel_y > 0 && ui.decision_page > 0) --ui.decision_page;
    }
}

void handle_market_ui_click(
    MarketUiState& ui,
    MarketUiContext& ctx,
    int lx,
    int ly) noexcept {
    if (ctx.market == nullptr || ctx.econ == nullptr || ctx.selected_nation == nullptr) return;
    const std::uint8_t nid = *ctx.selected_nation;
    const auto actor_id = static_cast<std::uint16_t>(nid);

    if (in_rect(lx, ly, kBtnClose)) {
        if (ctx.close_requested != nullptr) *ctx.close_requested = true;
        return;
    }
    if (in_rect(lx, ly, kBtnTabPartners)) {
        ui.tab = MarketScreenTab::Partners;
        return;
    }
    if (in_rect(lx, ly, kBtnTabAgree)) {
        ui.tab = MarketScreenTab::Agreements;
        sync_market_ui_defaults(ui, ctx);
        return;
    }
    if (in_rect(lx, ly, kBtnTabSpot)) {
        ui.tab = MarketScreenTab::Spot;
        sync_market_ui_defaults(ui, ctx);
        return;
    }
    if (in_rect(lx, ly, kBtnTabOffers)) {
        ui.tab = MarketScreenTab::Offers;
        ui.offers_page = 0;
        ui.history_page = 0;
        return;
    }
    if (in_rect(lx, ly, kBtnTabPolicies)) {
        ui.tab = MarketScreenTab::Policies;
        ui.decision_page = 0;
        return;
    }
    if (in_rect(lx, ly, kBtnGoEconomy)) {
        if (ctx.open_economy_requested != nullptr) *ctx.open_economy_requested = true;
        return;
    }

    // Barra de depuración (solo devtools)
    if (ctx.devtools_enabled) {
        if (ctx.world != nullptr && !ctx.world->nations.empty()) {
            const std::size_t nc = ctx.world->nations.size();
            if (in_rect(lx, ly, kBtnDevPrevNat)) {
                *ctx.selected_nation = static_cast<std::uint8_t>((nid + nc - 1U) % nc);
                sync_market_ui_defaults(ui, ctx);
                return;
            }
            if (in_rect(lx, ly, kBtnDevNextNat)) {
                *ctx.selected_nation = static_cast<std::uint8_t>((nid + 1U) % nc);
                sync_market_ui_defaults(ui, ctx);
                return;
            }
        }
        if (ctx.sim != nullptr) {
            if (in_rect(lx, ly, kBtnDevStep1D)) {
                ctx.sim->step_one_day();
                set_feedback(ui, "[DEV] Avance de 1 día completado.", false);
                return;
            }
            if (in_rect(lx, ly, kBtnDevStep5D)) {
                ctx.sim->advance_by_seconds(simulation::kSecondsPerDay * 5LL);
                set_feedback(ui, "[DEV] Avance de 5 días completado.", false);
                return;
            }
        }
    }

    const auto partners = build_partner_list(ctx, nid, ui.partner_filter);
    const std::uint16_t cur_partner = ensure_valid_partner(ui, partners);
    ui.selected_partner_id = cur_partner;

    if (ui.tab == MarketScreenTab::Partners) {
        if (in_rect(lx, ly, kBtnPtFilter)) {
            ui.partner_filter = (ui.partner_filter + 1) & 3;
            ui.partner_page = 0;
            const auto flt = build_partner_list(ctx, nid, ui.partner_filter);
            ui.selected_partner_id = ensure_valid_partner(ui, flt);
            return;
        }
        if (in_rect(lx, ly, kBtnPtPrev)) {
            if (ui.partner_page > 0) --ui.partner_page;
            return;
        }
        if (in_rect(lx, ly, kBtnPtNext)) {
            ++ui.partner_page;
            return;
        }

        constexpr std::size_t kPerPage = 11U;
        const int max_p = partners.empty() ? 0 : static_cast<int>((partners.size() - 1U) / kPerPage);
        if (ui.partner_page > max_p) ui.partner_page = max_p;
        const std::size_t start = static_cast<std::size_t>(ui.partner_page) * kPerPage;
        for (std::size_t i = 0; i < kPerPage && (start + i) < partners.size(); ++i) {
            const UiRect row_r{kPtLeftX + 6, kBodyY + 42 + static_cast<int>(i) * 29, kPtLeftW - 12, 26};
            if (in_rect(lx, ly, row_r)) {
                ui.selected_partner_id = partners[start + i];
                return;
            }
        }

        if (cur_partner != economy::kInvalidTraderActorId) {
            if (in_rect(lx, ly, kBtnPtEmbargo)) {
                if (ctx.market->is_war_blocked(actor_id, cur_partner)) {
                    set_feedback(ui, "Comercio suspendido por guerra activa.", true);
                } else {
                    const bool cur = ctx.market->is_embargoed(actor_id, cur_partner);
                    const bool ok = ctx.market->set_embargo(actor_id, cur_partner, !cur);
                    set_feedback(ui, ok
                        ? (!cur ? "Embargo bilateral impuesto (contratos suspendidos)." : "Embargo bilateral levantado.")
                        : "Embargo no permitido por vínculo colonial o sanción externa.", !ok);
                }
                return;
            }
            if (in_rect(lx, ly, kBtnPtRestrict)) {
                const bool cur = ctx.market->is_restricted(actor_id, cur_partner);
                const bool ok = ctx.market->set_trade_restriction(actor_id, cur_partner, !cur);
                set_feedback(ui, ok
                    ? (!cur ? "Restricción comercial aplicada (penaliza eficiencia)." : "Restricción comercial retirada.")
                    : "No se pudo cambiar la restricción comercial.", !ok);
                return;
            }
            if (in_rect(lx, ly, kBtnPtBlockade)) {
                if (ctx.market->physical_blockade_tracking()) {
                    const std::int32_t pct_t = ctx.market->nation_blockade_pct(cur_partner);
                    const std::int32_t pct_s = ctx.market->nation_blockade_pct(actor_id);
                    char bmsg[160];
                    if (pct_t > 0 || pct_s > 0) {
                        std::snprintf(bmsg, sizeof(bmsg),
                                      "Bloqueo naval activo por flotas (socio %d%%, propio %d%%).",
                                      pct_t, pct_s);
                    } else {
                        std::snprintf(bmsg, sizeof(bmsg),
                                      "Envía buques de guerra frente a puertos enemigos para bloquear rutas.");
                    }
                    set_feedback(ui, bmsg, false);
                } else {
                    const bool cur = ctx.market->is_blockaded(actor_id, cur_partner);
                    const bool ok = ctx.market->set_maritime_blockade(actor_id, cur_partner, !cur);
                    set_feedback(ui, ok
                        ? (!cur ? "Bloqueo marítimo activado (suspende rutas navales)." : "Bloqueo marítimo levantado.")
                        : "No se pudo cambiar el bloqueo marítimo.", !ok);
                }
                return;
            }
            if (in_rect(lx, ly, kBtnPtNewAgree)) {
                ui.ag_modifying_id = 0;
                ui.tab = MarketScreenTab::Agreements;
                return;
            }
            if (in_rect(lx, ly, kBtnPtNewSpot)) {
                ui.tab = MarketScreenTab::Spot;
                return;
            }
        }
        return;
    }

    if (ui.tab == MarketScreenTab::Agreements) {
        if (in_rect(lx, ly, kBtnAgPrev)) {
            if (ui.agreements_page > 0) --ui.agreements_page;
            return;
        }
        if (in_rect(lx, ly, kBtnAgNext)) {
            ++ui.agreements_page;
            return;
        }

        // Lista de acuerdos abiertos (activos y suspendidos) propios
        std::vector<const economy::TradeAgreement*> list;
        for (const auto& ag : ctx.market->agreements()) {
            if (ag.is_open_contract() && (ag.actor_a == actor_id || ag.actor_b == actor_id)) {
                list.push_back(&ag);
            }
        }
        constexpr std::size_t kPerPage = 7U;
        const int max_p = list.empty() ? 0 : static_cast<int>((list.size() - 1U) / kPerPage);
        if (ui.agreements_page > max_p) ui.agreements_page = max_p;
        const std::size_t start = static_cast<std::size_t>(ui.agreements_page) * kPerPage;
        for (std::size_t i = 0; i < kPerPage && (start + i) < list.size(); ++i) {
            const auto* ag = list[start + i];
            const int ry = kBodyY + 34 + static_cast<int>(i) * 46;
            const UiRect b_mod {kAgLeftX + kAgLeftW - 222, ry + 24, 68, 17};
            const UiRect b_sus {kAgLeftX + kAgLeftW - 150, ry + 24, 68, 17};
            const UiRect b_can {kAgLeftX + kAgLeftW - 78,  ry + 24, 68, 17};
            if (in_rect(lx, ly, b_mod)) {
                const bool we_a = (ag->actor_a == actor_id);
                ui.selected_partner_id = we_a ? ag->actor_b : ag->actor_a;
                ui.ag_give = we_a ? ag->a_gives : ag->b_gives;
                ui.ag_receive = we_a ? ag->b_gives : ag->a_gives;
                ui.ag_frequency_days = 1;
                ui.ag_duration_days = ag->duration_days;
                ui.ag_priority = ag->priority;
                ui.ag_modifying_id = ag->agreement_id;
                set_feedback(ui, "Editando términos para renegociar contrato.", false);
                return;
            }
            if (in_rect(lx, ly, b_sus)) {
                if (ag->state == economy::ContractState::Active) {
                    const bool ok = ctx.market->suspend_trade_agreement(
                        actor_id, ag->agreement_id, economy::ContractState::SuspendedLogistics, "Pausa manual");
                    set_feedback(ui, ok ? "Acuerdo suspendido temporalmente." : "No se pudo suspender.", !ok);
                } else {
                    economy::TradeRejectReason rr = economy::TradeRejectReason::None;
                    const bool ok = ctx.market->resume_trade_agreement(actor_id, ag->agreement_id, &rr);
                    set_feedback(ui, ok ? "Acuerdo reanudado." : economy::trade_reject_reason_es(rr), !ok);
                }
                return;
            }
            if (in_rect(lx, ly, b_can)) {
                const bool ok = ctx.market->cancel_trade_agreement(actor_id, ag->agreement_id);
                if (ok && ui.ag_modifying_id == ag->agreement_id) ui.ag_modifying_id = 0;
                set_feedback(ui, ok ? "Acuerdo cancelado." : "No se pudo cancelar.", !ok);
                return;
            }
        }

        // Selector de socio en el formulario derecho
        if (!partners.empty()) {
            std::size_t idx = 0;
            for (std::size_t i = 0; i < partners.size(); ++i) {
                if (partners[i] == cur_partner) { idx = i; break; }
            }
            if (in_rect(lx, ly, kBtnAgPartPrev)) {
                ui.selected_partner_id = partners[(idx + partners.size() - 1U) % partners.size()];
                ui.ag_modifying_id = 0;
                return;
            }
            if (in_rect(lx, ly, kBtnAgPartNext)) {
                ui.selected_partner_id = partners[(idx + 1U) % partners.size()];
                ui.ag_modifying_id = 0;
                return;
            }
        }

        if (handle_bundle_editor_click(lx, ly, kAgRightX + 4, kBodyY + 54, 23, kAgRightW - 8, ui.ag_give, ui.ag_receive)) {
            return;
        }

        if (in_rect(lx, ly, kBtnAgFreq)) {
            ui.ag_frequency_days = 1;
            set_feedback(ui, "Los acuerdos recurrentes se ejecutan diariamente con el excedente neto diario.", false);
            return;
        }
        if (in_rect(lx, ly, kBtnAgDur))  { ui.ag_duration_days = next_duration(ui.ag_duration_days); return; }
        if (in_rect(lx, ly, kBtnAgPrio)) { ui.ag_priority = (ui.ag_priority % 5) + 1; return; }
        if (in_rect(lx, ly, kBtnAgAlliedAid)) {
            if (cur_partner != economy::kInvalidTraderActorId &&
                !economy::is_outmap_actor(cur_partner) &&
                ctx.diplo != nullptr &&
                ctx.diplo->are_allied(nid, static_cast<std::uint8_t>(cur_partner))) {
                ui.ag_is_allied_aid = !ui.ag_is_allied_aid;
            } else {
                ui.ag_is_allied_aid = false;
                set_feedback(ui, "La ayuda económica aliada requiere alianza activa.", true);
            }
            return;
        }
        if (in_rect(lx, ly, kBtnAgClear)) {
            ui.ag_give = {};
            ui.ag_receive = {};
            ui.ag_is_allied_aid = false;
            ui.ag_modifying_id = 0;
            set_feedback(ui, "Formulario limpiado.", false);
            return;
        }
        if (in_rect(lx, ly, kBtnAgSubmit)) {
            if (cur_partner == economy::kInvalidTraderActorId) {
                set_feedback(ui, "Selecciona un socio comercial válido.", true);
                return;
            }
            economy::TradeRejectReason rr = economy::TradeRejectReason::None;
            char reason_es[96] = {};
            std::uint64_t out_id = 0;
            bool ok = false;
            if (ui.ag_modifying_id != 0) {
                ok = ctx.market->modify_trade_agreement(
                    actor_id, ui.ag_modifying_id, ui.ag_give, ui.ag_receive,
                    1, ui.ag_duration_days, ui.ag_priority,
                    &out_id, &rr, reason_es, sizeof(reason_es));
                if (ok) ui.ag_modifying_id = 0;
            } else {
                const bool is_ally = !economy::is_outmap_actor(cur_partner) &&
                    ctx.diplo != nullptr &&
                    ctx.diplo->are_allied(nid, static_cast<std::uint8_t>(cur_partner));
                const bool aid_flag = ui.ag_is_allied_aid && is_ally;
                ok = ctx.market->propose_trade_agreement(
                    actor_id, cur_partner, ui.ag_give, ui.ag_receive,
                    1, ui.ag_duration_days, ui.ag_priority,
                    false, aid_flag, false, &out_id, &rr, reason_es, sizeof(reason_es));
            }
            set_feedback(ui, reason_es[0] != '\0' ? reason_es : (ok ? "Propuesta enviada al socio." : economy::trade_reject_reason_es(rr)), !ok);
            return;
        }
        return;
    }

    if (ui.tab == MarketScreenTab::Spot) {
        if (!partners.empty()) {
            std::size_t idx = 0;
            for (std::size_t i = 0; i < partners.size(); ++i) {
                if (partners[i] == cur_partner) { idx = i; break; }
            }
            if (in_rect(lx, ly, kBtnSpPartPrev)) {
                ui.selected_partner_id = partners[(idx + partners.size() - 1U) % partners.size()];
                return;
            }
            if (in_rect(lx, ly, kBtnSpPartNext)) {
                ui.selected_partner_id = partners[(idx + 1U) % partners.size()];
                return;
            }
        }
        if (handle_bundle_editor_click(lx, ly, kSpLeftX + 4, kBodyY + 58, 24, kSpLeftW - 8, ui.spot_give, ui.spot_receive)) {
            return;
        }
        if (in_rect(lx, ly, kBtnSpExp)) {
            ui.spot_expiration_days = next_expiration(ui.spot_expiration_days);
            return;
        }
        if (in_rect(lx, ly, kBtnSpClear)) {
            ui.spot_give = {};
            ui.spot_receive = {};
            set_feedback(ui, "Propuesta puntual limpiada.", false);
            return;
        }
        if (in_rect(lx, ly, kBtnSpSubmit)) {
            if (cur_partner == economy::kInvalidTraderActorId) {
                set_feedback(ui, "Selecciona un socio comercial válido.", true);
                return;
            }
            economy::TradeRejectReason rr = economy::TradeRejectReason::None;
            char reason_es[96] = {};
            std::uint64_t out_id = 0;
            const bool ok = ctx.market->propose_spot_exchange(
                actor_id, cur_partner, ui.spot_give, ui.spot_receive,
                ui.spot_expiration_days, false, &out_id, &rr, reason_es, sizeof(reason_es));
            set_feedback(ui, reason_es[0] != '\0' ? reason_es : (ok ? "Intercambio puntual enviado." : economy::trade_reject_reason_es(rr)), !ok);
            return;
        }
        return;
    }

    if (ui.tab == MarketScreenTab::Offers) {
        if (in_rect(lx, ly, kBtnOfSubRecv)) { ui.offers_subtab = 0; ui.offers_page = 0; return; }
        if (in_rect(lx, ly, kBtnOfSubSent)) { ui.offers_subtab = 1; ui.offers_page = 0; return; }
        if (in_rect(lx, ly, kBtnOfSubHist)) { ui.offers_subtab = 2; ui.history_page = 0; return; }
        if (in_rect(lx, ly, kBtnOfPrev)) {
            if (ui.offers_subtab == 2) { if (ui.history_page > 0) --ui.history_page; }
            else { if (ui.offers_page > 0) --ui.offers_page; }
            return;
        }
        if (in_rect(lx, ly, kBtnOfNext)) {
            if (ui.offers_subtab == 2) ++ui.history_page;
            else ++ui.offers_page;
            return;
        }

        if (ui.offers_subtab == 0 || ui.offers_subtab == 1) {
            const bool incoming = (ui.offers_subtab == 0);
            const auto list = gather_pending_entries(*ctx.market, actor_id, incoming);
            constexpr std::size_t kPerPage = 6U;
            const int max_p = list.empty() ? 0 : static_cast<int>((list.size() - 1U) / kPerPage);
            if (ui.offers_page > max_p) ui.offers_page = max_p;
            const std::size_t start = static_cast<std::size_t>(ui.offers_page) * kPerPage;
            for (std::size_t i = 0; i < kPerPage && (start + i) < list.size(); ++i) {
                const auto& e = list[start + i];
                const int ry = kBodyY + 46 + static_cast<int>(i) * 52;
                if (incoming) {
                    const UiRect b_acc{kOfX + kOfW - 186, ry + 16, 84, 22};
                    const UiRect b_rej{kOfX + kOfW - 96,  ry + 16, 84, 22};
                    if (in_rect(lx, ly, b_acc)) {
                        economy::TradeRejectReason rr = economy::TradeRejectReason::None;
                        char reason_es[96] = {};
                        const bool ok = e.is_spot
                            ? ctx.market->accept_spot_exchange(actor_id, e.id, &rr, reason_es, sizeof(reason_es))
                            : ctx.market->accept_trade_agreement(actor_id, e.id, &rr, reason_es, sizeof(reason_es));
                        set_feedback(ui, reason_es[0] != '\0' ? reason_es : (ok ? "Oferta aceptada." : economy::trade_reject_reason_es(rr)), !ok);
                        return;
                    }
                    if (in_rect(lx, ly, b_rej)) {
                        const bool ok = e.is_spot
                            ? ctx.market->reject_spot_exchange(actor_id, e.id, "Rechazada por jugador")
                            : ctx.market->reject_trade_agreement(actor_id, e.id, "Rechazada por jugador");
                        set_feedback(ui, ok ? "Oferta rechazada." : "No se pudo rechazar.", !ok);
                        return;
                    }
                } else {
                    const UiRect b_can{kOfX + kOfW - 104, ry + 16, 92, 22};
                    if (in_rect(lx, ly, b_can)) {
                        const bool ok = e.is_spot
                            ? ctx.market->cancel_spot_exchange(actor_id, e.id)
                            : ctx.market->cancel_trade_agreement(actor_id, e.id);
                        set_feedback(ui, ok ? "Propuesta retirada." : "No se pudo retirar.", !ok);
                        return;
                    }
                }
            }
        }
        return;
    }

    if (ui.tab == MarketScreenTab::Policies) {
        const auto* pol_ptr = ctx.market->trade_policy(nid);
        if (pol_ptr == nullptr) return;
        economy::DarkestHourTradePolicy pol = *pol_ptr;

        if (in_rect(lx, ly, kBtnPolAutoInit)) {
            pol.auto_initiate = !pol.auto_initiate;
            ctx.market->set_trade_policy(nid, pol);
            set_feedback(ui, pol.auto_initiate ? "Auto-iniciativa comercial activada." : "Auto-iniciativa comercial desactivada.", false);
            return;
        }
        if (in_rect(lx, ly, kBtnPolAutoResp)) {
            pol.auto_respond = !pol.auto_respond;
            ctx.market->set_trade_policy(nid, pol);
            set_feedback(ui, pol.auto_respond ? "Auto-respuesta comercial activada." : "Auto-respuesta comercial desactivada.", false);
            return;
        }
        if (in_rect(lx, ly, kBtnPolAutoCanc)) {
            pol.auto_cancel_inefficient = !pol.auto_cancel_inefficient;
            ctx.market->set_trade_policy(nid, pol);
            set_feedback(ui, pol.auto_cancel_inefficient ? "Auto-cancelación por baja eficiencia activada." : "Auto-cancelación desactivada.", false);
            return;
        }
        if (in_rect(lx, ly, kBtnPolHelpAlly)) {
            pol.help_allies = !pol.help_allies;
            ctx.market->set_trade_policy(nid, pol);
            set_feedback(ui, pol.help_allies ? "Ayuda comercial a aliados activada." : "Ayuda a aliados desactivada.", false);
            return;
        }

        // Umbrales numéricos (4 filas)
        for (int idx = 0; idx < 4; ++idx) {
            const int ry = kBodyY + 76 + idx * 21;
            const UiRect b_m{kPolLeftX + 332, ry, 28, 17};
            const UiRect b_p{kPolLeftX + 366, ry, 28, 17};
            const bool is_m = in_rect(lx, ly, b_m);
            const bool is_p = in_rect(lx, ly, b_p);
            if (!is_m && !is_p) continue;
            const int dir = is_p ? 1 : -1;
            if (idx == 0) {
                pol.critical_stock_days = std::clamp(pol.critical_stock_days + dir, 2, 15);
                if (pol.desired_stock_days < pol.critical_stock_days + 3) {
                    pol.desired_stock_days = pol.critical_stock_days + 3;
                }
            } else if (idx == 1) {
                pol.desired_stock_days = std::clamp(pol.desired_stock_days + dir * 2, pol.critical_stock_days + 3, 45);
            } else if (idx == 2) {
                pol.max_cash_spend_pct = std::clamp(pol.max_cash_spend_pct + dir * 5, 5, 50);
            } else {
                pol.min_efficiency_pct = std::clamp(pol.min_efficiency_pct + dir * 5, 25, 80);
            }
            ctx.market->set_trade_policy(nid, pol);
            return;
        }

        // Políticas individuales por los 7 recursos físicos
        for (std::size_t r = 0; r < economy::kTradableResourceCount; ++r) {
            const int ry = kBodyY + 186 + static_cast<int>(r) * 26;
            const UiRect b_mode{kPolLeftX + 86, ry + 2, 118, 19};
            if (in_rect(lx, ly, b_mode)) {
                const int next_m = (rule_mode_index(pol.rules[r]) + 1) % 5;
                const auto rid = static_cast<economy::ResourceId>(r);
                if (next_m == 0) {
                    ctx.market->set_resource_trade_rule_auto(nid, rid, true);
                    set_feedback(ui, "Política de recurso en modo automático.", false);
                } else if (next_m == 1) {
                    ctx.market->set_resource_trade_rule(nid, rid, true, false, false, false);
                    set_feedback(ui, "Regla manual: solo importar.", false);
                } else if (next_m == 2) {
                    ctx.market->set_resource_trade_rule(nid, rid, false, true, false, false);
                    set_feedback(ui, "Regla manual: solo exportar.", false);
                } else if (next_m == 3) {
                    ctx.market->set_resource_trade_rule(nid, rid, true, false, true, false);
                    set_feedback(ui, "Regla manual: acopiar reservas estratégicas.", false);
                } else {
                    ctx.market->set_resource_trade_rule(nid, rid, true, true, false, false);
                    set_feedback(ui, "Regla manual: intercambio libre.", false);
                }
                return;
            }
        }

        if (ctx.devtools_enabled && ctx.sim != nullptr && in_rect(lx, ly, kBtnPolDecRun)) {
            const auto sum = ctx.market->run_autonomous_trade_for_actor(actor_id, ctx.sim->current_time());
            char fb[128];
            std::snprintf(fb, sizeof(fb), "[DEV] Eval. comercio: prop=%d acep=%d rech=%d canc=%d",
                          sum.proposals_sent, sum.offers_accepted, sum.offers_rejected, sum.agreements_cancelled);
            set_feedback(ui, fb, false);
            return;
        }
        if (in_rect(lx, ly, kBtnPolDecPrev)) {
            if (ui.decision_page > 0) --ui.decision_page;
            return;
        }
        if (in_rect(lx, ly, kBtnPolDecNext)) {
            ++ui.decision_page;
            return;
        }
    }
}

void render_market_ui(
    SDL_Renderer* renderer,
    const MarketUiState& ui,
    const MarketUiContext& ctx,
    int ox,
    int oy,
    int mouse_lx,
    int mouse_ly) noexcept {
    if (renderer == nullptr || ctx.market == nullptr || ctx.econ == nullptr || ctx.selected_nation == nullptr) {
        return;
    }

    const std::uint8_t nid = *ctx.selected_nation;
    const auto actor_id = static_cast<std::uint16_t>(nid);
    const auto* ne = ctx.econ->nation_economy(nid);

    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    fill_rc(renderer, ox, oy + 34, kLogicalW, kLogicalH - 34, Color{8, 12, 16, 178});
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);

    const int wx = ox + kWinX;
    const int wy = oy + kWinY;
    draw_panel(renderer, wx, wy, kWinW, kWinH, true);

    // --- CABECERA ---
    fill_rc(renderer, wx + 1, wy + 2, kWinW - 2, kHeaderH - 2, kBgDeep);
    set_col(renderer, kBorder);
    SDL_RenderDrawLine(renderer, wx + 1, wy + kHeaderH, wx + kWinW - 2, wy + kHeaderH);

    draw_flag_1908(renderer, wx + 10, wy + 7, 26, 18, nid);
    draw_rc(renderer, wx + 10, wy + 7, 26, 18, kBrassDim);

    const std::int64_t cash = ctx.market->actor_money(actor_id);
    const std::int64_t trade_net_m = ctx.market->net_daily_trade_money(actor_id);
    const std::size_t pending_in =
        ctx.market->pending_agreement_count_for(actor_id) +
        ctx.market->pending_spot_count_for(actor_id);

    char title_buf[128];
    std::snprintf(title_buf, sizeof(title_buf), "COMERCIO INTERNACIONAL  —  %s",
                  ctx.market->actor_name_es(actor_id));
    draw_text(renderer, wx + 44, wy + 12, title_buf, kBrass, 404);

    draw_resource_icon(renderer, wx + 456, wy + 11, economy::ResourceId::Money);
    char cash_buf[88];
    std::snprintf(cash_buf, sizeof(cash_buf), "CAJA: %lld$  |  COMERCIO: %+lld$/d",
                  static_cast<long long>(cash), static_cast<long long>(trade_net_m));
    draw_text(renderer, wx + 472, wy + 12, cash_buf, (trade_net_m >= 0) ? kCream : kWarn, 286);

    const char* risk_es = (ne != nullptr)
        ? economy::insolvency_risk_es(ne->forecast.insolvency_risk)
        : "SOLVENTE";
    const Color risk_col = (ne == nullptr || ne->forecast.insolvency_risk == economy::InsolvencyRisk::Healthy)
        ? kGood : ((ne->forecast.insolvency_risk == economy::InsolvencyRisk::Warning) ? kWarn : kBad);
    fill_rc(renderer, wx + 762, wy + 8, 108, 16, kBgSub);
    draw_rc(renderer, wx + 762, wy + 8, 108, 16, risk_col);
    const int rtw = engine::platform::utf8_glyph_count(risk_es) * 6 - 1;
    draw_text(renderer, wx + 762 + std::max(4, (108 - rtw) / 2), wy + 13, risk_es, risk_col, 100);

    auto draw_ui_btn = [&](UiRect r, const char* lbl, bool active, Color fg, bool warn_bg = false) {
        const bool hov = (mouse_lx >= 0 && mouse_ly >= 0) && in_rect(mouse_lx, mouse_ly, r);
        draw_button_box(renderer, ox + r.x, oy + r.y, r.w, r.h, lbl, active, hov, fg, warn_bg);
    };

    draw_ui_btn(kBtnClose, "X", false, kCream);

    // --- PESTAÑAS ---
    char offers_lbl[48];
    if (pending_in > 0) {
        std::snprintf(offers_lbl, sizeof(offers_lbl), "OFERTAS (%zu)", pending_in);
    } else {
        std::snprintf(offers_lbl, sizeof(offers_lbl), "OFERTAS / HIST.");
    }
    draw_ui_btn(kBtnTabPartners, "SOCIOS", ui.tab == MarketScreenTab::Partners, kCream);
    draw_ui_btn(kBtnTabAgree, "ACUERDOS", ui.tab == MarketScreenTab::Agreements, kCream);
    draw_ui_btn(kBtnTabSpot, "PUNTUAL", ui.tab == MarketScreenTab::Spot, kCream);
    draw_ui_btn(kBtnTabOffers, offers_lbl, ui.tab == MarketScreenTab::Offers, pending_in > 0 ? kWarn : kCyan);
    draw_ui_btn(kBtnTabPolicies, "POLÍTICAS", ui.tab == MarketScreenTab::Policies, kCream);
    draw_ui_btn(kBtnGoEconomy, "ECONOMÍA", false, kBrass);

    if (ctx.tooltips != nullptr && mouse_lx >= 0 && mouse_ly >= 0) {
        if (in_rect(mouse_lx, mouse_ly, UiRect{kWinX + 762, kWinY + 8, 108, 16})) {
            ctx.tooltips->set_hover(mouse_lx, mouse_ly, build_fiscal_crisis_card(ctx.tooltips->context(), nid));
        } else if (in_rect(mouse_lx, mouse_ly, kBtnTabPartners)) {
            ctx.tooltips->set_hover_simple(mouse_lx, mouse_ly, "SOCIOS COMERCIALES", "Lista de naciones y territorios exteriores con estado de ruta, eficiencia y reservas propias.", nullptr, nullptr, nullptr, TooltipCardKind::Info);
        } else if (in_rect(mouse_lx, mouse_ly, kBtnTabAgree)) {
            ctx.tooltips->set_hover_simple(mouse_lx, mouse_ly, "ACUERDOS DIARIOS (DARKEST HOUR)", "Contratos recurrentes ejecutados cada día desde el día siguiente. Usan exclusivamente el excedente neto diario, nunca las reservas acumuladas.", nullptr, nullptr, nullptr, TooltipCardKind::Info);
        } else if (in_rect(mouse_lx, mouse_ly, kBtnTabSpot)) {
            ctx.tooltips->set_hover_simple(mouse_lx, mouse_ly, "INTERCAMBIO PUNTUAL (STOCK)", "Operación atómica independiente de entrega única: descuenta directamente del stockpile respetando la reserva crítica.", nullptr, nullptr, nullptr, TooltipCardKind::Info);
        } else if (in_rect(mouse_lx, mouse_ly, kBtnTabOffers)) {
            ctx.tooltips->set_hover_simple(mouse_lx, mouse_ly, "OFERTAS E HISTORIAL", "Gestiona propuestas entrantes, ofertas enviadas y el registro real de entregas.", nullptr, nullptr, nullptr, TooltipCardKind::Info);
        } else if (in_rect(mouse_lx, mouse_ly, kBtnTabPolicies)) {
            ctx.tooltips->set_hover_simple(mouse_lx, mouse_ly, "POLÍTICAS COMERCIALES", "Automatización de comercio, umbrales de reservas críticas y decisiones de IA.", nullptr, nullptr, nullptr, TooltipCardKind::Info);
        } else if (in_rect(mouse_lx, mouse_ly, kBtnGoEconomy)) {
            ctx.tooltips->set_hover_simple(mouse_lx, mouse_ly, "IR A ECONOMÍA", "Abre el panel de capacidad industrial, producción nacional y presupuesto.", nullptr, nullptr, nullptr, TooltipCardKind::Info);
        }
    }

    const auto partners = build_partner_list(ctx, nid, ui.partner_filter);
    const std::uint16_t cur_partner = ensure_valid_partner(ui, partners);

    if (ui.tab == MarketScreenTab::Partners) {
        draw_panel(renderer, ox + kPtLeftX,  oy + kBodyY, kPtLeftW,  kBodyH);
        draw_panel(renderer, ox + kPtRightX, oy + kBodyY, kPtRightW, kBodyH);

        constexpr std::size_t kPerPage = 11U;
        const int max_p = partners.empty() ? 0 : static_cast<int>((partners.size() - 1U) / kPerPage);
        const int page = std::clamp(ui.partner_page, 0, max_p);

        char lh[64];
        std::snprintf(lh, sizeof(lh), "SOCIOS (%zu)  Pág. %d/%d", partners.size(), page + 1, max_p + 1);
        draw_text(renderer, ox + kPtLeftX + 10, oy + kBodyY + 11, lh, kBrass, 174);
        draw_ui_btn(kBtnPtFilter, filter_label_es(ui.partner_filter), ui.partner_filter != 0, kCyan);
        draw_ui_btn(kBtnPtPrev, "<", page > 0, kCream);
        draw_ui_btn(kBtnPtNext, ">", page < max_p, kCream);

        draw_text(renderer, ox + kPtLeftX + 12, oy + kBodyY + 30,
                  "NACIÓN                       EST.     EFIC.  RUTA", kMuted, kPtLeftW - 20);

        const std::size_t start = static_cast<std::size_t>(page) * kPerPage;
        for (std::size_t i = 0; i < kPerPage && (start + i) < partners.size(); ++i) {
            const std::uint16_t pid = partners[start + i];
            const int ry = kBodyY + 42 + static_cast<int>(i) * 29;
            const bool sel = (pid == cur_partner);
            fill_rc(renderer, ox + kPtLeftX + 6, oy + ry, kPtLeftW - 12, 26, sel ? Color{38, 56, 62, 255} : ((i % 2 == 0) ? kBgSub : kBgRowAlt));
            draw_rc(renderer, ox + kPtLeftX + 6, oy + ry, kPtLeftW - 12, 26, sel ? kBrass : kBorder);

            if (!economy::is_outmap_actor(pid)) {
                draw_flag_1908(renderer, ox + kPtLeftX + 11, oy + ry + 6, 20, 14, static_cast<std::uint8_t>(pid));
            } else {
                fill_rc(renderer, ox + kPtLeftX + 11, oy + ry + 6, 20, 14, Color{42, 54, 68, 255});
                draw_rc(renderer, ox + kPtLeftX + 11, oy + ry + 6, 20, 14, kCyan);
                draw_text(renderer, ox + kPtLeftX + 14, oy + ry + 9, "EX", kCyan, 16);
            }
            draw_text(renderer, ox + kPtLeftX + 36, oy + ry + 9, ctx.market->actor_name_es(pid), kCream, 146);

            Color st_col = kMuted;
            const char* st = partner_status_es(ctx, nid, pid, st_col);
            draw_text(renderer, ox + kPtLeftX + 186, oy + ry + 9, st, st_col, 50);

            const auto ef = ctx.market->compute_trade_efficiency_detail(actor_id, pid);
            char efb[16];
            std::snprintf(efb, sizeof(efb), "%d%%", static_cast<int>(ef.total_pct));
            const Color ef_col = ef.route_viable ? (ef.total_pct >= 75 ? kGood : (ef.total_pct >= 45 ? kWarn : kBad)) : kBad;
            draw_text(renderer, ox + kPtLeftX + 240, oy + ry + 9, efb, ef_col, 38);
            draw_text(renderer, ox + kPtLeftX + 282, oy + ry + 9, economy::trade_route_kind_es(ef.route_kind), kMuted, 144);
            if (ctx.tooltips != nullptr && in_rect(mouse_lx, mouse_ly, UiRect{kPtLeftX + 6, ry, kPtLeftW - 12, 26})) {
                ctx.tooltips->set_hover(mouse_lx, mouse_ly, build_market_efficiency_card(ctx.tooltips->context(), nid, pid));
            }
        }

        // Panel derecho: detalle del socio + resumen de reservas propias
        if (cur_partner != economy::kInvalidTraderActorId) {
            const auto ef = ctx.market->compute_trade_efficiency_detail(actor_id, cur_partner);
            const bool is_om = economy::is_outmap_actor(cur_partner);
            Color st_col = kMuted;
            const char* st = partner_status_es(ctx, nid, cur_partner, st_col);

            char ph[96];
            std::snprintf(ph, sizeof(ph), "%s  [%s]", ctx.market->actor_name_es(cur_partner), st);
            draw_text(renderer, ox + kPtRightX + 10, oy + kBodyY + 10, ph, kBrass, kPtRightW - 20);

            char route_ln[120];
            std::snprintf(route_ln, sizeof(route_ln), "Tipo: %s  |  Ruta: %s  |  Restricción: %s",
                          is_om ? "País Exterior (Outmap)" : "En Mapa",
                          economy::trade_route_kind_es(ef.route_kind),
                          economy::trade_restriction_es(ef.restriction));
            draw_text(renderer, ox + kPtRightX + 10, oy + kBodyY + 28, route_ln, kCream, kPtRightW - 20);

            char ef_ln[128];
            std::snprintf(ef_ln, sizeof(ef_ln),
                          "Eficiencia de ruta: %d%%  (%s — pasa el cursor para desglose)",
                          ef.total_pct, ef.route_viable ? "Activa" : "Bloqueada");
            draw_text(renderer, ox + kPtRightX + 10, oy + kBodyY + 46, ef_ln,
                      ef.route_viable ? (ef.total_pct >= 65 ? kGood : kWarn) : kBad, kPtRightW - 20);
            if (ctx.tooltips != nullptr && in_rect(mouse_lx, mouse_ly, UiRect{kPtRightX + 8, kBodyY + 42, kPtRightW - 16, 18})) {
                ctx.tooltips->set_hover(mouse_lx, mouse_ly, build_market_efficiency_card(ctx.tooltips->context(), nid, cur_partner));
            }

            if (ef.reason_es[0] != '\0') {
                draw_text(renderer, ox + kPtRightX + 10, oy + kBodyY + 62, ef.reason_es, kMuted, kPtRightW - 20);
            }

            const std::string p_sur = "Excedentes: " + actor_surpluses_line(*ctx.market, cur_partner, true);
            const std::string p_def = "Necesidades: " + actor_surpluses_line(*ctx.market, cur_partner, false);
            draw_text(renderer, ox + kPtRightX + 10, oy + kBodyY + 80, p_sur.c_str(), kGood, kPtRightW - 20);
            draw_text(renderer, ox + kPtRightX + 10, oy + kBodyY + 96, p_def.c_str(), kWarn, kPtRightW - 20);

            char pc_ln[112];
            if (can_inspect_partner_private(ctx, nid, cur_partner)) {
                std::snprintf(pc_ln, sizeof(pc_ln), "Tesoro del socio: %lld$  |  Acuerdos totales: %zu",
                              static_cast<long long>(ctx.market->actor_money(cur_partner)),
                              ctx.market->active_agreement_count_for(cur_partner));
            } else {
                std::size_t bilateral_ag = 0U;
                for (const auto& ag : ctx.market->agreements()) {
                    if (ag.is_open_contract() &&
                        ((ag.actor_a == actor_id && ag.actor_b == cur_partner) ||
                         (ag.actor_b == actor_id && ag.actor_a == cur_partner))) {
                        ++bilateral_ag;
                    }
                }
                std::snprintf(pc_ln, sizeof(pc_ln), "Acuerdos bilaterales: %zu  |  Fiabilidad mutua: %d%%",
                              bilateral_ag, ctx.market->pair_reliability_pct(actor_id, cur_partner));
            }
            draw_text(renderer, ox + kPtRightX + 10, oy + kBodyY + 112, pc_ln, kCream, kPtRightW - 20);

            const bool emb = ctx.market->is_embargoed(actor_id, cur_partner);
            const bool rst = ctx.market->is_restricted(actor_id, cur_partner);
            const bool blk = ctx.market->is_blockaded(actor_id, cur_partner);
            const bool phys_blk = ctx.market->physical_blockade_tracking();
            const std::int32_t blk_pct = phys_blk
                ? std::max(ctx.market->nation_blockade_pct(actor_id), ctx.market->nation_blockade_pct(cur_partner))
                : 0;
            char blk_lbl[40];
            if (phys_blk) {
                if (blk_pct > 0) std::snprintf(blk_lbl, sizeof(blk_lbl), "BLOQ. %d%%", blk_pct);
                else std::snprintf(blk_lbl, sizeof(blk_lbl), "SIN BLOQ.");
            } else {
                std::snprintf(blk_lbl, sizeof(blk_lbl), "%s", blk ? "QUITAR BLOQUEO" : "BLOQ. MARÍTIMO");
            }
            draw_ui_btn(kBtnPtEmbargo,  emb ? "QUITAR EMBARGO" : "EMBARGO BILAT.", emb, emb ? kCream : kBad, emb);
            draw_ui_btn(kBtnPtRestrict, rst ? "QUITAR RESTR." : "RESTRICCIÓN",     rst, rst ? kCream : kWarn, rst);
            draw_ui_btn(kBtnPtBlockade, blk_lbl, blk, blk ? kBad : (phys_blk ? kMuted : kWarn), blk);
            draw_ui_btn(kBtnPtNewAgree, "PROPONER ACUERDO", false, kGood);
            draw_ui_btn(kBtnPtNewSpot,  "INTERCAMBIO PUNTUAL", false, kCyan);

            if (ctx.tooltips != nullptr && mouse_lx >= 0 && mouse_ly >= 0) {
                if (in_rect(mouse_lx, mouse_ly, kBtnPtEmbargo)) {
                    TooltipCard tc;
                    tc.reset(TooltipCardKind::Action, emb ? "LEVANTAR EMBARGO" : "EMBARGO BILATERAL", emb ? "ACTIVO" : "INACTIVO");
                    tc.add_wrap("Corta todo comercio bilateral y suspende los contratos vigentes con este socio.", TooltipTone::Muted);
                    tc.add_concept_link("Embargo", ConceptId::TradeEmbargo);
                    tc.add_concept_link("Eficiencia", ConceptId::TradeEfficiency);
                    ctx.tooltips->set_hover(mouse_lx, mouse_ly, tc);
                } else if (in_rect(mouse_lx, mouse_ly, kBtnPtRestrict)) {
                    TooltipCard tc;
                    tc.reset(TooltipCardKind::Action, rst ? "QUITAR RESTRICCIÓN" : "RESTRICCIÓN COMERCIAL", rst ? "ACTIVA" : "INACTIVA");
                    tc.add_wrap("Aplica aranceles y controles aduaneros que penalizan la eficiencia de la ruta sin romper acuerdos.", TooltipTone::Muted);
                    tc.add_concept_link("Eficiencia", ConceptId::TradeEfficiency);
                    ctx.tooltips->set_hover(mouse_lx, mouse_ly, tc);
                } else if (in_rect(mouse_lx, mouse_ly, kBtnPtBlockade)) {
                    TooltipCard tc;
                    if (phys_blk) {
                        tc.reset(TooltipCardKind::Info, "BLOQUEO NAVAL FÍSICO", blk_pct > 0 ? "ACTIVO POR FLOTAS" : "SIN BARCOS EN PUERTO");
                        tc.add_wrap("Las rutas marítimas solo se bloquean situando buques de guerra (submarino, crucero o acorazado) junto a los puertos enemigos.", TooltipTone::Muted);
                        char pbuf[64];
                        std::snprintf(pbuf, sizeof(pbuf), "Socio: %d%%  |  Propio: %d%%",
                                      ctx.market->nation_blockade_pct(cur_partner),
                                      ctx.market->nation_blockade_pct(actor_id));
                        tc.add_pair("Puertos bloqueados:", pbuf, blk_pct > 0 ? TooltipTone::Bad : TooltipTone::Good);
                    } else {
                        tc.reset(TooltipCardKind::Action, blk ? "LEVANTAR BLOQUEO" : "BLOQUEO MARÍTIMO", blk ? "ACTIVO" : "INACTIVO");
                        tc.add_wrap("Interrumpe el tráfico naval comercial hacia el socio, afectando gravemente rutas costeras o exteriores.", TooltipTone::Muted);
                    }
                    tc.add_concept_link("Bloqueo naval", ConceptId::NavalBlockade);
                    tc.add_concept_link("Puerto", ConceptId::Harbor);
                    ctx.tooltips->set_hover(mouse_lx, mouse_ly, tc);
                }
            }
        }

        // Tabla inferior: flujo diario comercializable (Darkest Hour) y reservas independientes
        set_col(renderer, kBorder);
        SDL_RenderDrawLine(renderer, ox + kPtRightX + 10, oy + kBodyY + 190, ox + kPtRightX + kPtRightW - 10, oy + kBodyY + 190);
        draw_text(renderer, ox + kPtRightX + 10, oy + kBodyY + 198,
                  "FLUJO DIARIO COMERCIALIZABLE Y RESERVAS INDEPENDIENTES", kBrass, kPtRightW - 20);
        draw_text(renderer, ox + kPtRightX + 12,  oy + kBodyY + 214, "REC.",   kMuted, 48);
        draw_text(renderer, ox + kPtRightX + 79,  oy + kBodyY + 214, "PROD",   kMuted, 42);
        draw_text(renderer, ox + kPtRightX + 122, oy + kBodyY + 214, "CONS",   kMuted, 42);
        draw_text(renderer, ox + kPtRightX + 165, oy + kBodyY + 214, "EXP/D",  kMuted, 42);
        draw_text(renderer, ox + kPtRightX + 208, oy + kBodyY + 214, "IMP/D",  kMuted, 42);
        draw_text(renderer, ox + kPtRightX + 251, oy + kBodyY + 214, "EXC/D",  kMuted, 46);
        draw_text(renderer, ox + kPtRightX + 298, oy + kBodyY + 214, "NETO/D", kMuted, 48);
        draw_text(renderer, ox + kPtRightX + 347, oy + kBodyY + 214, "STOCK",  kMuted, 48);
        draw_text(renderer, ox + kPtRightX + 396, oy + kBodyY + 214, "CRÍT",   kMuted, 40);

        for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
            const auto rid = static_cast<economy::ResourceId>(r);
            const int ry = oy + kBodyY + 228 + static_cast<int>(r) * 17;
            fill_rc(renderer, ox + kPtRightX + 8, ry, kPtRightW - 16, 15, (r % 2 == 0) ? kBgSub : kBgRowAlt);
            draw_resource_icon(renderer, ox + kPtRightX + 11, ry + 2, rid);
            draw_text(renderer, ox + kPtRightX + 25, ry + 4, economy::resource_name_es(rid), kCream, 52);

            const std::int64_t prod = (ne != nullptr)
                ? ((rid == economy::ResourceId::Money) ? ne->income : ne->resources[r].production)
                : 0;
            const std::int64_t cons = (ne != nullptr)
                ? ((rid == economy::ResourceId::Money) ? ne->expenses : ne->resources[r].consumption)
                : 0;
            const std::int64_t comm_exp = ctx.market->committed_daily_export(actor_id, rid, false);
            const std::int64_t comm_imp = ctx.market->committed_daily_import(actor_id, rid);
            const std::int64_t avail = ctx.market->available_daily_export_surplus(actor_id, rid);
            const std::int64_t net_total = ctx.market->actor_daily_net_before_trade(actor_id, rid) +
                                           ctx.market->net_daily_trade_flow(actor_id, rid);
            const std::int64_t stk = ctx.market->actor_stock(actor_id, rid);
            const std::int64_t crit = ctx.market->actor_critical_reserve(actor_id, rid);

            char bp[16], bc[16], be[16], bi[16], ba[16], bn[16], bs[16], bcr[16];
            std::snprintf(bp,  sizeof(bp),  "%lld",  static_cast<long long>(prod));
            std::snprintf(bc,  sizeof(bc),  "%lld",  static_cast<long long>(cons));
            std::snprintf(be,  sizeof(be),  "%lld",  static_cast<long long>(comm_exp));
            std::snprintf(bi,  sizeof(bi),  "%lld",  static_cast<long long>(comm_imp));
            std::snprintf(ba,  sizeof(ba),  "%lld",  static_cast<long long>(avail));
            std::snprintf(bn,  sizeof(bn),  "%+lld", static_cast<long long>(net_total));
            std::snprintf(bs,  sizeof(bs),  "%lld",  static_cast<long long>(stk));
            std::snprintf(bcr, sizeof(bcr), "%lld",  static_cast<long long>(crit));

            draw_text(renderer, ox + kPtRightX + 79,  ry + 4, bp,  kCream, 42);
            draw_text(renderer, ox + kPtRightX + 122, ry + 4, bc,  kMuted, 42);
            draw_text(renderer, ox + kPtRightX + 165, ry + 4, be,  (comm_exp > 0) ? kWarn : kMuted, 42);
            draw_text(renderer, ox + kPtRightX + 208, ry + 4, bi,  (comm_imp > 0) ? kCyan : kMuted, 42);
            draw_text(renderer, ox + kPtRightX + 251, ry + 4, ba,  (avail > 0) ? kGood : kMuted, 46);
            draw_text(renderer, ox + kPtRightX + 298, ry + 4, bn,  (net_total >= 0) ? kGood : kBad, 48);
            draw_text(renderer, ox + kPtRightX + 347, ry + 4, bs,  (stk < crit) ? kBad : kCream, 48);
            draw_text(renderer, ox + kPtRightX + 396, ry + 4, bcr, kMuted, 40);
            if (ctx.tooltips != nullptr && in_rect(mouse_lx, mouse_ly, UiRect{kPtRightX + 8, kBodyY + 228 + static_cast<int>(r) * 17, kPtRightW - 16, 15})) {
                TooltipCard tc = build_resource_card(ctx.tooltips->context(), nid, rid);
                tc.add_concept_link("Reserva crítica", ConceptId::CriticalReserve);
                ctx.tooltips->set_hover(mouse_lx, mouse_ly, tc);
            }
        }
    } else if (ui.tab == MarketScreenTab::Agreements) {
        draw_panel(renderer, ox + kAgLeftX,  oy + kBodyY, kAgLeftW,  kBodyH);
        draw_panel(renderer, ox + kAgRightX, oy + kBodyY, kAgRightW, kBodyH);

        std::vector<const economy::TradeAgreement*> list;
        for (const auto& ag : ctx.market->agreements()) {
            if (ag.is_open_contract() && (ag.actor_a == actor_id || ag.actor_b == actor_id)) {
                list.push_back(&ag);
            }
        }
        constexpr std::size_t kPerPage = 7U;
        const int max_p = list.empty() ? 0 : static_cast<int>((list.size() - 1U) / kPerPage);
        const int page = std::clamp(ui.agreements_page, 0, max_p);

        char hdr[96];
        std::snprintf(hdr, sizeof(hdr), "ACUERDOS PERMANENTES (%zu/%u)  Pág. %d/%d",
                      list.size(),
                      static_cast<unsigned>(ctx.market->config().max_agreements_per_actor),
                      page + 1, max_p + 1);
        draw_text(renderer, ox + kAgLeftX + 10, oy + kBodyY + 10, hdr, kBrass, 320);
        draw_ui_btn(kBtnAgPrev, "<", page > 0, kCream);
        draw_ui_btn(kBtnAgNext, ">", page < max_p, kCream);

        const std::size_t start = static_cast<std::size_t>(page) * kPerPage;
        for (std::size_t i = 0; i < kPerPage && (start + i) < list.size(); ++i) {
            const auto* ag = list[start + i];
            const int ry = kBodyY + 34 + static_cast<int>(i) * 46;
            fill_rc(renderer, ox + kAgLeftX + 8, oy + ry, kAgLeftW - 16, 43, (i % 2 == 0) ? kBgSub : kBgRowAlt);
            const Color bd = (ag->state == economy::ContractState::Active) ? kGood : kWarn;
            draw_rc(renderer, ox + kAgLeftX + 8, oy + ry, kAgLeftW - 16, 43, bd);

            const bool we_a = (ag->actor_a == actor_id);
            const std::uint16_t pid = we_a ? ag->actor_b : ag->actor_a;
            char give_s[96], recv_s[96], line1[160], line2[160];
            format_bundle_compact(we_a ? ag->a_gives : ag->b_gives, give_s, sizeof(give_s));
            format_bundle_compact(we_a ? ag->b_gives : ag->a_gives, recv_s, sizeof(recv_s));

            std::snprintf(line1, sizeof(line1), "#%llu %s  [%s]  Ef:%d%%  P:%d  DIARIO",
                          static_cast<unsigned long long>(ag->agreement_id),
                          ctx.market->actor_name_es(pid),
                          economy::contract_state_es(ag->state),
                          ag->efficiency_pct, ag->priority);
            std::snprintf(line2, sizeof(line2), "Das/d: %s  |  Recibes/d: %s", give_s, recv_s);

            draw_text(renderer, ox + kAgLeftX + 14, oy + ry + 5, line1, kCream, kAgLeftW - 28);
            draw_text(renderer, ox + kAgLeftX + 14, oy + ry + 16, line2, kCyan, kAgLeftW - 28);

            char d_stat[64];
            std::snprintf(d_stat, sizeof(d_stat), "Entr:%u Fall:%u", ag->cycles_settled, ag->cycles_missed);
            draw_text(renderer, ox + kAgLeftX + 14, oy + ry + 29, d_stat, kMuted, 196);

            draw_ui_btn(UiRect{kAgLeftX + kAgLeftW - 222, ry + 24, 68, 17}, "MODIFICAR", false, kCyan);
            draw_ui_btn(UiRect{kAgLeftX + kAgLeftW - 150, ry + 24, 68, 17},
                        ag->state == economy::ContractState::Active ? "PAUSAR" : "REANUDAR",
                        false, kWarn);
            draw_ui_btn(UiRect{kAgLeftX + kAgLeftW - 78, ry + 24, 68, 17}, "CANCELAR", false, kBad, true);
        }
        if (list.empty()) {
            draw_text(renderer, ox + kAgLeftX + 16, oy + kBodyY + 80,
                      "Sin acuerdos permanentes aún. Usa el panel derecho.", kMuted, kAgLeftW - 32);
        }

        // Panel derecho: formulario multi-recurso
        char ft[96];
        if (ui.ag_modifying_id != 0) {
            std::snprintf(ft, sizeof(ft), "RENEGOCIAR ACUERDO #%llu", static_cast<unsigned long long>(ui.ag_modifying_id));
        } else {
            std::snprintf(ft, sizeof(ft), "NUEVO ACUERDO PERMANENTE (TRUEQUE O DINERO)");
        }
        draw_text(renderer, ox + kAgRightX + 10, oy + kBodyY + 10, ft, ui.ag_modifying_id != 0 ? kCyan : kBrass, kAgRightW - 20);

        draw_ui_btn(kBtnAgPartPrev, "<", true, kCream);
        fill_rc(renderer, ox + kAgRightX + 42, oy + kBodyY + 28, 350, 20, kBgDeep);
        draw_rc(renderer, ox + kAgRightX + 42, oy + kBodyY + 28, 350, 20, kBorder);
        if (cur_partner != economy::kInvalidTraderActorId) {
            const auto ef = ctx.market->compute_trade_efficiency_detail(actor_id, cur_partner);
            char ps[112];
            std::snprintf(ps, sizeof(ps), "%s  |  Ef:%d%% (%s)",
                          ctx.market->actor_name_es(cur_partner), ef.total_pct, economy::trade_route_kind_es(ef.route_kind));
            draw_text(renderer, ox + kAgRightX + 48, oy + kBodyY + 34, ps, ef.route_viable ? kCream : kBad, 338);
        }
        draw_ui_btn(kBtnAgPartNext, ">", true, kCream);

        draw_bundle_editor(renderer, ox, oy, kAgRightX + 4, kBodyY + 54, 23, kAgRightW - 8,
                           ui.ag_give, ui.ag_receive, mouse_lx, mouse_ly,
                           "YO ENTREGO", "SOCIO ENTREGA");

        char db[40], pb[40];
        if (ui.ag_duration_days == 0) std::snprintf(db, sizeof(db), "DUR: Indefinida");
        else std::snprintf(db, sizeof(db), "DUR: %d días", ui.ag_duration_days);
        std::snprintf(pb, sizeof(pb), "PRIORIDAD: %d/5", ui.ag_priority);
        draw_ui_btn(kBtnAgFreq, "EJEC: DIARIA (flujo)", true, kBrass);
        draw_ui_btn(kBtnAgDur,  db, false, kCream);
        draw_ui_btn(kBtnAgPrio, pb, false, kCyan);
        if (ctx.tooltips != nullptr && mouse_lx >= 0 && mouse_ly >= 0 && in_rect(mouse_lx, mouse_ly, kBtnAgFreq)) {
            ctx.tooltips->set_hover_simple(
                mouse_lx, mouse_ly,
                "EJECUCIÓN DIARIA (DARKEST HOUR)",
                "Los acuerdos recurrentes se ejecutan cada día usando exclusivamente el excedente neto diario. La reserva acumulada (stockpile) es independiente y solo respalda intercambios puntuales.",
                nullptr, nullptr, nullptr, TooltipCardKind::Info);
        }

        if (cur_partner != economy::kInvalidTraderActorId) {
            const auto ev = ctx.market->evaluate_proposal(
                cur_partner, actor_id, ui.ag_receive, ui.ag_give, true, 1);
            char ev_ln[120];
            std::snprintf(ev_ln, sizeof(ev_ln), "Estimación socio: %s (punt.%+d) | %s",
                          ev.acceptable ? "FAVORABLE" : "RIESGO DE RECHAZO", ev.score, ev.reason_es);
            draw_text(renderer, ox + kAgRightX + 10, oy + kBodyY + 286, ev_ln,
                      ev.acceptable ? kGood : kWarn, kAgRightW - 20);
        }
        draw_text(renderer, ox + kAgRightX + 10, oy + kBodyY + 301,
                  "Usa excedente diario (nunca reservas).", kMuted, 276);
        const bool partner_is_ally = (cur_partner != economy::kInvalidTraderActorId) &&
            !economy::is_outmap_actor(cur_partner) && ctx.diplo != nullptr &&
            ctx.diplo->are_allied(nid, static_cast<std::uint8_t>(cur_partner));
        draw_ui_btn(kBtnAgAlliedAid,
                    (ui.ag_is_allied_aid && partner_is_ally) ? "AYUDA ALIADA: SÍ" : "AYUDA ALIADA: NO",
                    ui.ag_is_allied_aid && partner_is_ally,
                    partner_is_ally ? kGood : kMuted);

        draw_ui_btn(kBtnAgClear, "LIMPIAR", false, kMuted);
        draw_ui_btn(kBtnAgSubmit,
                    ui.ag_modifying_id != 0 ? "ENVIAR MODIFICACIÓN" : "ENVIAR PROPUESTA DE ACUERDO",
                    true, kGood);
    } else if (ui.tab == MarketScreenTab::Spot) {
        draw_panel(renderer, ox + kSpLeftX,  oy + kBodyY, kSpLeftW,  kBodyH);
        draw_panel(renderer, ox + kSpRightX, oy + kBodyY, kSpRightW, kBodyH);

        draw_text(renderer, ox + kSpLeftX + 10, oy + kBodyY + 10,
                  "INTERCAMBIO PUNTUAL ATÓMICO (SIN TRANSFERENCIAS PARCIALES)", kBrass, kSpLeftW - 20);

        draw_ui_btn(kBtnSpPartPrev, "<", true, kCream);
        fill_rc(renderer, ox + kSpLeftX + 42, oy + kBodyY + 30, 400, 20, kBgDeep);
        draw_rc(renderer, ox + kSpLeftX + 42, oy + kBodyY + 30, 400, 20, kBorder);
        if (cur_partner != economy::kInvalidTraderActorId) {
            const auto ef = ctx.market->compute_trade_efficiency_detail(actor_id, cur_partner);
            char ps[112];
            std::snprintf(ps, sizeof(ps), "%s  |  Ef:%d%% (%s)  |  %s",
                          ctx.market->actor_name_es(cur_partner), ef.total_pct,
                          economy::trade_route_kind_es(ef.route_kind),
                          economy::trade_restriction_es(ef.restriction));
            draw_text(renderer, ox + kSpLeftX + 48, oy + kBodyY + 36, ps, ef.route_viable ? kCream : kBad, 388);
        }
        draw_ui_btn(kBtnSpPartNext, ">", true, kCream);

        draw_bundle_editor(renderer, ox, oy, kSpLeftX + 4, kBodyY + 58, 24, kSpLeftW - 8,
                           ui.spot_give, ui.spot_receive, mouse_lx, mouse_ly,
                           "YO ENTREGO", "SOCIO ENTREGA");

        char exp_lbl[48];
        std::snprintf(exp_lbl, sizeof(exp_lbl), "CADUCA: %d días", ui.spot_expiration_days);
        draw_ui_btn(kBtnSpExp, exp_lbl, false, kCream);
        draw_text(renderer, ox + kSpLeftX + 168, oy + kBodyY + 272,
                  "Operación atómica: ambas reservas se validan al confirmar.", kMuted, 306);

        draw_ui_btn(kBtnSpClear, "LIMPIAR", false, kMuted);
        draw_ui_btn(kBtnSpSubmit, "ENVIAR OFERTA DE INTERCAMBIO PUNTUAL", true, kCyan);

        // Panel derecho: resumen comparativo y evaluación
        draw_text(renderer, ox + kSpRightX + 10, oy + kBodyY + 10, "VERIFICACIÓN Y RESERVAS", kBrass, kSpRightW - 20);
        char gs[128], rs[128];
        format_bundle_compact(ui.spot_give, gs, sizeof(gs));
        format_bundle_compact(ui.spot_receive, rs, sizeof(rs));
        draw_text(renderer, ox + kSpRightX + 10, oy + kBodyY + 32, "Entrega propia:", kMuted, 120);
        draw_text(renderer, ox + kSpRightX + 10, oy + kBodyY + 46, gs, kWarn, kSpRightW - 20);
        draw_text(renderer, ox + kSpRightX + 10, oy + kBodyY + 66, "Contraprestación solicitada:", kMuted, 220);
        draw_text(renderer, ox + kSpRightX + 10, oy + kBodyY + 80, rs, kGood, kSpRightW - 20);

        draw_text(renderer, ox + kSpRightX + 10, oy + kBodyY + 108,
                  "RECURSO      TU STOCK   CRÍTICO   SOCIO", kMuted, kSpRightW - 20);
        for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
            const auto rid = static_cast<economy::ResourceId>(r);
            const int ry = oy + kBodyY + 124 + static_cast<int>(r) * 20;
            fill_rc(renderer, ox + kSpRightX + 8, ry, kSpRightW - 16, 18, (r % 2 == 0) ? kBgSub : kBgRowAlt);
            draw_resource_icon(renderer, ox + kSpRightX + 11, ry + 4, rid);
            draw_text(renderer, ox + kSpRightX + 25, ry + 5, economy::resource_name_es(rid), kCream, 58);

            const std::int64_t my_s = ctx.market->actor_stock(actor_id, rid);
            const std::int64_t my_c = ctx.market->actor_critical_reserve(actor_id, rid);
            const bool can_see_p = can_inspect_partner_private(ctx, nid, cur_partner);
            const std::int64_t p_s = (cur_partner != economy::kInvalidTraderActorId && can_see_p)
                ? ctx.market->actor_stock(cur_partner, rid) : -1;
            char b1[20], b2[20], b3[20];
            std::snprintf(b1, sizeof(b1), "%lld", static_cast<long long>(my_s));
            std::snprintf(b2, sizeof(b2), "%lld", static_cast<long long>(my_c));
            if (p_s >= 0) std::snprintf(b3, sizeof(b3), "%lld", static_cast<long long>(p_s));
            else std::snprintf(b3, sizeof(b3), "?");
            const bool shortage_me = (ui.spot_give.amounts[r] > my_s);
            const bool shortage_p = (p_s >= 0) && (ui.spot_receive.amounts[r] > p_s);
            draw_text(renderer, ox + kSpRightX + 92,  ry + 5, b1, shortage_me ? kBad : kCream, 64);
            draw_text(renderer, ox + kSpRightX + 168, ry + 5, b2, kMuted, 56);
            draw_text(renderer, ox + kSpRightX + 236, ry + 5, b3, shortage_p ? kBad : (p_s >= 0 ? kGood : kMuted), 68);
        }

        if (cur_partner != economy::kInvalidTraderActorId) {
            const auto ev = ctx.market->evaluate_proposal(
                cur_partner, actor_id, ui.spot_receive, ui.spot_give, false, 1);
            char el[120];
            std::snprintf(el, sizeof(el), "Evaluación socio: %s (%+d)",
                          ev.acceptable ? "FAVORABLE" : "PUEDE RECHAZAR", ev.score);
            draw_text(renderer, ox + kSpRightX + 10, oy + kBodyY + 298, el, ev.acceptable ? kGood : kWarn, kSpRightW - 20);
            draw_text(renderer, ox + kSpRightX + 10, oy + kBodyY + 314, ev.reason_es, kMuted, kSpRightW - 20);
        }
        draw_text(renderer, ox + kSpRightX + 10, oy + kBodyY + 334,
                  "La cesión de provincias se gestiona en Diplomacia.", kCyan, kSpRightW - 20);
    } else if (ui.tab == MarketScreenTab::Offers) {
        draw_panel(renderer, ox + kOfX, oy + kBodyY, kOfW, kBodyH);

        const auto recv_list = gather_pending_entries(*ctx.market, actor_id, true);
        const auto sent_list = gather_pending_entries(*ctx.market, actor_id, false);
        char sub0[40], sub1[40];
        std::snprintf(sub0, sizeof(sub0), "RECIBIDAS (%zu)", recv_list.size());
        std::snprintf(sub1, sizeof(sub1), "ENVIADAS (%zu)", sent_list.size());
        draw_ui_btn(kBtnOfSubRecv, sub0, ui.offers_subtab == 0, recv_list.empty() ? kCream : kWarn);
        draw_ui_btn(kBtnOfSubSent, sub1, ui.offers_subtab == 1, kCream);
        draw_ui_btn(kBtnOfSubHist, "HISTORIAL DE ENTREGAS", ui.offers_subtab == 2, kCyan);

        if (ui.offers_subtab == 0 || ui.offers_subtab == 1) {
            const bool incoming = (ui.offers_subtab == 0);
            const auto& list = incoming ? recv_list : sent_list;
            constexpr std::size_t kPerPage = 6U;
            const int max_p = list.empty() ? 0 : static_cast<int>((list.size() - 1U) / kPerPage);
            const int page = std::clamp(ui.offers_page, 0, max_p);
            draw_ui_btn(kBtnOfPrev, "<", page > 0, kCream);
            draw_ui_btn(kBtnOfNext, ">", page < max_p, kCream);

            const std::size_t start = static_cast<std::size_t>(page) * kPerPage;
            for (std::size_t i = 0; i < kPerPage && (start + i) < list.size(); ++i) {
                const auto& e = list[start + i];
                const int ry = kBodyY + 46 + static_cast<int>(i) * 52;
                fill_rc(renderer, ox + kOfX + 10, oy + ry, kOfW - 20, 47, (i % 2 == 0) ? kBgSub : kBgRowAlt);
                draw_rc(renderer, ox + kOfX + 10, oy + ry, kOfW - 20, 47, e.is_spot ? kCyan : kBrassDim);

                char gs[112], rs[112], hln[160], bln[200];
                format_bundle_compact(e.we_give, gs, sizeof(gs));
                format_bundle_compact(e.we_receive, rs, sizeof(rs));
                if (e.is_spot) {
                    std::snprintf(hln, sizeof(hln), "[PUNTUAL #%llu]  Socio: %s  |  Eficiencia: %d%%  (Atómico)",
                                  static_cast<unsigned long long>(e.id),
                                  ctx.market->actor_name_es(e.partner), e.efficiency_pct);
                } else {
                    std::snprintf(hln, sizeof(hln), "[%s #%llu]  Socio: %s  |  DIARIO  |  Dur:%dd  |  Ef:%d%%",
                                  e.supersedes_id != 0 ? "MODIFICACIÓN" : "PERMANENTE",
                                  static_cast<unsigned long long>(e.id),
                                  ctx.market->actor_name_es(e.partner),
                                  e.duration_days, e.efficiency_pct);
                }
                std::snprintf(bln, sizeof(bln), "ENTREGAS: %s   <-->   RECIBES: %s", gs, rs);

                draw_text(renderer, ox + kOfX + 18, oy + ry + 8, hln, kBrass, kOfW - 220);
                draw_text(renderer, ox + kOfX + 18, oy + ry + 26, bln, kCream, kOfW - 220);

                if (incoming) {
                    draw_ui_btn(UiRect{kOfX + kOfW - 186, ry + 16, 84, 22}, "ACEPTAR", false, kGood);
                    draw_ui_btn(UiRect{kOfX + kOfW - 96,  ry + 16, 84, 22}, "RECHAZAR", false, kBad, true);
                } else {
                    draw_ui_btn(UiRect{kOfX + kOfW - 104, ry + 16, 92, 22}, "RETIRAR", false, kBad, true);
                }
            }
            if (list.empty()) {
                draw_text(renderer, ox + kOfX + 20, oy + kBodyY + 86,
                          incoming ? "No tienes ofertas pendientes de confirmación."
                                   : "No tienes propuestas enviadas pendientes.",
                          kMuted, kOfW - 40);
            }
        } else {
            const auto deliveries = gather_visible_deliveries(ctx, actor_id);
            const std::size_t total = deliveries.size();
            constexpr std::size_t kPerPage = 11U;
            const int max_p = (total == 0) ? 0 : static_cast<int>((total - 1U) / kPerPage);
            const int page = std::clamp(ui.history_page, 0, max_p);
            draw_ui_btn(kBtnOfPrev, "<", page > 0, kCream);
            draw_ui_btn(kBtnOfNext, ">", page < max_p, kCream);

            const std::size_t start = static_cast<std::size_t>(page) * kPerPage;
            for (std::size_t i = 0; i < kPerPage && (start + i) < total; ++i) {
                const auto* rec = deliveries[start + i];
                if (rec == nullptr) continue;
                const int ry = kBodyY + 42 + static_cast<int>(i) * 28;
                fill_rc(renderer, ox + kOfX + 10, oy + ry, kOfW - 20, 25, (i % 2 == 0) ? kBgSub : kBgRowAlt);
                draw_rc(renderer, ox + kOfX + 10, oy + ry, kOfW - 20, 25, rec->succeeded ? kBorder : kBad);

                char ab[72], bb[72], ln[220];
                format_bundle_compact(rec->a_delivered, ab, sizeof(ab));
                format_bundle_compact(rec->b_delivered, bb, sizeof(bb));
                const auto day = static_cast<long long>(rec->world_time / simulation::kSecondsPerDay) + 1LL;
                if (rec->succeeded) {
                    std::snprintf(ln, sizeof(ln), "D%lld [%s] %s (%s) <-> %s (%s)  Ef:%d%%",
                                  day, rec->is_spot_exchange ? "PUNT" : "ACUE",
                                  ctx.market->actor_name_es(rec->actor_a), ab,
                                  ctx.market->actor_name_es(rec->actor_b), bb,
                                  rec->efficiency_pct);
                } else {
                    std::snprintf(ln, sizeof(ln), "D%lld [FALLIDA] %s <-> %s  (%s)",
                                  day, ctx.market->actor_name_es(rec->actor_a),
                                  ctx.market->actor_name_es(rec->actor_b),
                                  economy::trade_reject_reason_es(rec->fail_reason));
                }
                draw_text(renderer, ox + kOfX + 16, oy + ry + 9, ln, rec->succeeded ? kCream : kBad, kOfW - 32);
            }
            if (total == 0) {
                draw_text(renderer, ox + kOfX + 20, oy + kBodyY + 86,
                          ctx.devtools_enabled
                              ? "Todavía no se han ejecutado entregas comerciales."
                              : "Sin entregas visibles para tu nación o aliados todavía.",
                          kMuted, kOfW - 40);
            }
        }
    } else if (ui.tab == MarketScreenTab::Policies) {
        draw_panel(renderer, ox + kPolLeftX,  oy + kBodyY, kPolLeftW,  kBodyH);
        draw_panel(renderer, ox + kPolRightX, oy + kBodyY, kPolRightW, kBodyH);

        draw_text(renderer, ox + kPolLeftX + 10, oy + kBodyY + 9,
                  "POLÍTICA COMERCIAL (DARKEST HOUR)", kBrass, kPolLeftW - 20);
        const auto* pol = ctx.market->trade_policy(nid);
        if (pol != nullptr) {
            draw_ui_btn(kBtnPolAutoInit, pol->auto_initiate ? "AUTO-INICIAR: SÍ" : "AUTO-INICIAR: NO",
                        pol->auto_initiate, pol->auto_initiate ? kGood : kMuted);
            draw_ui_btn(kBtnPolAutoResp, pol->auto_respond ? "AUTO-RESPONDER: SÍ" : "AUTO-RESPONDER: NO",
                        pol->auto_respond, pol->auto_respond ? kGood : kMuted);
            draw_ui_btn(kBtnPolAutoCanc, pol->auto_cancel_inefficient ? "CANC. INEF.: SÍ" : "CANC. INEF.: NO",
                        pol->auto_cancel_inefficient, pol->auto_cancel_inefficient ? kCyan : kMuted);
            draw_ui_btn(kBtnPolHelpAlly, pol->help_allies ? "AYUDA ALIADOS: SÍ" : "AYUDA ALIADOS: NO",
                        pol->help_allies, pol->help_allies ? kGood : kMuted);

            const char* lbls[4] = {
                "Reserva crítica mínima (días):",
                "Reserva deseada objetivo (días):",
                "Límite gasto efectivo diario:",
                "Eficiencia mínima de contrato:"
            };
            const int vals[4] = {
                pol->critical_stock_days,
                pol->desired_stock_days,
                pol->max_cash_spend_pct,
                pol->min_efficiency_pct
            };
            const char* units[4] = {"d", "d", "%", "%"};
            for (int idx = 0; idx < 4; ++idx) {
                const int ry = kBodyY + 76 + idx * 21;
                fill_rc(renderer, ox + kPolLeftX + 10, oy + ry, kPolLeftW - 20, 18, (idx % 2 == 0) ? kBgSub : kBgRowAlt);
                draw_text(renderer, ox + kPolLeftX + 16, oy + ry + 5, lbls[idx], kCream, 236);
                char vb[24];
                std::snprintf(vb, sizeof(vb), "%d%s", vals[idx], units[idx]);
                draw_text(renderer, ox + kPolLeftX + 270, oy + ry + 5, vb, kBrass, 52);
                draw_ui_btn(UiRect{kPolLeftX + 332, ry, 28, 17}, "-", false, kCream);
                draw_ui_btn(UiRect{kPolLeftX + 366, ry, 28, 17}, "+", false, kCream);
            }

            set_col(renderer, kBorder);
            SDL_RenderDrawLine(renderer, ox + kPolLeftX + 10, oy + kBodyY + 164, ox + kPolLeftX + kPolLeftW - 10, oy + kBodyY + 164);
            draw_text(renderer, ox + kPolLeftX + 10, oy + kBodyY + 170,
                      "RECURSO      MODO / INTENCIÓN     FLUJO/D      CAP.ACOPIO", kMuted, kPolLeftW - 20);

            std::array<economy::ResourceTradeAssessment, economy::kTradableResourceCount> assess = {};
            const bool at_war = (ne != nullptr) && ne->ic.at_war;
            (void)ctx.market->assess_actor_resources(actor_id, at_war, assess);

            for (std::size_t r = 0; r < economy::kTradableResourceCount; ++r) {
                const auto rid = static_cast<economy::ResourceId>(r);
                const int ry = kBodyY + 186 + static_cast<int>(r) * 26;
                fill_rc(renderer, ox + kPolLeftX + 8, oy + ry, kPolLeftW - 16, 23, (r % 2 == 0) ? kBgSub : kBgRowAlt);
                draw_resource_icon(renderer, ox + kPolLeftX + 12, oy + ry + 5, rid);
                draw_text(renderer, ox + kPolLeftX + 27, oy + ry + 7, economy::resource_name_es(rid), kCream, 56);

                char mlbl[32];
                format_rule_mode_label(pol->rules[r], mlbl, sizeof(mlbl));
                draw_ui_btn(UiRect{kPolLeftX + 86, ry + 2, 118, 19}, mlbl,
                            !pol->rules[r].auto_policy,
                            pol->rules[r].auto_policy ? kCyan : kBrass);

                char nb[40];
                Color nc = kMuted;
                if (assess[r].import_need > 0 && assess[r].export_surplus <= 0) {
                    std::snprintf(nb, sizeof(nb), "Def:%lld/d", static_cast<long long>(assess[r].import_need));
                    nc = assess[r].critical_shortage ? kBad : kWarn;
                } else if (assess[r].export_surplus > 0) {
                    std::snprintf(nb, sizeof(nb), "Exc:%lld/d", static_cast<long long>(assess[r].export_surplus));
                    nc = kGood;
                } else {
                    std::snprintf(nb, sizeof(nb), "Eq (0/d)");
                    nc = kMuted;
                }
                draw_text(renderer, ox + kPolLeftX + 212, oy + ry + 7, nb, nc, 96);

                char cb[24];
                std::snprintf(cb, sizeof(cb), "Cap:%lld", static_cast<long long>(pol->rules[r].stockpile_cap));
                draw_text(renderer, ox + kPolLeftX + 314, oy + ry + 7, cb, kMuted, 82);
            }
        }

        // Panel derecho: decisiones comerciales explicables (filtradas por niebla de guerra)
        draw_text(renderer, ox + kPolRightX + 10, oy + kBodyY + 9,
                  "DECISIONES DE COMERCIO IA", kBrass, 206);
        const auto decisions = gather_visible_decisions(ctx, actor_id);
        constexpr std::size_t kPerPage = 6U;
        const int max_p = decisions.empty() ? 0 : static_cast<int>((decisions.size() - 1U) / kPerPage);
        const int page = std::clamp(ui.decision_page, 0, max_p);
        if (ctx.devtools_enabled) {
            draw_ui_btn(kBtnPolDecRun, "[DEV] EVAL. COMERCIO", false, kCyan);
        }
        draw_ui_btn(kBtnPolDecPrev, "<", page > 0, kCream);
        draw_ui_btn(kBtnPolDecNext, ">", page < max_p, kCream);

        char fow_ln[96];
        if (ctx.devtools_enabled) {
            std::snprintf(fow_ln, sizeof(fow_ln), "[DEV] Visión global (%zu reg.)  Pág. %d/%d",
                          decisions.size(), page + 1, max_p + 1);
        } else {
            std::snprintf(fow_ln, sizeof(fow_ln), "Registro privado de %s (niebla de guerra)  Pág. %d/%d",
                          ctx.market->actor_name_es(actor_id), page + 1, max_p + 1);
        }
        draw_text(renderer, ox + kPolRightX + 10, oy + kBodyY + 28, fow_ln, kMuted, kPolRightW - 20);

        const std::size_t start = static_cast<std::size_t>(page) * kPerPage;
        for (std::size_t i = 0; i < kPerPage && (start + i) < decisions.size(); ++i) {
            const auto* d = decisions[start + i];
            if (d == nullptr) continue;
            const int ry = kBodyY + 44 + static_cast<int>(i) * 53;
            fill_rc(renderer, ox + kPolRightX + 8, oy + ry, kPolRightW - 16, 49, (i % 2 == 0) ? kBgSub : kBgRowAlt);
            const Color dc = (d->kind == economy::TradeDecisionKind::OfferRejected ||
                              d->kind == economy::TradeDecisionKind::ContractCancelled)
                ? kWarn
                : ((d->kind == economy::TradeDecisionKind::AlliedAidSent ||
                    d->kind == economy::TradeDecisionKind::OfferAccepted) ? kGood : kCyan);
            draw_rc(renderer, ox + kPolRightX + 8, oy + ry, kPolRightW - 16, 49, dc);

            const auto day = static_cast<long long>(d->world_time / simulation::kSecondsPerDay) + 1LL;
            const char* partner_nm = (d->partner_id != economy::kInvalidTraderActorId)
                ? ctx.market->actor_name_es(d->partner_id) : "—";
            char hln[176], eln[200];
            std::snprintf(hln, sizeof(hln), "D%lld [%s] %s (%s)  P:%+d",
                          day, economy::trade_decision_kind_es(d->kind),
                          d->decision_es, partner_nm, d->score);
            draw_text(renderer, ox + kPolRightX + 14, oy + ry + 5, hln, dc, kPolRightW - 28);
            draw_text(renderer, ox + kPolRightX + 14, oy + ry + 18, d->reason_es, kCream, kPolRightW - 28);
            std::snprintf(eln, sizeof(eln), "Esp: %s  |  Res: %s",
                          d->expected_result_es[0] != '\0' ? d->expected_result_es : "—",
                          d->real_result_es[0] != '\0' ? d->real_result_es : "—");
            draw_text(renderer, ox + kPolRightX + 14, oy + ry + 32, eln, kMuted, kPolRightW - 28);
        }
        if (decisions.empty()) {
            draw_text(renderer, ox + kPolRightX + 16, oy + kBodyY + 90,
                      "Sin decisiones comerciales automáticas registradas todavía.", kMuted, kPolRightW - 32);
        }
    }

    // --- PIE DE VENTANA ---
    fill_rc(renderer, wx + 1, oy + kFooterY, kWinW - 2, kFooterH, kBgDeep);
    set_col(renderer, kBorder);
    SDL_RenderDrawLine(renderer, wx + 1, oy + kFooterY, wx + kWinW - 2, oy + kFooterY);

    if (ctx.devtools_enabled) {
        draw_text(renderer, ox + kWinX + 10, oy + kFooterY + 8, "[DEV]:", kWarn, 44);
        draw_ui_btn(kBtnDevPrevNat, "<", true, kCream);
        draw_text(renderer, ox + kWinX + 80, oy + kFooterY + 8, ctx.market->actor_name_es(actor_id), kCream, 144);
        draw_ui_btn(kBtnDevNextNat, ">", true, kCream);
        draw_ui_btn(kBtnDevStep1D, "+1 DÍA", true, kCyan);
        draw_ui_btn(kBtnDevStep5D, "+5 DÍAS", true, kCyan);
    }

    if (!ui.feedback_msg.empty()) {
        const int fx = ctx.devtools_enabled ? (ox + kWinX + 392) : (ox + kWinX + 14);
        const int fw = ctx.devtools_enabled ? (kWinW - 406) : (kWinW - 28);
        draw_text(renderer, fx, oy + kFooterY + 8, ui.feedback_msg.c_str(),
                  ui.feedback_is_error ? kBad : kGood, fw);
    } else if (!ctx.devtools_enabled) {
        draw_text(renderer, ox + kWinX + 14, oy + kFooterY + 8,
                  "Flujo diario (Darkest Hour): acuerdos usan excedente diario; Spot usa reservas acumuladas.",
                  kMuted, kWinW - 28);
    }
}

} // namespace engine::runtime
