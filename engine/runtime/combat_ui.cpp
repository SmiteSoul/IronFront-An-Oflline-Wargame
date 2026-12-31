#include "engine/runtime/combat_ui.hpp"

#include <SDL.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "engine/military/generals_data.hpp"
#include "engine/military/military_renderer.hpp"
#include "engine/runtime/flags_1908.hpp"
#include "engine/runtime/generals_ui.hpp"
#include "engine/runtime/hud_theme.hpp"
#include "engine/runtime/tooltip_system.hpp"

namespace engine::runtime {
namespace {

using hud::Color;

constexpr int kWinW = 604;
constexpr int kWinH = 382;
constexpr int kWinX = (hud::kLogicalW - kWinW) / 2;   // 178
constexpr int kWinY = 66;                             // 66..448 (leaves top & bottom map visible)

constexpr int kHdrH = 26;
constexpr int kBannerY = kWinY + kHdrH;
constexpr int kBannerH = 44;
constexpr int kCmdRowY = kBannerY + kBannerH + 2;     // 138
constexpr int kCmdRowH = 42;
constexpr int kTugY = kCmdRowY + kCmdRowH + 2;        // 182
constexpr int kTugH = 14;
constexpr int kStatsY = kTugY + kTugH + 2;            // 198
constexpr int kStatsH = 28;
constexpr int kBodyY = kStatsY + kStatsH + 2;         // 228
constexpr int kBodyH = 176;                           // 228..404
constexpr int kFootY = kBodyY + kBodyH + 4;           // 408
constexpr int kFootH = kWinY + kWinH - kFootY - 6;    // 34

constexpr SDL_Rect kBtnClose   {kWinX + kWinW - 22, kWinY + 4, 18, 18};
constexpr SDL_Rect kBtnPrev    {kWinX + kWinW - 68, kWinY + 4, 20, 18};
constexpr SDL_Rect kBtnNext    {kWinX + kWinW - 46, kWinY + 4, 20, 18};
constexpr SDL_Rect kBtnCenter  {kWinX + kWinW - 134, kWinY + 4, 62, 18};
constexpr SDL_Rect kBtnMode    {kWinX + 8, kWinY + 4, 58, 18};

constexpr SDL_Rect kBtnOkClose {kWinX + kWinW / 2 - 42, kFootY + 7, 84, 20};
constexpr SDL_Rect kBtnAtkSel  {kWinX + 10, kFootY + 7, 66, 20};
constexpr SDL_Rect kBtnAtkRet  {kWinX + 80, kFootY + 7, 68, 20};
constexpr SDL_Rect kBtnDefSel  {kWinX + kWinW - 148, kFootY + 7, 66, 20};
constexpr SDL_Rect kBtnDefRet  {kWinX + kWinW - 76, kFootY + 7, 66, 20};

bool pt_in(int px, int py, const SDL_Rect& rc) noexcept {
    return px >= rc.x && px < rc.x + rc.w && py >= rc.y && py < rc.y + rc.h;
}

const char* nation_name_safe(const world::WorldMap* w, std::uint8_t nid) noexcept {
    if (w != nullptr && nid < w->nations.size() && !w->nations[nid].name.empty()) {
        return w->nations[nid].name.c_str();
    }
    return "Neutral";
}

const char* province_name_safe(const world::WorldMap* w, std::uint16_t pid, bool is_naval) noexcept {
    if (w != nullptr && pid < w->provinces.size() && !w->provinces[pid].name.empty()) {
        return w->provinces[pid].name.c_str();
    }
    return is_naval ? "Alta Mar" : "Frente en ruta";
}

std::int32_t clamp_pct(std::int32_t v, std::int32_t lo, std::int32_t hi) noexcept {
    return std::max(lo, std::min(hi, v));
}

bool compute_battle_world_pos(
    const CombatUiContext& ctx,
    const military::ActiveBattle& b,
    float& out_wx,
    float& out_wy) noexcept {
    if (b.domain == military::UnitDomain::Naval || b.is_road_skirmish) {
        if (b.battle_x != 0.0f || b.battle_y != 0.0f) {
            out_wx = b.battle_x;
            out_wy = b.battle_y;
            return true;
        }
    }
    if (ctx.world != nullptr && b.province_id < ctx.world->provinces.size()) {
        out_wx = ctx.world->provinces[b.province_id].center_x;
        out_wy = ctx.world->provinces[b.province_id].center_y;
        return true;
    }
    if (ctx.mil != nullptr && ctx.sim != nullptr) {
        const auto now = ctx.sim->current_time();
        if (const auto* atk = ctx.mil->find_army(b.attacker_army_id)) {
            if (atk->is_alive()) {
                ctx.mil->army_world_position(*atk, now, out_wx, out_wy);
                return true;
            }
        }
        if (const auto* def = ctx.mil->find_army(b.defender_army_id)) {
            if (def->is_alive()) {
                ctx.mil->army_world_position(*def, now, out_wx, out_wy);
                return true;
            }
        }
    }
    return false;
}

bool battle_visible_to_player(const CombatUiContext& ctx, const military::ActiveBattle& b) noexcept {
    if (ctx.dev_mode || !ctx.filter_fog) return true;
    if (b.attacker_nation == ctx.player_nation_id || b.defender_nation == ctx.player_nation_id) {
        return true;
    }
    if (ctx.world != nullptr && b.province_id < ctx.world->provinces.size()) {
        if (ctx.world->provinces[b.province_id].nation_id == ctx.player_nation_id) return true;
    }
    // Check if near any friendly province (simple proximity fog check)
    if (ctx.world != nullptr && b.province_id < ctx.world->provinces.size()) {
        const auto& pr = ctx.world->provinces[b.province_id];
        for (const auto& nb : pr.neighbors) {
            if (nb.province_id < ctx.world->provinces.size() &&
                ctx.world->provinces[nb.province_id].nation_id == ctx.player_nation_id) {
                return true;
            }
        }
    }
    return false;
}

std::int64_t army_hp_pair(
    const military::MilitarySystem& mil,
    const military::Army& army,
    std::int64_t& out_max) noexcept {
    std::int64_t cur = 0;
    std::int64_t mx = 0;
    for (const auto& ug : army.units) {
        if (ug.quantity <= 0) continue;
        cur += ug.hp_total;
        mx += static_cast<std::int64_t>(ug.quantity) *
              static_cast<std::int64_t>(mil.config().units[static_cast<std::size_t>(ug.type)].max_hp);
    }
    out_max = mx;
    return cur;
}

std::int32_t total_losses_sum(const std::array<std::int32_t, military::kUnitTypeCount>& losses) noexcept {
    std::int32_t s = 0;
    for (std::int32_t v : losses) s += v;
    return s;
}

const military::ActiveBattle* find_active_battle(
    const military::MilitarySystem* mil,
    std::uint32_t battle_id) noexcept {
    if (mil == nullptr) return nullptr;
    for (const auto& b : mil->active_battles()) {
        if (b.battle_id == battle_id) return &b;
    }
    return nullptr;
}

const military::BattleReport* find_battle_report(
    const military::MilitarySystem* mil,
    std::uint32_t battle_id) noexcept {
    if (mil == nullptr) return nullptr;
    const std::size_t cnt = mil->battle_report_count();
    for (std::size_t i = 0; i < cnt; ++i) {
        const auto* rep = mil->recent_battle(i);
        if (rep != nullptr && rep->battle_id == battle_id) return rep;
    }
    return nullptr;
}

std::vector<std::uint32_t> collect_all_battle_ids(const military::MilitarySystem* mil) {
    std::vector<std::uint32_t> ids;
    if (mil == nullptr) return ids;
    for (const auto& b : mil->active_battles()) {
        ids.push_back(b.battle_id);
    }
    const std::size_t cnt = mil->battle_report_count();
    for (std::size_t i = 0; i < cnt; ++i) {
        if (const auto* rep = mil->recent_battle(i)) {
            if (std::find(ids.begin(), ids.end(), rep->battle_id) == ids.end()) {
                ids.push_back(rep->battle_id);
            }
        }
    }
    return ids;
}

void draw_btn(
    SDL_Renderer* r,
    const SDL_Rect& rc,
    const char* label,
    Color bg,
    Color border,
    Color text_c,
    bool hovered) noexcept {
    const Color fill = hovered
        ? Color{static_cast<std::uint8_t>(std::min(255, bg.r + 18)),
                static_cast<std::uint8_t>(std::min(255, bg.g + 18)),
                static_cast<std::uint8_t>(std::min(255, bg.b + 18)), bg.a}
        : bg;
    hud::fill_rc(r, rc.x, rc.y, rc.w, rc.h, fill);
    hud::draw_rc(r, rc.x, rc.y, rc.w, rc.h, hovered ? hud::kBrass : border);
    const int tw = static_cast<int>(std::strlen(label)) * 6;
    const int tx = rc.x + std::max(2, (rc.w - tw) / 2);
    const int ty = rc.y + std::max(2, (rc.h - 7) / 2);
    hud::draw_text(r, tx, ty, label, text_c, rc.w - 4);
}

void draw_terrain_banner(
    SDL_Renderer* r,
    int x,
    int y,
    int w,
    int h,
    military::UnitDomain domain,
    military::TerrainType terrain,
    bool is_finished,
    bool player_won) noexcept {
    // Procedural pixel-art battlefield horizon inspired by HOI4 combat banners
    const bool naval = (domain == military::UnitDomain::Naval);
    const int horizon = y + (h * 52) / 100;

    if (naval) {
        if (is_finished) {
            const Color sky_top = player_won ? Color{36, 68, 86, 255} : Color{28, 34, 42, 255};
            const Color sky_bot = player_won ? Color{68, 126, 148, 255} : Color{48, 60, 74, 255};
            const Color sea_top = player_won ? Color{22, 68, 92, 255} : Color{16, 32, 48, 255};
            const Color sea_bot = player_won ? Color{10, 32, 48, 255} : Color{8, 16, 26, 255};
            for (int ry = y; ry < y + h; ++ry) {
                const bool in_sky = (ry < horizon);
                const float t = in_sky
                    ? static_cast<float>(ry - y) / static_cast<float>(std::max(1, horizon - y))
                    : static_cast<float>(ry - horizon) / static_cast<float>(std::max(1, y + h - horizon));
                const Color& c0 = in_sky ? sky_top : sea_top;
                const Color& c1 = in_sky ? sky_bot : sea_bot;
                hud::fill_rc(r, x, ry, w, 1, Color{
                    static_cast<std::uint8_t>(c0.r + (c1.r - c0.r) * t),
                    static_cast<std::uint8_t>(c0.g + (c1.g - c0.g) * t),
                    static_cast<std::uint8_t>(c0.b + (c1.b - c0.b) * t), 255});
            }
            // Sunken hull silhouette at center
            const int sx = x + w / 2 - 48;
            const int sy = horizon + 3;
            hud::fill_rc(r, sx + 10, sy + 6, 76, 8, Color{8, 22, 32, 180});
            hud::fill_rc(r, sx + 26, sy + 1, 24, 6, Color{8, 22, 32, 180});
            hud::fill_rc(r, sx + 34, sy - 4, 6, 5, Color{8, 22, 32, 180});
        } else {
            // Stormy sea with slanted rain & whitecaps
            for (int ry = y; ry < y + h; ++ry) {
                const bool in_sky = (ry < horizon);
                const float t = in_sky
                    ? static_cast<float>(ry - y) / static_cast<float>(std::max(1, horizon - y))
                    : static_cast<float>(ry - horizon) / static_cast<float>(std::max(1, y + h - horizon));
                const Color c0 = in_sky ? Color{44, 58, 70, 255} : Color{28, 56, 74, 255};
                const Color c1 = in_sky ? Color{92, 114, 128, 255} : Color{18, 36, 50, 255};
                hud::fill_rc(r, x, ry, w, 1, Color{
                    static_cast<std::uint8_t>(c0.r + (c1.r - c0.r) * t),
                    static_cast<std::uint8_t>(c0.g + (c1.g - c0.g) * t),
                    static_cast<std::uint8_t>(c0.b + (c1.b - c0.b) * t), 255});
            }
            // Rolling waves
            for (int wx = x + 6; wx < x + w - 18; wx += 28) {
                const int wy = horizon + ((wx * 7) % 14) + 2;
                hud::fill_rc(r, wx, wy, 18, 2, Color{168, 198, 212, 95});
            }
            // Diagonal rain streaks
            SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
            hud::set_col(r, Color{186, 208, 222, 65});
            for (int rx = x + 10; rx < x + w; rx += 19) {
                const int ry0 = y + ((rx * 13) % 12);
                SDL_RenderDrawLine(r, rx, ry0, rx - 8, ry0 + 22);
            }
            SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
        }
    } else {
        Color sky_top{62, 102, 134, 255};
        Color sky_bot{150, 178, 188, 255};
        Color gnd_top{74, 110, 56, 255};
        Color gnd_bot{42, 66, 36, 255};
        switch (terrain) {
            case military::TerrainType::Forest:
                sky_top = Color{48, 76, 94, 255};
                sky_bot = Color{118, 144, 146, 255};
                gnd_top = Color{44, 72, 42, 255};
                gnd_bot = Color{24, 42, 24, 255};
                break;
            case military::TerrainType::Mountains:
                sky_top = Color{54, 74, 96, 255};
                sky_bot = Color{138, 152, 168, 255};
                gnd_top = Color{84, 86, 82, 255};
                gnd_bot = Color{52, 54, 52, 255};
                break;
            case military::TerrainType::Urban:
                sky_top = Color{70, 68, 66, 255};
                sky_bot = Color{144, 128, 108, 255};
                gnd_top = Color{78, 72, 64, 255};
                gnd_bot = Color{44, 40, 38, 255};
                break;
            case military::TerrainType::Coast:
            case military::TerrainType::Island:
                sky_top = Color{60, 102, 138, 255};
                sky_bot = Color{162, 190, 206, 255};
                gnd_top = Color{36, 88, 118, 255};
                gnd_bot = Color{164, 148, 106, 255};
                break;
            case military::TerrainType::RiverCrossing:
                sky_top = Color{62, 98, 128, 255};
                sky_bot = Color{144, 174, 186, 255};
                gnd_top = Color{56, 98, 118, 255};
                gnd_bot = Color{58, 86, 48, 255};
                break;
            case military::TerrainType::Plains:
            default:
                break;
        }
        for (int ry = y; ry < y + h; ++ry) {
            const bool in_sky = (ry < horizon);
            const float t = in_sky
                ? static_cast<float>(ry - y) / static_cast<float>(std::max(1, horizon - y))
                : static_cast<float>(ry - horizon) / static_cast<float>(std::max(1, y + h - horizon));
            const Color& c0 = in_sky ? sky_top : gnd_top;
            const Color& c1 = in_sky ? sky_bot : gnd_bot;
            hud::fill_rc(r, x, ry, w, 1, Color{
                static_cast<std::uint8_t>(c0.r + (c1.r - c0.r) * t),
                static_cast<std::uint8_t>(c0.g + (c1.g - c0.g) * t),
                static_cast<std::uint8_t>(c0.b + (c1.b - c0.b) * t), 255});
        }
        // Subtle silhouettes
        if (terrain == military::TerrainType::Mountains) {
            for (int px = x + 16; px < x + w - 20; px += 46) {
                for (int k = 0; k < 14; ++k) {
                    const int pw = 4 + k * 3;
                    const Color mc = (k < 4) ? Color{216, 224, 232, 255} : Color{68, 74, 78, 255};
                    hud::fill_rc(r, px + 18 - pw / 2, horizon - 14 + k, pw, 1, mc);
                }
            }
        } else if (terrain == military::TerrainType::Urban) {
            for (int bx = x + 4; bx < x + w - 10; bx += 16) {
                const int bh = 6 + ((bx * 11) % 13);
                hud::fill_rc(r, bx, horizon - bh, 12, bh, Color{42, 38, 38, 255});
                if (((bx / 16) % 3) == 0) {
                    hud::fill_rc(r, bx + 4, horizon - bh + 3, 2, 2, Color{226, 178, 86, 180});
                }
            }
        } else if (terrain == military::TerrainType::Forest) {
            for (int tx = x + 4; tx < x + w - 8; tx += 12) {
                const int th = 5 + ((tx * 7) % 10);
                hud::fill_rc(r, tx + 2, horizon - th, 6, th, Color{24, 48, 28, 255});
            }
        } else {
            // Soft rolling hills
            for (int hx = x; hx < x + w; hx += 6) {
                const int hh = static_cast<int>(3.0 + 2.5 * std::sin(static_cast<double>(hx) * 0.04));
                hud::fill_rc(r, hx, horizon - hh, 6, hh, Color{58, 90, 48, 255});
            }
        }
    }

    // Dark vignette bottom bar inside banner for legible overlay badges
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    hud::fill_rc(r, x, y + h - 14, w, 14, Color{10, 14, 18, 165});
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
    hud::draw_rc(r, x, y, w, h, hud::kBrassDim);
}

void draw_tug_of_war_bar(
    SDL_Renderer* r,
    int x,
    int y,
    int w,
    int h,
    std::int32_t atk_pct,
    bool atk_is_player,
    bool def_is_player) noexcept {
    const std::int32_t p = clamp_pct(atk_pct, 2, 98);
    const int split_x = x + (w * p) / 100;
    const Color atk_col = atk_is_player ? Color{68, 168, 90, 255} : Color{186, 62, 54, 255};
    const Color def_col = def_is_player ? Color{68, 168, 90, 255} : Color{68, 118, 176, 255};
    hud::fill_rc(r, x, y, split_x - x, h, atk_col);
    hud::fill_rc(r, split_x, y, x + w - split_x, h, def_col);

    // Subtle diagonal chevron ticks for HOI4 look
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    hud::set_col(r, Color{255, 255, 255, 42});
    for (int cx = x + 6; cx < split_x - 4; cx += 10) {
        SDL_RenderDrawLine(r, cx - 2, y + 2, cx + 2, y + h / 2);
        SDL_RenderDrawLine(r, cx + 2, y + h / 2, cx - 2, y + h - 2);
    }
    for (int cx = split_x + 6; cx < x + w - 4; cx += 10) {
        SDL_RenderDrawLine(r, cx + 2, y + 2, cx - 2, y + h / 2);
        SDL_RenderDrawLine(r, cx - 2, y + h / 2, cx + 2, y + h - 2);
    }
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);

    // Center marker and numeric pill
    hud::fill_rc(r, split_x - 1, y, 2, h, hud::kCream);
    char pbuf[16];
    std::snprintf(pbuf, sizeof(pbuf), "%d%%", p);
    const int pw = 32;
    const int px = clamp_pct(split_x - pw / 2, x + 2, x + w - pw - 2);
    hud::fill_rc(r, px, y + 1, pw, h - 2, Color{14, 18, 22, 235});
    hud::draw_rc(r, px, y + 1, pw, h - 2, hud::kBrass);
    const int tw = static_cast<int>(std::strlen(pbuf)) * 6;
    hud::draw_text(r, px + (pw - tw) / 2, y + 4, pbuf, hud::kCream);
    hud::draw_rc(r, x, y, w, h, hud::kBrassDim);
}

void draw_unit_row(
    SDL_Renderer* r,
    int x,
    int y,
    int w,
    int h,
    military::UnitType type,
    const char* name,
    std::int32_t qty,
    std::int32_t hp_pct,
    std::int32_t org_pct,
    std::int32_t atk_val,
    std::int32_t def_val,
    std::int32_t lost,
    bool alt_row,
    bool is_naval_unit) noexcept {
    hud::fill_rc(r, x, y, w, h, alt_row ? hud::kBgRowAlt : hud::kBgSub);
    hud::draw_rc(r, x, y, w, h, Color{48, 62, 68, 255});

    // Dual HOI4-style vertical mini-bars (Org green + HP amber) on left edge
    const int bar_h = h - 6;
    const int hp_h = std::max(1, (bar_h * clamp_pct(hp_pct, 0, 100)) / 100);
    const int org_h = std::max(1, (bar_h * clamp_pct(org_pct, 0, 100)) / 100);
    hud::fill_rc(r, x + 3, y + 3, 3, bar_h, Color{12, 16, 20, 255});
    hud::fill_rc(r, x + 3, y + 3 + (bar_h - org_h), 3, org_h, hud::kGood);
    hud::fill_rc(r, x + 7, y + 3, 3, bar_h, Color{12, 16, 20, 255});
    hud::fill_rc(r, x + 7, y + 3 + (bar_h - hp_h), 3, hp_h, hud::kWarn);

    // Pixel art unit icon
    const Color ic_col = is_naval_unit ? hud::kCyan : hud::kCream;
    military::draw_unit_icon(r, type, x + 14, y + (h - 16) / 2, Color{10, 14, 18, 220}, 2);
    military::draw_unit_icon(r, type, x + 13, y + (h - 16) / 2 - 1, ic_col, 2);

    // Name & count
    char lbl[48];
    if (qty > 0) {
        std::snprintf(lbl, sizeof(lbl), "%.14s x%d", name, qty);
    } else {
        std::snprintf(lbl, sizeof(lbl), "%.16s (0)", name);
    }
    hud::draw_text(r, x + 34, y + 4, lbl, qty > 0 ? hud::kCream : hud::kBad, w - 98);

    // Mini losses / stats line
    char sub[64];
    if (lost > 0) {
        std::snprintf(sub, sizeof(sub), "BAJAS: -%d", lost);
        hud::draw_text(r, x + 34, y + 14, sub, hud::kBad, 110);
    } else {
        std::snprintf(sub, sizeof(sub), "HP %d%% | ORG %d%%", hp_pct, org_pct);
        hud::draw_text(r, x + 34, y + 14, sub, hud::kMuted, 110);
    }

    // Right column Atk / Def
    char st[32];
    std::snprintf(st, sizeof(st), "ATQ %d", atk_val);
    hud::draw_text(r, x + w - 58, y + 4, st, hud::kWarn, 54);
    std::snprintf(st, sizeof(st), "DEF %d", def_val);
    hud::draw_text(r, x + w - 58, y + 14, st, hud::kCyan, 54);
}

// Classify naval units into HOI4 combat lanes:
// 0 = backline (Battleships & Air), 1 = mid (Cruisers & Transports), 2 = screen (none/extra), 3 = submarine lane
int naval_lane_for_type(military::UnitType t) noexcept {
    switch (t) {
        case military::UnitType::Battleship:
        case military::UnitType::Fighter:
        case military::UnitType::Bomber:
        case military::UnitType::ObservationBalloon:
            return 0; // Backline / Capital / Air
        case military::UnitType::Cruiser:
            return 1; // Screen / Line cruiser
        case military::UnitType::Submarine:
            return 2; // Underwater lane
        case military::UnitType::Transport:
        default:
            return 1;
    }
}

void draw_naval_unit_chip(
    SDL_Renderer* r,
    int x,
    int y,
    int w,
    int h,
    military::UnitType type,
    std::int32_t qty,
    std::int32_t lost,
    std::int32_t hp_pct,
    std::int32_t org_pct,
    std::uint8_t nation_id,
    bool is_attacker) noexcept {
    hud::fill_rc(r, x, y, w, h, Color{16, 26, 36, 232});
    hud::draw_rc(r, x, y, w, h, (lost > 0 && qty == 0) ? hud::kBad : (is_attacker ? hud::kBrassDim : Color{96, 132, 168, 255}));
    draw_flag_1908(r, x + 3, y + 3, 14, 9, nation_id);
    military::draw_unit_icon(r, type, x + 20, y + 2, qty > 0 ? hud::kCyan : hud::kBad, 2);

    // Dual tiny bars under flag
    const int bw = 46;
    hud::fill_rc(r, x + 3, y + h - 8, bw, 3, Color{10, 14, 18, 255});
    hud::fill_rc(r, x + 3, y + h - 8, (bw * clamp_pct(org_pct, 0, 100)) / 100, 3, hud::kGood);
    hud::fill_rc(r, x + 3, y + h - 4, bw, 3, Color{10, 14, 18, 255});
    hud::fill_rc(r, x + 3, y + h - 4, (bw * clamp_pct(hp_pct, 0, 100)) / 100, 3, hud::kWarn);

    char cbuf[20];
    if (lost > 0) {
        std::snprintf(cbuf, sizeof(cbuf), "%d (-%d)", qty, lost);
        hud::draw_text(r, x + 40, y + 4, cbuf, hud::kBad, w - 42);
    } else {
        std::snprintf(cbuf, sizeof(cbuf), "x%d", qty);
        hud::draw_text(r, x + 40, y + 4, cbuf, hud::kCream, w - 42);
    }
    hud::draw_text(r, x + 52, y + h - 9,
                   (type == military::UnitType::Battleship) ? "ACOR" :
                   (type == military::UnitType::Cruiser)    ? "CRUC" :
                   (type == military::UnitType::Submarine)  ? "SUBM" :
                   (type == military::UnitType::Transport)  ? "TRAN" :
                   (type == military::UnitType::Fighter)    ? "CAZA" :
                   (type == military::UnitType::Bomber)     ? "BOMB" : "NAVE",
                   hud::kMuted, w - 54);
}

void draw_side_summary_panel(
    SDL_Renderer* r,
    int x,
    int y,
    int w,
    int h,
    const char* title,
    const military::Army* army,
    const military::MilitarySystem& mil,
    const std::array<std::int32_t, military::kUnitTypeCount>& losses,
    std::int32_t scroll,
    bool is_attacker,
    bool is_naval_domain) noexcept {
    hud::fill_rc(r, x, y, w, h, Color{15, 22, 28, 240});
    hud::draw_rc(r, x, y, w, h, is_attacker ? hud::kBrassDim : Color{76, 108, 128, 255});
    hud::fill_rc(r, x + 1, y + 1, w - 2, 16, Color{24, 34, 42, 255});
    hud::draw_text(r, x + 6, y + 5, title, is_attacker ? hud::kBrass : hud::kCyan, w - 12);

    struct RowEntry {
        military::UnitType type = military::UnitType::Infantry;
        std::int32_t qty = 0;
        std::int32_t lost = 0;
        std::int32_t hp_pct = 0;
        std::int32_t org_pct = 0;
        std::int32_t atk = 0;
        std::int32_t def = 0;
    };
    std::vector<RowEntry> rows;
    std::array<bool, military::kUnitTypeCount> seen = {};

    if (army != nullptr) {
        for (const auto& ug : army->units) {
            const auto tidx = static_cast<std::size_t>(ug.type);
            if (tidx >= military::kUnitTypeCount) continue;
            seen[tidx] = true;
            const auto& udef = mil.config().units[tidx];
            const std::int64_t mx = static_cast<std::int64_t>(std::max(1, ug.quantity)) *
                                    static_cast<std::int64_t>(std::max(1, udef.max_hp));
            const std::int32_t hp_p = (ug.quantity > 0)
                ? static_cast<std::int32_t>(std::clamp((ug.hp_total * 100LL) / mx, 0LL, 100LL))
                : 0;
            rows.push_back(RowEntry{
                ug.type,
                ug.quantity,
                losses[tidx],
                hp_p,
                army->organization,
                ug.quantity * udef.attack,
                ug.quantity * udef.defense
            });
        }
    }
    // Also show unit types that already suffered losses / were completely wiped out
    for (std::size_t k = 0; k < military::kUnitTypeCount; ++k) {
        if (!seen[k] && losses[k] > 0) {
            rows.push_back(RowEntry{
                static_cast<military::UnitType>(k),
                0,
                losses[k],
                0,
                0,
                0,
                0
            });
        }
    }

    if (rows.empty()) {
        hud::draw_text(r, x + 10, y + 32,
                       (army == nullptr) ? "Fuerza destruida o retirada." : "Sin unidades activas.",
                       hud::kMuted, w - 20);
        return;
    }

    constexpr int kRowH = 26;
    constexpr int kGap = 3;
    const int list_y = y + 20;
    const int list_h = h - 24;
    const int max_vis = std::max(1, list_h / (kRowH + kGap));
    const int max_scroll = std::max(0, static_cast<int>(rows.size()) - max_vis);
    const int start = clamp_pct(scroll, 0, max_scroll);

    int ry = list_y;
    for (int i = start; i < static_cast<int>(rows.size()) && (i - start) < max_vis; ++i) {
        const RowEntry& re = rows[static_cast<std::size_t>(i)];
        const auto& udef = mil.config().units[static_cast<std::size_t>(re.type)];
        draw_unit_row(r, x + 5, ry, w - 10, kRowH, re.type, udef.name_es,
                      re.qty, re.hp_pct, re.org_pct, re.atk, re.def, re.lost,
                      (i % 2) == 1, is_naval_domain || udef.domain == military::UnitDomain::Naval);
        ry += kRowH + kGap;
    }

    if (max_scroll > 0) {
        char sc[24];
        std::snprintf(sc, sizeof(sc), "%d/%d", start + 1, max_scroll + 1);
        hud::draw_text(r, x + w - 34, y + 5, sc, hud::kMuted, 30);
    }
}

void draw_naval_battle_field(
    SDL_Renderer* r,
    int x,
    int y,
    int w,
    int h,
    const military::MilitarySystem& mil,
    const military::Army* atk,
    const military::Army* def,
    std::uint8_t atk_nat,
    std::uint8_t def_nat,
    const std::array<std::int32_t, military::kUnitTypeCount>& atk_losses,
    const std::array<std::int32_t, military::kUnitTypeCount>& def_losses) noexcept {
    // Authentic HOI4 parchment/sea naval lane diagram:
    // Top 70% surface lanes (Backline | Cruisers/Transports) : center divider : (Cruisers/Transports | Backline)
    // Bottom 30% dark submarine lane
    const int sub_h = 46;
    const int surf_h = h - sub_h;
    const int mid_x = x + w / 2;

    // Parchment-slate surface sea chart
    hud::fill_rc(r, x, y, w, surf_h, Color{24, 42, 56, 245});
    hud::fill_rc(r, x + 1, y + 1, w / 4, surf_h - 2, Color{20, 36, 48, 255});
    hud::fill_rc(r, x + (w * 3) / 4, y + 1, w / 4 - 1, surf_h - 2, Color{20, 36, 48, 255});

    // Subtle dashed lane dividers
    for (int dy = y + 6; dy < y + h - 4; dy += 6) {
        hud::fill_rc(r, mid_x, dy, 1, 3, Color{196, 86, 76, 175});
        hud::fill_rc(r, x + w / 4, dy, 1, 3, Color{88, 122, 142, 110});
        hud::fill_rc(r, x + (w * 3) / 4, dy, 1, 3, Color{88, 122, 142, 110});
    }

    // Dark submarine underwater lane
    hud::fill_rc(r, x, y + surf_h, w, sub_h, Color{12, 22, 34, 255});
    hud::fill_rc(r, x, y + surf_h, w, 1, Color{84, 138, 168, 200});

    // Lane labels
    hud::draw_text(r, x + 8, y + 4, "LÍNEA CAPITAL", hud::kBrassDim, 100);
    hud::draw_text(r, x + w / 4 + 8, y + 4, "ESCOLTA / CRUC.", hud::kMuted, 110);
    hud::draw_text(r, mid_x + 8, y + 4, "ESCOLTA / CRUC.", hud::kMuted, 110);
    hud::draw_text(r, x + (w * 3) / 4 + 8, y + 4, "LÍNEA CAPITAL", hud::kBrassDim, 100);
    hud::draw_text(r, x + 8, y + surf_h + 4, "SUBMARINOS", hud::kCyan, 84);
    hud::draw_text(r, mid_x + 8, y + surf_h + 4, "SUBMARINOS", hud::kCyan, 84);

    auto draw_fleet_side = [&](const military::Army* fleet,
                               std::uint8_t nat,
                               const std::array<std::int32_t, military::kUnitTypeCount>& losses,
                               bool is_atk) {
        std::array<int, 3> lane_cursor = {0, 0, 0};
        struct ShipSlot {
            military::UnitType t = military::UnitType::Cruiser;
            std::int32_t qty = 0;
            std::int32_t lost = 0;
            std::int32_t hp_pct = 0;
            std::int32_t org_pct = 0;
        };
        std::array<bool, military::kUnitTypeCount> seen = {};
        std::vector<ShipSlot> slots;
        if (fleet != nullptr) {
            for (const auto& ug : fleet->units) {
                const auto tidx = static_cast<std::size_t>(ug.type);
                if (tidx >= military::kUnitTypeCount) continue;
                seen[tidx] = true;
                const auto& udef = mil.config().units[tidx];
                const std::int64_t mx = static_cast<std::int64_t>(std::max(1, ug.quantity)) *
                                        static_cast<std::int64_t>(std::max(1, udef.max_hp));
                const std::int32_t hp_p = (ug.quantity > 0)
                    ? static_cast<std::int32_t>(std::clamp((ug.hp_total * 100LL) / mx, 0LL, 100LL))
                    : 0;
                slots.push_back(ShipSlot{ug.type, ug.quantity, losses[tidx], hp_p, fleet->organization});
            }
        }
        for (std::size_t k = 0; k < military::kUnitTypeCount; ++k) {
            if (!seen[k] && losses[k] > 0) {
                slots.push_back(ShipSlot{static_cast<military::UnitType>(k), 0, losses[k], 0, 0});
            }
        }

        constexpr int kChipW = 122;
        constexpr int kChipH = 26;
        for (const ShipSlot& s : slots) {
            const int lane = naval_lane_for_type(s.t);
            const int idx = lane_cursor[static_cast<std::size_t>(lane)]++;
            int cx = 0;
            int cy = 0;
            if (lane == 2) {
                cx = is_atk ? (mid_x - kChipW - 10) : (mid_x + 10);
                cy = y + surf_h + 15 + idx * 28;
                if (cy + kChipH > y + h - 2) continue;
            } else {
                if (is_atk) {
                    cx = (lane == 0) ? (x + 10) : (x + w / 4 + 10);
                } else {
                    cx = (lane == 0) ? (x + (w * 3) / 4 + 10) : (mid_x + 10);
                }
                cy = y + 18 + idx * 30;
                if (cy + kChipH > y + surf_h - 4) continue;
            }
            draw_naval_unit_chip(r, cx, cy, kChipW, kChipH, s.t, s.qty, s.lost,
                                 s.hp_pct, s.org_pct, nat, is_atk);
        }

        if (slots.empty()) {
            const int ex = is_atk ? (x + 28) : (mid_x + 28);
            hud::draw_text(r, ex, y + surf_h / 2,
                           (fleet == nullptr) ? "Flota destruida o fuera de combate" : "Sin naves",
                           hud::kMuted, w / 2 - 40);
        }
    };

    draw_fleet_side(atk, atk_nat, atk_losses, true);
    draw_fleet_side(def, def_nat, def_losses, false);
    hud::draw_rc(r, x, y, w, h, hud::kBrassDim);
}

} // namespace

void open_combat_viewer(CombatUiState& ui, std::uint32_t battle_id, bool prefer_report) noexcept {
    ui.open = true;
    ui.selected_battle_id = battle_id;
    ui.viewing_report = prefer_report;
    ui.scroll_left = 0;
    ui.scroll_right = 0;
}

void close_combat_viewer(CombatUiState& ui) noexcept {
    ui.open = false;
    ui.selected_battle_id = military::kInvalidMilitaryId;
}

std::int32_t compute_battle_attacker_advantage_pct(
    const military::MilitarySystem& mil,
    const military::ActiveBattle& b) noexcept {
    const auto* atk = mil.find_army(b.attacker_army_id);
    const auto* def = mil.find_army(b.defender_army_id);
    if (atk == nullptr || !atk->is_alive()) return 5;
    if (def == nullptr || !def->is_alive()) return 95;

    std::int64_t atk_max = 1, def_max = 1;
    const std::int64_t atk_hp = std::max<std::int64_t>(1, army_hp_pair(mil, *atk, atk_max));
    const std::int64_t def_hp = std::max<std::int64_t>(1, army_hp_pair(mil, *def, def_max));

    const auto ab = mil.evaluate_army_strength(atk->id, true, b.province_id);
    const auto db = mil.evaluate_army_strength(def->id, false, b.province_id);

    const std::int64_t atk_score =
        std::max<std::int64_t>(1, static_cast<std::int64_t>(std::max(1, ab.effective_attack)) * (40 + atk->morale)) *
        std::max<std::int64_t>(20, (atk_hp * 100LL) / std::max<std::int64_t>(1, atk_max));
    const std::int64_t def_score =
        std::max<std::int64_t>(1, static_cast<std::int64_t>(std::max(1, db.effective_defense)) * (40 + def->morale)) *
        std::max<std::int64_t>(20, (def_hp * 100LL) / std::max<std::int64_t>(1, def_max));

    const std::int64_t denom = std::max<std::int64_t>(1, atk_score + def_score);
    return clamp_pct(static_cast<std::int32_t>((atk_score * 100LL) / denom), 5, 95);
}

void render_map_combat_bubbles(
    SDL_Renderer* renderer,
    CombatUiState& ui,
    const CombatUiContext& ctx,
    int ox,
    int oy,
    int mouse_lx,
    int mouse_ly) noexcept {
    ui.last_bubbles.clear();
    if (renderer == nullptr || ctx.mil == nullptr || ctx.camera == nullptr) return;
    const auto& battles = ctx.mil->active_battles();
    if (battles.empty()) return;

    const std::uint32_t now_ms = SDL_GetTicks();
    const bool pulse = ((now_ms / 450U) % 2U) == 0U;

    for (const auto& b : battles) {
        if (!battle_visible_to_player(ctx, b)) continue;
        float wx = 0.0f, wy = 0.0f;
        if (!compute_battle_world_pos(ctx, b, wx, wy)) continue;

        int sx = 0, sy = 0;
        ctx.camera->world_to_screen(wx, wy, sx, sy);
        const int cx = sx;
        const int cy = ctx.top_bar_h + sy - 16; // Float slightly above army counters
        if (cx < -20 || cx > hud::kLogicalW + 20 ||
            cy < ctx.top_bar_h - 14 || cy > ctx.top_bar_h + ctx.map_view_h + 14) {
            continue;
        }

        const std::int32_t atk_adv = compute_battle_attacker_advantage_pct(*ctx.mil, b);
        std::int32_t show_pct = atk_adv;
        if (b.defender_nation == ctx.player_nation_id && b.attacker_nation != ctx.player_nation_id) {
            show_pct = 100 - atk_adv;
        }

        const bool is_naval = (b.domain == military::UnitDomain::Naval);
        const int bw = 28;
        const int bh = 20;
        const int bx = cx - bw / 2;
        const int by = cy - bh / 2;
        const bool hovered = (mouse_lx >= bx - 2 && mouse_lx <= bx + bw + 2 &&
                              mouse_ly >= by - 2 && mouse_ly <= by + bh + 6);
        const bool selected = (ui.open && !ui.viewing_report && ui.selected_battle_id == b.battle_id);

        ui.last_bubbles.push_back(CombatBubbleHit{b.battle_id, cx, cy, bw, bh, is_naval, show_pct});

        Color fill{186, 138, 36, 240};
        Color rim{244, 212, 118, 255};
        if (show_pct >= 58) {
            fill = Color{48, 146, 72, 240};
            rim = Color{138, 232, 150, 255};
        } else if (show_pct <= 42) {
            fill = Color{176, 52, 46, 240};
            rim = Color{244, 136, 122, 255};
        }

        const int dx = ox + bx;
        const int dy = oy + by;

        // Drop shadow + pulsing outer glow if selected/hovered
        hud::fill_rc(renderer, dx + 2, dy + 2, bw, bh, Color{8, 10, 14, 180});
        if (selected || hovered || pulse) {
            hud::draw_rc(renderer, dx - 1, dy - 1, bw + 2, bh + 2,
                         selected ? hud::kCream : (hovered ? hud::kBrass : Color{rim.r, rim.g, rim.b, 140}));
        }

        // Main HOI4 combat bubble pill + bottom pointer triangle
        hud::fill_rc(renderer, dx, dy, bw, bh, fill);
        hud::draw_rc(renderer, dx, dy, bw, bh, rim);
        // Bottom triangle pointing to battle location
        hud::fill_rc(renderer, ox + cx - 4, dy + bh, 8, 2, rim);
        hud::fill_rc(renderer, ox + cx - 2, dy + bh + 2, 4, 2, rim);
        hud::fill_rc(renderer, ox + cx - 1, dy + bh + 4, 2, 1, rim);

        // Domain top micro-stripe (blue for naval, dark brass for land, cyan for air)
        const Color dom_col = is_naval
            ? Color{64, 186, 238, 255}
            : (b.domain == military::UnitDomain::Air ? Color{212, 236, 255, 255} : Color{26, 22, 16, 220});
        hud::fill_rc(renderer, dx + 1, dy + 1, bw - 2, 3, dom_col);

        // Crisp progress % inside
        char pbuf[12];
        std::snprintf(pbuf, sizeof(pbuf), "%d", show_pct);
        const int tw = static_cast<int>(std::strlen(pbuf)) * 6;
        hud::draw_text(renderer, dx + (bw - tw) / 2, dy + 7, pbuf, hud::kCream);

        if (hovered && ctx.tooltips != nullptr) {
            TooltipCard card;
            const char* pname = province_name_safe(ctx.world, b.province_id, is_naval);
            char ttl[64];
            std::snprintf(ttl, sizeof(ttl), "%s: %.20s",
                          is_naval ? "Batalla naval" : (b.is_amphibious_assault ? "Asalto anfibio" : "Combate"),
                          pname);
            card.reset(TooltipCardKind::Action, ttl, "Clic para abrir visor táctico");
            char l1[64];
            std::snprintf(l1, sizeof(l1), "%s vs %s",
                          nation_name_safe(ctx.world, b.attacker_nation),
                          nation_name_safe(ctx.world, b.defender_nation));
            card.add_text(l1, TooltipTone::Text);
            char vbuf[32];
            std::snprintf(vbuf, sizeof(vbuf), "%d%% (R:%d)", show_pct, b.rounds);
            card.add_pair("Progreso / Ronda", vbuf, show_pct >= 58 ? TooltipTone::Good : (show_pct <= 42 ? TooltipTone::Bad : TooltipTone::Warn));
            ctx.tooltips->set_hover(mouse_lx, mouse_ly, card);
        }
    }
}

bool handle_map_combat_bubble_click(
    CombatUiState& ui,
    const CombatUiContext& ctx,
    int lx,
    int ly) noexcept {
    if (ctx.mil == nullptr) return false;
    for (auto it = ui.last_bubbles.rbegin(); it != ui.last_bubbles.rend(); ++it) {
        const int bx = it->cx - it->w / 2;
        const int by = it->cy - it->h / 2;
        if (lx >= bx - 2 && lx <= bx + it->w + 2 && ly >= by - 2 && ly <= by + it->h + 6) {
            open_combat_viewer(ui, it->battle_id, false);
            return true;
        }
    }
    return false;
}

void render_combat_ui(
    SDL_Renderer* renderer,
    const CombatUiState& ui,
    const CombatUiContext& ctx,
    int ox,
    int oy,
    int mouse_lx,
    int mouse_ly) noexcept {
    if (!ui.open || renderer == nullptr || ctx.mil == nullptr) return;

    const military::ActiveBattle* ab = ui.viewing_report ? nullptr : find_active_battle(ctx.mil, ui.selected_battle_id);
    const military::BattleReport* rep = (ab == nullptr) ? find_battle_report(ctx.mil, ui.selected_battle_id) : nullptr;
    if (ab == nullptr && rep == nullptr) {
        // Fallback: try active first, then most recent report
        ab = find_active_battle(ctx.mil, ui.selected_battle_id);
        if (ab == nullptr && !ctx.mil->active_battles().empty()) {
            ab = &ctx.mil->active_battles().front();
        } else if (ab == nullptr && ctx.mil->battle_report_count() > 0U) {
            rep = ctx.mil->recent_battle(0);
        }
    }
    if (ab == nullptr && rep == nullptr) return;

    const bool is_active = (ab != nullptr);
    const std::uint32_t bid = is_active ? ab->battle_id : rep->battle_id;
    const military::UnitDomain domain = is_active ? ab->domain : rep->domain;
    const bool is_naval = (domain == military::UnitDomain::Naval);
    const std::uint16_t pid = is_active ? ab->province_id : rep->target_province_id;
    const military::TerrainType terrain = is_active ? ab->terrain : rep->terrain;
    const std::uint8_t atk_nat = is_active ? ab->attacker_nation : rep->attacker_nation;
    const std::uint8_t def_nat = is_active ? ab->defender_nation : rep->defender_nation;
    const std::uint32_t atk_aid = is_active ? ab->attacker_army_id : rep->attacker_army_id;
    const std::uint32_t def_aid = is_active ? ab->defender_army_id : rep->defender_army_id;
    const std::int32_t rounds = is_active ? ab->rounds : rep->rounds;
    const std::int32_t def_bonus = is_active ? ab->defender_bonus_pct : rep->defender_bonus_pct;
    const bool is_amph = is_active ? ab->is_amphibious_assault : rep->is_amphibious_assault;
    const bool is_skirmish = is_active ? ab->is_road_skirmish : false;
    const auto& atk_losses = is_active ? ab->attacker_losses : rep->attacker_losses;
    const auto& def_losses = is_active ? ab->defender_losses : rep->defender_losses;
    const std::int32_t atk_lost_total = total_losses_sum(atk_losses);
    const std::int32_t def_lost_total = total_losses_sum(def_losses);
    const std::int32_t embarked_lost = is_active ? 0 : rep->embarked_casualties;

    const military::Army* atk = ctx.mil->find_army(atk_aid);
    const military::Army* def = ctx.mil->find_army(def_aid);
    const bool atk_is_player = (atk_nat == ctx.player_nation_id);
    const bool def_is_player = (def_nat == ctx.player_nation_id);

    std::int32_t atk_adv = 50;
    bool player_won = false;
    if (is_active) {
        atk_adv = compute_battle_attacker_advantage_pct(*ctx.mil, *ab);
    } else {
        const auto o = rep->outcome;
        if (o == military::BattleOutcome::AttackerVictory || o == military::BattleOutcome::DefenderRetreat) {
            atk_adv = 92;
            player_won = atk_is_player;
        } else if (o == military::BattleOutcome::DefenderVictory || o == military::BattleOutcome::AttackerRetreat) {
            atk_adv = 8;
            player_won = def_is_player;
        } else {
            atk_adv = 50;
        }
    }

    const int wx = ox + kWinX;
    const int wy = oy + kWinY;

    // Outer frame shadow + Iron Front steel/brass casing
    hud::fill_rc(renderer, wx + 4, wy + 4, kWinW, kWinH, Color{4, 6, 8, 175});
    hud::fill_rc(renderer, wx, wy, kWinW, kWinH, hud::kBgPanel);
    hud::draw_rc(renderer, wx, wy, kWinW, kWinH, hud::kBrass);
    hud::draw_rc(renderer, wx + 1, wy + 1, kWinW - 2, kWinH - 2, hud::kBorder);

    // Header bar
    hud::fill_rc(renderer, wx + 2, wy + 2, kWinW - 4, kHdrH - 2, Color{24, 34, 42, 255});
    char title[96];
    if (is_active) {
        if (is_naval) {
            std::snprintf(title, sizeof(title), "COMBATE NAVAL #%u — %s", bid, province_name_safe(ctx.world, pid, true));
        } else if (is_amph) {
            std::snprintf(title, sizeof(title), "ASALTO ANFIBIO #%u — %s", bid, province_name_safe(ctx.world, pid, false));
        } else if (is_skirmish) {
            std::snprintf(title, sizeof(title), "ESCARAMUZA #%u — EN RUTA", bid);
        } else {
            std::snprintf(title, sizeof(title), "%s #%u — %s",
                          def_is_player ? "DEFENSA" : "ATAQUE", bid, province_name_safe(ctx.world, pid, false));
        }
    } else {
        std::snprintf(title, sizeof(title), "%s #%u — %s",
                      military::battle_outcome_es(rep->outcome), bid,
                      province_name_safe(ctx.world, pid, is_naval));
    }
    const int ttw = static_cast<int>(std::strlen(title)) * 6;
    hud::draw_text(renderer, wx + (kWinW - ttw) / 2, wy + 9, title,
                   is_active ? hud::kBrass : (player_won ? hud::kGood : hud::kCream), kWinW - 210);

    const SDL_Rect m_btn{kBtnMode.x + ox, kBtnMode.y + oy, kBtnMode.w, kBtnMode.h};
    draw_btn(renderer, m_btn, is_active ? "ACTIVO" : "INFORME",
             is_active ? Color{88, 36, 32, 255} : Color{36, 56, 68, 255},
             is_active ? hud::kBad : hud::kCyan, hud::kCream, pt_in(mouse_lx, mouse_ly, kBtnMode));

    const SDL_Rect c_btn{kBtnCenter.x + ox, kBtnCenter.y + oy, kBtnCenter.w, kBtnCenter.h};
    draw_btn(renderer, c_btn, "CENTRAR", hud::kBgBtn, hud::kBorderLight, hud::kCream, pt_in(mouse_lx, mouse_ly, kBtnCenter));
    const SDL_Rect p_btn{kBtnPrev.x + ox, kBtnPrev.y + oy, kBtnPrev.w, kBtnPrev.h};
    draw_btn(renderer, p_btn, "<", hud::kBgBtn, hud::kBorderLight, hud::kCream, pt_in(mouse_lx, mouse_ly, kBtnPrev));
    const SDL_Rect n_btn{kBtnNext.x + ox, kBtnNext.y + oy, kBtnNext.w, kBtnNext.h};
    draw_btn(renderer, n_btn, ">", hud::kBgBtn, hud::kBorderLight, hud::kCream, pt_in(mouse_lx, mouse_ly, kBtnNext));
    const SDL_Rect x_btn{kBtnClose.x + ox, kBtnClose.y + oy, kBtnClose.w, kBtnClose.h};
    draw_btn(renderer, x_btn, "X", Color{84, 34, 34, 255}, hud::kBorderLight, hud::kCream, pt_in(mouse_lx, mouse_ly, kBtnClose));

    // Terrain / Ocean procedural banner
    draw_terrain_banner(renderer, wx + 8, oy + kBannerY, kWinW - 16, kBannerH, domain, terrain, !is_active, player_won);
    std::int32_t fort_lvl = 0;
    if (!is_naval && ctx.pm != nullptr && pid < (ctx.world ? ctx.world->provinces.size() : 0U)) {
        fort_lvl = static_cast<std::int32_t>(ctx.pm->building_level(pid, province::BuildingType::Fortress));
    }
    char bleft[96], bright[96];
    std::snprintf(bleft, sizeof(bleft), "RONDA %d | %s%s",
                  rounds,
                  is_naval ? "MAR ABIERTO" : military::terrain_name_es(terrain),
                  is_amph ? " [ANFIBIO]" : "");
    hud::draw_text(renderer, wx + 14, oy + kBannerY + kBannerH - 11, bleft, hud::kCream, 280);

    if (is_active) {
        std::snprintf(bright, sizeof(bright), "DEF %+d%% | FORT Nv.%d | BAJAS A:%d D:%d",
                      def_bonus, fort_lvl, atk_lost_total, def_lost_total);
    } else {
        std::snprintf(bright, sizeof(bright), "%s | BAJAS A:%d D:%d%s",
                      rep->province_captured ? "OCUPADA" : "FINALIZADO",
                      atk_lost_total, def_lost_total,
                      embarked_lost > 0 ? " (+EMB)" : "");
    }
    const int brw = static_cast<int>(std::strlen(bright)) * 6;
    hud::draw_text(renderer, wx + kWinW - 14 - brw, oy + kBannerY + kBannerH - 11, bright, hud::kBrass, 290);

    // Commander / Nation header row (Attacker left | VS center | Defender right)
    auto resolve_visible_general = [&](const military::Army* arm, bool is_p,
                                       std::int32_t& out_lvl) -> const military::GeneralSpec* {
        out_lvl = 1;
        if (arm == nullptr || arm->general_id == military::kInvalidGeneralId) return nullptr;
        bool visible = is_p || ctx.dev_mode || !ctx.filter_fog;
        if (!visible && ctx.player_nation_id != world::kNoNation) {
            bool ident = false;
            visible = ctx.mil->is_army_detected_by_nation(arm->id, ctx.player_nation_id, &ident) && ident;
        }
        if (!visible) return nullptr;
        if (const auto* gs = ctx.mil->find_general_state(arm->owner_nation, arm->general_id)) {
            out_lvl = gs->level;
        }
        return military::find_general_spec(arm->general_id);
    };
    std::int32_t atk_glvl = 1;
    std::int32_t def_glvl = 1;
    const military::GeneralSpec* atk_gspec = resolve_visible_general(atk, atk_is_player, atk_glvl);
    const military::GeneralSpec* def_gspec = resolve_visible_general(def, def_is_player, def_glvl);

    const int half_w = (kWinW - 22) / 2;
    const int rx = wx + 8 + half_w + 6;
    hud::fill_rc(renderer, wx + 8, oy + kCmdRowY, half_w, kCmdRowH, Color{24, 34, 42, 255});
    hud::draw_rc(renderer, wx + 8, oy + kCmdRowY, half_w, kCmdRowH, atk_is_player ? hud::kGood : hud::kBrassDim);
    draw_flag_1908(renderer, wx + 14, oy + kCmdRowY + 6, 38, 26, atk_nat);
    int atk_tx = wx + 58;
    if (atk_gspec != nullptr) {
        draw_general_portrait_pixel(renderer, wx + 56, oy + kCmdRowY + 6, 30, *atk_gspec);
        atk_tx = wx + 92;
        if (ctx.tooltips != nullptr && pt_in(mouse_lx, mouse_ly, SDL_Rect{kWinX + 56, kCmdRowY + 6, 30, 30})) {
            TooltipCard gc;
            gc.reset(TooltipCardKind::Info, atk_gspec->name, atk_gspec->title_es);
            for (const auto& sk : atk_gspec->skills) {
                char vb[24];
                std::snprintf(vb, sizeof(vb), "+%d%%", military::evaluate_general_skill_value(sk, atk_glvl));
                gc.add_pair(sk.name_es, vb, TooltipTone::Good);
            }
            ctx.tooltips->set_hover(ox + mouse_lx, oy + kCmdRowY + 38, gc);
        }
    }
    const int atk_tw = (wx + 8 + half_w) - atk_tx - 6;
    hud::draw_text(renderer, atk_tx, oy + kCmdRowY + 6, nation_name_safe(ctx.world, atk_nat), hud::kCream, atk_tw);
    char atk_sub[96];
    if (atk_gspec != nullptr) {
        std::snprintf(atk_sub, sizeof(atk_sub), "%s (Nv.%d)", atk_gspec->name, atk_glvl);
        hud::draw_text(renderer, atk_tx, oy + kCmdRowY + 17, atk_sub, hud::kBrass, atk_tw);
    } else {
        hud::draw_text(renderer, atk_tx, oy + kCmdRowY + 17,
                       (atk != nullptr && !atk->name.empty()) ? atk->name.c_str() : "Fuerza atacante",
                       hud::kMuted, atk_tw);
    }
    char tag_a[48];
    if (atk != nullptr) {
        std::snprintf(tag_a, sizeof(tag_a), "ATQ | %s | M:%d%% O:%d%% S:%d%%",
                      military::combat_posture_es(atk->posture), atk->morale, atk->organization, atk->supply_pct);
    } else {
        std::snprintf(tag_a, sizeof(tag_a), "ATQ | Bajas: %d | Moral ini.: %d%%",
                      atk_lost_total, is_active ? ab->attacker_morale_start : rep->attacker_morale_start);
    }
    hud::draw_text(renderer, atk_tx, oy + kCmdRowY + 29, tag_a, hud::kWarn, atk_tw);

    hud::fill_rc(renderer, rx, oy + kCmdRowY, half_w, kCmdRowH, Color{24, 34, 42, 255});
    hud::draw_rc(renderer, rx, oy + kCmdRowY, half_w, kCmdRowH, def_is_player ? hud::kGood : Color{76, 108, 128, 255});
    draw_flag_1908(renderer, rx + half_w - 44, oy + kCmdRowY + 6, 38, 26, def_nat);
    int def_tw = half_w - 58;
    if (def_gspec != nullptr) {
        draw_general_portrait_pixel(renderer, rx + half_w - 78, oy + kCmdRowY + 6, 30, *def_gspec);
        def_tw = half_w - 92;
        if (ctx.tooltips != nullptr &&
            pt_in(mouse_lx, mouse_ly, SDL_Rect{(rx - ox) + half_w - 78, kCmdRowY + 6, 30, 30})) {
            TooltipCard gc;
            gc.reset(TooltipCardKind::Info, def_gspec->name, def_gspec->title_es);
            for (const auto& sk : def_gspec->skills) {
                char vb[24];
                std::snprintf(vb, sizeof(vb), "+%d%%", military::evaluate_general_skill_value(sk, def_glvl));
                gc.add_pair(sk.name_es, vb, TooltipTone::Good);
            }
            ctx.tooltips->set_hover(ox + mouse_lx, oy + kCmdRowY + 38, gc);
        }
    }
    const char* def_nname = nation_name_safe(ctx.world, def_nat);
    hud::draw_text(renderer, rx + 8, oy + kCmdRowY + 6, def_nname, hud::kCream, def_tw);
    if (def_gspec != nullptr) {
        char def_sub[96];
        std::snprintf(def_sub, sizeof(def_sub), "%s (Nv.%d)", def_gspec->name, def_glvl);
        hud::draw_text(renderer, rx + 8, oy + kCmdRowY + 17, def_sub, hud::kBrass, def_tw);
    } else {
        hud::draw_text(renderer, rx + 8, oy + kCmdRowY + 17,
                       (def != nullptr && !def->name.empty()) ? def->name.c_str() : "Fuerza defensora",
                       hud::kMuted, def_tw);
    }
    char tag_d[48];
    if (def != nullptr) {
        std::snprintf(tag_d, sizeof(tag_d), "DEF | %s | M:%d%% O:%d%% S:%d%%",
                      military::combat_posture_es(def->posture), def->morale, def->organization, def->supply_pct);
    } else {
        std::snprintf(tag_d, sizeof(tag_d), "DEF | Bajas: %d | Moral ini.: %d%%",
                      def_lost_total, is_active ? ab->defender_morale_start : rep->defender_morale_start);
    }
    hud::draw_text(renderer, rx + 8, oy + kCmdRowY + 29, tag_d, hud::kCyan, def_tw);

    // Tug-of-war progress bar
    draw_tug_of_war_bar(renderer, wx + 8, oy + kTugY, kWinW - 16, kTugH, atk_adv, atk_is_player, def_is_player);

    // Stats comparison strip
    hud::fill_rc(renderer, wx + 8, oy + kStatsY, half_w, kStatsH, Color{18, 26, 32, 255});
    hud::draw_rc(renderer, wx + 8, oy + kStatsY, half_w, kStatsH, hud::kBorder);
    hud::fill_rc(renderer, rx, oy + kStatsY, half_w, kStatsH, Color{18, 26, 32, 255});
    hud::draw_rc(renderer, rx, oy + kStatsY, half_w, kStatsH, hud::kBorder);

    char sl1[80], sl2[80];
    if (atk != nullptr) {
        const auto br = ctx.mil->evaluate_army_strength(atk->id, true, pid);
        std::int64_t mx = 0;
        const std::int64_t cur = army_hp_pair(*ctx.mil, *atk, mx);
        std::snprintf(sl1, sizeof(sl1), "ATQ EF:%d (PILA %d%%)  UNID:%d", br.effective_attack, br.stack_efficiency_pct, atk->total_quantity());
        std::snprintf(sl2, sizeof(sl2), "HP:%lld/%lld  COMB:%+d%%  BAJAS:%d",
                      static_cast<long long>(cur), static_cast<long long>(mx), br.combined_arms_pct, atk_lost_total);
    } else {
        std::snprintf(sl1, sizeof(sl1), "ESTADO: %s", is_active ? "DESTRUIDO" : military::battle_outcome_es(rep->outcome));
        std::snprintf(sl2, sizeof(sl2), "BAJAS TOTALES: %d  (EMB:%d)", atk_lost_total, embarked_lost);
    }
    hud::draw_text(renderer, wx + 14, oy + kStatsY + 5, sl1, hud::kWarn, half_w - 12);
    hud::draw_text(renderer, wx + 14, oy + kStatsY + 16, sl2, hud::kCream, half_w - 12);

    if (def != nullptr) {
        const auto br = ctx.mil->evaluate_army_strength(def->id, false, pid);
        std::int64_t mx = 0;
        const std::int64_t cur = army_hp_pair(*ctx.mil, *def, mx);
        std::snprintf(sl1, sizeof(sl1), "DEF EF:%d (PILA %d%%)  UNID:%d", br.effective_defense, br.stack_efficiency_pct, def->total_quantity());
        std::snprintf(sl2, sizeof(sl2), "HP:%lld/%lld  COMB:%+d%%  BAJAS:%d",
                      static_cast<long long>(cur), static_cast<long long>(mx), br.combined_arms_pct, def_lost_total);
    } else {
        std::snprintf(sl1, sizeof(sl1), "ESTADO: %s", is_active ? "DESTRUIDO" : military::battle_outcome_es(rep->outcome));
        std::snprintf(sl2, sizeof(sl2), "BAJAS TOTALES: %d  (EMB:%d)", def_lost_total, embarked_lost);
    }
    hud::draw_text(renderer, rx + 6, oy + kStatsY + 5, sl1, hud::kCyan, half_w - 12);
    hud::draw_text(renderer, rx + 6, oy + kStatsY + 16, sl2, hud::kCream, half_w - 12);

    // Body: Naval HOI4 formation lanes OR side-by-side Land/Air unit lists
    if (is_naval) {
        draw_naval_battle_field(renderer, wx + 8, oy + kBodyY, kWinW - 16, kBodyH,
                                *ctx.mil, atk, def, atk_nat, def_nat, atk_losses, def_losses);
    } else {
        draw_side_summary_panel(renderer, wx + 8, oy + kBodyY, half_w, kBodyH,
                                "ATACANTE — UNIDADES", atk, *ctx.mil, atk_losses,
                                ui.scroll_left, true, false);
        draw_side_summary_panel(renderer, rx, oy + kBodyY, half_w, kBodyH,
                                "DEFENSOR — UNIDADES", def, *ctx.mil, def_losses,
                                ui.scroll_right, false, false);
    }

    // Footer action bar
    hud::fill_rc(renderer, wx + 8, oy + kFootY, kWinW - 16, kFootH, Color{18, 25, 30, 255});
    hud::draw_rc(renderer, wx + 8, oy + kFootY, kWinW - 16, kFootH, hud::kBorder);

    if (is_active) {
        if (atk != nullptr && (atk_is_player || ctx.dev_mode)) {
            draw_btn(renderer, SDL_Rect{kBtnAtkSel.x + ox, kBtnAtkSel.y + oy, kBtnAtkSel.w, kBtnAtkSel.h},
                     "SEL. ATQ", hud::kBgBtn, hud::kBorderLight, hud::kCream, pt_in(mouse_lx, mouse_ly, kBtnAtkSel));
            draw_btn(renderer, SDL_Rect{kBtnAtkRet.x + ox, kBtnAtkRet.y + oy, kBtnAtkRet.w, kBtnAtkRet.h},
                     "RETIRAR", hud::kBgBtnWarn, hud::kBad, hud::kCream, pt_in(mouse_lx, mouse_ly, kBtnAtkRet));
        }
        if (def != nullptr && (def_is_player || ctx.dev_mode)) {
            draw_btn(renderer, SDL_Rect{kBtnDefSel.x + ox, kBtnDefSel.y + oy, kBtnDefSel.w, kBtnDefSel.h},
                     "SEL. DEF", hud::kBgBtn, hud::kBorderLight, hud::kCream, pt_in(mouse_lx, mouse_ly, kBtnDefSel));
            draw_btn(renderer, SDL_Rect{kBtnDefRet.x + ox, kBtnDefRet.y + oy, kBtnDefRet.w, kBtnDefRet.h},
                     "RETIRAR", hud::kBgBtnWarn, hud::kBad, hud::kCream, pt_in(mouse_lx, mouse_ly, kBtnDefRet));
        }
        const char* hint = is_naval
            ? "ESQUEMA NAVAL | < > OTRO COMBATE"
            : "RUEDA: SCROLL | < > OTRO COMBATE";
        const int hw = static_cast<int>(std::strlen(hint)) * 6;
        hud::draw_text(renderer, wx + (kWinW - hw) / 2, oy + kFootY + 13, hint, hud::kMuted, 240);
    } else {
        draw_btn(renderer, SDL_Rect{kBtnOkClose.x + ox, kBtnOkClose.y + oy, kBtnOkClose.w, kBtnOkClose.h},
                 "OK", Color{48, 72, 54, 255}, hud::kBrass, hud::kCream, pt_in(mouse_lx, mouse_ly, kBtnOkClose));
    }
}

bool handle_combat_ui_click(
    CombatUiState& ui,
    CombatUiContext& ctx,
    int lx,
    int ly) noexcept {
    ctx.action_out = CombatUiAction::None;
    if (!ui.open || ctx.mil == nullptr) return false;
    if (lx < kWinX || lx >= kWinX + kWinW || ly < kWinY || ly >= kWinY + kWinH) {
        return false; // Let map clicks pass through outside the floating battle card
    }

    if (pt_in(lx, ly, kBtnClose)) {
        close_combat_viewer(ui);
        return true;
    }

    const auto all_ids = collect_all_battle_ids(ctx.mil);
    if (!all_ids.empty() && (pt_in(lx, ly, kBtnPrev) || pt_in(lx, ly, kBtnNext))) {
        std::size_t idx = 0;
        for (std::size_t i = 0; i < all_ids.size(); ++i) {
            if (all_ids[i] == ui.selected_battle_id) { idx = i; break; }
        }
        if (pt_in(lx, ly, kBtnPrev)) {
            idx = (idx == 0U) ? (all_ids.size() - 1U) : (idx - 1U);
        } else {
            idx = (idx + 1U) % all_ids.size();
        }
        const std::uint32_t next_id = all_ids[idx];
        const bool next_is_active = (find_active_battle(ctx.mil, next_id) != nullptr);
        open_combat_viewer(ui, next_id, !next_is_active);
        return true;
    }

    const military::ActiveBattle* ab = ui.viewing_report ? nullptr : find_active_battle(ctx.mil, ui.selected_battle_id);
    const military::BattleReport* rep = (ab == nullptr) ? find_battle_report(ctx.mil, ui.selected_battle_id) : nullptr;
    if (ab == nullptr && rep == nullptr) return true;

    if (pt_in(lx, ly, kBtnCenter)) {
        if (ab != nullptr) {
            float fx = 0.0f, fy = 0.0f;
            if (compute_battle_world_pos(ctx, *ab, fx, fy)) {
                ctx.action_out = CombatUiAction::CenterOnCoords;
                ctx.focus_wx = fx;
                ctx.focus_wy = fy;
            }
        } else if (rep != nullptr) {
            if (rep->impact_x != 0.0f || rep->impact_y != 0.0f) {
                ctx.action_out = CombatUiAction::CenterOnCoords;
                ctx.focus_wx = rep->impact_x;
                ctx.focus_wy = rep->impact_y;
            } else if (ctx.world != nullptr && rep->target_province_id < ctx.world->provinces.size()) {
                ctx.action_out = CombatUiAction::CenterOnCoords;
                ctx.focus_wx = ctx.world->provinces[rep->target_province_id].center_x;
                ctx.focus_wy = ctx.world->provinces[rep->target_province_id].center_y;
            }
        }
        return true;
    }

    if (ab != nullptr) {
        const bool atk_ok = (ab->attacker_nation == ctx.player_nation_id || ctx.dev_mode);
        const bool def_ok = (ab->defender_nation == ctx.player_nation_id || ctx.dev_mode);
        if (atk_ok && pt_in(lx, ly, kBtnAtkSel)) {
            ctx.action_out = CombatUiAction::SelectArmy;
            ctx.target_army_id = ab->attacker_army_id;
            return true;
        }
        if (atk_ok && pt_in(lx, ly, kBtnAtkRet)) {
            ctx.action_out = CombatUiAction::RetreatArmy;
            ctx.target_army_id = ab->attacker_army_id;
            return true;
        }
        if (def_ok && pt_in(lx, ly, kBtnDefSel)) {
            ctx.action_out = CombatUiAction::SelectArmy;
            ctx.target_army_id = ab->defender_army_id;
            return true;
        }
        if (def_ok && pt_in(lx, ly, kBtnDefRet)) {
            ctx.action_out = CombatUiAction::RetreatArmy;
            ctx.target_army_id = ab->defender_army_id;
            return true;
        }
    } else if (pt_in(lx, ly, kBtnOkClose)) {
        close_combat_viewer(ui);
        return true;
    }

    return true;
}

void handle_combat_ui_wheel(
    CombatUiState& ui,
    int mouse_lx,
    int mouse_ly,
    int wheel_y) noexcept {
    if (!ui.open || wheel_y == 0) return;
    if (mouse_lx < kWinX || mouse_lx >= kWinX + kWinW || mouse_ly < kWinY || mouse_ly >= kWinY + kWinH) {
        return;
    }
    const int delta = (wheel_y > 0) ? -1 : 1;
    if (mouse_lx < kWinX + kWinW / 2) {
        ui.scroll_left = std::max(0, ui.scroll_left + delta);
    } else {
        ui.scroll_right = std::max(0, ui.scroll_right + delta);
    }
}

} // namespace engine::runtime
