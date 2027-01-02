#include "engine/runtime/quick_build_ui.hpp"

#include <SDL.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>

#include "engine/military/military_renderer.hpp"
#include "engine/runtime/flags_1908.hpp"
#include "engine/runtime/hud_theme.hpp"
#include "engine/runtime/tooltip_system.hpp"

namespace engine::runtime {
namespace {

using hud::Color;

constexpr int kPanelW = 628;
constexpr int kPanelH = 404;
constexpr int kPanelX = (hud::kLogicalW - kPanelW) / 2; // 166
constexpr int kPanelY = 48;                               // 48..452

constexpr int kHeaderH = 28;
constexpr int kQueueH = 68;
constexpr int kTabsH = 24;
constexpr int kListY = kPanelY + kHeaderH + kQueueH + kTabsH; // 168
constexpr int kListH = 260;
constexpr int kRowH = 48;
constexpr int kRowGap = 4;
constexpr int kVisibleRows = 5;
constexpr int kFooterY = kListY + kListH; // 428
constexpr int kFooterH = 24;

// Flechas laterales de cambio rápido de provincia
constexpr int kArrowW = 24;
constexpr int kArrowH = 44;
constexpr int kArrowY = kPanelY + (kPanelH - kArrowH) / 2;
constexpr int kPrevArrowX = kPanelX - kArrowW - 6;
constexpr int kNextArrowX = kPanelX + kPanelW + 6;

constexpr int kBtnCityW = 58;
constexpr int kBtnCloseW = 22;
constexpr int kBtnCityX = kPanelX + kPanelW - kBtnCloseW - kBtnCityW - 10;
constexpr int kBtnCloseX = kPanelX + kPanelW - kBtnCloseW - 6;

constexpr Color kQueueBg    { 24,  28,  26, 248};
constexpr Color kRowBg      { 28,  36,  40, 250};
constexpr Color kRowAltBg   { 24,  31,  35, 250};
constexpr Color kRowLockBg  { 52,  26,  26, 248};
constexpr Color kRowHoverBg { 38,  50,  56, 255};
constexpr Color kCardEdge   { 72,  86,  86, 255};

inline bool in_rc(int mx, int my, int x, int y, int w, int h) noexcept {
    return mx >= x && mx < (x + w) && my >= y && my < (y + h);
}

inline std::uint8_t eff_nat(const QuickBuildUiContext& ctx) noexcept {
    return ctx.player_nation_id;
}

inline std::int32_t current_campaign_day(const QuickBuildUiContext& ctx) noexcept {
    if (ctx.sim == nullptr) return 1;
    return static_cast<std::int32_t>(
        std::max<std::int64_t>(0, ctx.sim->current_time()) / simulation::kSecondsPerDay) + 1;
}

inline void format_duration_es(std::int64_t secs, char* buf, std::size_t sz) noexcept {
    if (secs <= 0) {
        std::snprintf(buf, sz, "LISTO");
        return;
    }
    const std::int64_t days = secs / 86400;
    const std::int64_t hrs = (secs % 86400) / 3600;
    const std::int64_t mins = (secs % 3600) / 60;
    const std::int64_t s = secs % 60;
    if (days > 0) {
        std::snprintf(buf, sz, "%lldd %lldh %lldm",
                      static_cast<long long>(days),
                      static_cast<long long>(hrs),
                      static_cast<long long>(mins));
    } else if (hrs > 0) {
        std::snprintf(buf, sz, "%lldh %lldm",
                      static_cast<long long>(hrs),
                      static_cast<long long>(mins));
    } else if (mins > 0) {
        std::snprintf(buf, sz, "%lldm %llds",
                      static_cast<long long>(mins),
                      static_cast<long long>(s));
    } else {
        std::snprintf(buf, sz, "%llds", static_cast<long long>(s));
    }
}

inline void format_cost_val(std::int64_t v, char* buf, std::size_t sz) noexcept {
    if (v >= 100000) {
        std::snprintf(buf, sz, "%lldK", static_cast<long long>(v / 1000));
    } else if (v >= 10000) {
        std::snprintf(buf, sz, "%.1fK", static_cast<double>(v) / 1000.0);
    } else if (v >= 1000) {
        std::snprintf(buf, sz, "%lld.%lldK",
                      static_cast<long long>(v / 1000),
                      static_cast<long long>((v % 1000) / 100));
    } else {
        std::snprintf(buf, sz, "%lld", static_cast<long long>(v));
    }
}

inline bool is_coastal_prov(const QuickBuildUiContext& ctx, std::uint16_t pid) noexcept {
    if (ctx.world == nullptr || pid >= ctx.world->provinces.size()) return false;
    return ctx.world->provinces[pid].is_coastal;
}

inline bool is_valid_parcel_for_type(
    std::uint8_t parcel_idx,
    province::BuildingType bt,
    bool is_coastal) noexcept {
    if (parcel_idx == 0U || parcel_idx >= province::kMaxProvinceParcels) return false;
    const auto& lp = province::default_parcel_layout()[parcel_idx];
    if (bt == province::BuildingType::Railroad) return lp.is_rail_corridor;
    if (bt == province::BuildingType::Harbor) return lp.is_coastal_dock && is_coastal;
    return !lp.is_rail_corridor && !lp.is_coastal_dock;
}

inline std::uint8_t find_target_parcel_for_build(
    const province::ProvinceManager& pm,
    std::uint16_t pid,
    province::BuildingType bt,
    bool is_coastal,
    bool& out_exists) noexcept {
    if (const auto* existing = pm.find_building_by_type(pid, bt)) {
        out_exists = true;
        return existing->parcel_index;
    }
    out_exists = false;
    const auto* ps = pm.province_state(pid);
    if (ps == nullptr) return 0U;
    for (std::uint8_t p = 1U; p < province::kMaxProvinceParcels; ++p) {
        if (!is_valid_parcel_for_type(p, bt, is_coastal)) continue;
        if (!ps->slots[p].occupied) return p;
    }
    return 0U;
}

inline std::vector<province::BuildingType> build_catalog_order() noexcept {
    return {
        province::BuildingType::Fortress,
        province::BuildingType::Barracks,
        province::BuildingType::RecruitingOffice,
        province::BuildingType::Factory,
        province::BuildingType::Railroad,
        province::BuildingType::Harbor,
        province::BuildingType::Aerodrome
    };
}

inline std::vector<military::UnitType> units_for_tab(QuickBuildTab tab) noexcept {
    std::vector<military::UnitType> out;
    if (tab == QuickBuildTab::Land) {
        out = {
            military::UnitType::Infantry,
            military::UnitType::Cavalry,
            military::UnitType::Artillery,
            military::UnitType::ArmoredCar,
            military::UnitType::Tank,
            military::UnitType::RailroadGun
        };
    } else if (tab == QuickBuildTab::Naval) {
        out = {
            military::UnitType::Transport,
            military::UnitType::Submarine,
            military::UnitType::Cruiser,
            military::UnitType::Battleship
        };
    } else if (tab == QuickBuildTab::Air) {
        out = {
            military::UnitType::ObservationBalloon,
            military::UnitType::Fighter,
            military::UnitType::Bomber
        };
    }
    return out;
}

inline void cycle_owned_province(
    QuickBuildUiState& ui,
    QuickBuildUiContext& ctx,
    int delta) noexcept {
    if (ctx.world == nullptr || ctx.world->provinces.empty()) return;
    const std::uint8_t nat = eff_nat(ctx);
    std::vector<std::uint16_t> pool;
    if (!ctx.dev_mode && nat < ctx.world->nations.size() && !ctx.world->nations[nat].provinces.empty()) {
        pool = ctx.world->nations[nat].provinces;
    } else if (nat < ctx.world->nations.size() && !ctx.world->nations[nat].provinces.empty()) {
        pool = ctx.world->nations[nat].provinces;
    } else {
        for (const auto& p : ctx.world->provinces) pool.push_back(p.id);
    }
    if (pool.empty()) return;
    std::size_t idx = 0U;
    for (std::size_t i = 0U; i < pool.size(); ++i) {
        if (pool[i] == ui.province_id) {
            idx = i;
            break;
        }
    }
    const int n = static_cast<int>(pool.size());
    const int next_idx = ((static_cast<int>(idx) + delta) % n + n) % n;
    ui.province_id = pool[static_cast<std::size_t>(next_idx)];
    ui.scroll = 0;
    if (ctx.selected_province != nullptr) {
        *ctx.selected_province = ui.province_id;
    }
    if (ctx.map_dirty != nullptr) {
        *ctx.map_dirty = true;
    }
    ctx.action_out = QuickBuildAction::ProvinceChanged;
}

// Dibuja un icono pequeño de candado cuando un edificio o unidad está bloqueado.
void draw_lock_icon(SDL_Renderer* r, int x, int y, Color col) noexcept {
    hud::fill_rc(r, x + 2, y + 0, 5, 1, col);
    hud::fill_rc(r, x + 1, y + 1, 1, 4, col);
    hud::fill_rc(r, x + 7, y + 1, 1, 4, col);
    hud::fill_rc(r, x + 0, y + 4, 9, 6, col);
    hud::fill_rc(r, x + 4, y + 6, 1, 2, hud::kInk);
}

// Dibuja un icono pequeño de martillo para construcción.
void draw_hammer_icon(SDL_Renderer* r, int x, int y, Color col) noexcept {
    hud::fill_rc(r, x + 2, y + 1, 7, 3, col);
    hud::fill_rc(r, x + 4, y + 4, 2, 7, col);
}

// Dibuja un icono pequeño de casco/unidad militar.
void draw_helmet_icon(SDL_Renderer* r, int x, int y, Color col) noexcept {
    hud::fill_rc(r, x + 3, y + 1, 4, 2, col);
    hud::fill_rc(r, x + 1, y + 3, 8, 4, col);
    hud::fill_rc(r, x + 0, y + 7, 10, 2, col);
}

// Miniaturas estilizadas (66x40) en arte de píxeles para edificios (estilo Supremacy 1914).
void draw_building_thumbnail(
    SDL_Renderer* r,
    province::BuildingType bt,
    int x,
    int y,
    int w,
    int h,
    bool locked) noexcept {
    // Cielo y suelo base
    const Color sky = locked ? Color{56, 36, 36, 255} : Color{86, 108, 118, 255};
    const Color horizon = locked ? Color{74, 48, 46, 255} : Color{134, 146, 134, 255};
    const Color ground = locked ? Color{48, 36, 32, 255} : Color{76, 86, 62, 255};
    hud::fill_rc(r, x, y, w, h, sky);
    hud::fill_rc(r, x, y + h / 3, w, h / 3, horizon);
    hud::fill_rc(r, x, y + (h * 2) / 3, w, h - (h * 2) / 3, ground);

    const Color stone = locked ? Color{96, 86, 84, 255} : Color{154, 148, 136, 255};
    const Color stone_dark = locked ? Color{64, 56, 54, 255} : Color{102, 98, 90, 255};
    const Color brick = locked ? Color{98, 66, 62, 255} : Color{158, 128, 98, 255};
    const Color roof = locked ? Color{58, 44, 42, 255} : Color{72, 78, 82, 255};

    switch (bt) {
        case province::BuildingType::Fortress: {
            // Búnker con almenas y cañón
            hud::fill_rc(r, x + 6, y + 18, 54, 14, stone);
            hud::fill_rc(r, x + 10, y + 14, 46, 4, stone_dark);
            hud::fill_rc(r, x + 14, y + 23, 14, 4, hud::kInk);
            hud::fill_rc(r, x + 38, y + 23, 14, 4, hud::kInk);
            hud::fill_rc(r, x + 28, y + 12, 10, 4, roof);
            hud::fill_rc(r, x + 36, y + 10, 12, 2, hud::kInk);
            hud::fill_rc(r, x + 2, y + 28, w - 4, 8, Color{62, 72, 50, 255});
            break;
        }
        case province::BuildingType::Barracks: {
            // Edificio largo de ladrillo con ventanas ordenadas
            hud::fill_rc(r, x + 8, y + 14, 50, 18, brick);
            hud::fill_rc(r, x + 6, y + 11, 54, 4, roof);
            for (int i = 0; i < 6; ++i) {
                hud::fill_rc(r, x + 12 + i * 7, y + 17, 4, 5, hud::kInk);
                hud::fill_rc(r, x + 12 + i * 7, y + 24, 4, 5, hud::kInk);
            }
            hud::fill_rc(r, x + 30, y + 26, 6, 6, stone_dark);
            break;
        }
        case province::BuildingType::RecruitingOffice: {
            // Oficina cívica con frontón y bandera
            hud::fill_rc(r, x + 14, y + 15, 38, 17, stone);
            hud::fill_rc(r, x + 11, y + 12, 44, 3, roof);
            hud::fill_rc(r, x + 22, y + 9, 22, 3, stone_dark);
            hud::fill_rc(r, x + 31, y + 3, 1, 7, hud::kCream);
            hud::fill_rc(r, x + 32, y + 3, 7, 4, locked ? hud::kMuted : hud::kBrass);
            hud::fill_rc(r, x + 28, y + 23, 10, 9, hud::kInk);
            hud::fill_rc(r, x + 18, y + 18, 6, 6, hud::kInk);
            hud::fill_rc(r, x + 42, y + 18, 6, 6, hud::kInk);
            break;
        }
        case province::BuildingType::Factory: {
            // Naves industriales + dos chimeneas humeantes
            hud::fill_rc(r, x + 8, y + 18, 48, 14, stone_dark);
            hud::fill_rc(r, x + 8, y + 14, 16, 4, roof);
            hud::fill_rc(r, x + 24, y + 14, 16, 4, roof);
            hud::fill_rc(r, x + 44, y + 6, 5, 16, brick);
            hud::fill_rc(r, x + 52, y + 9, 4, 13, brick);
            if (!locked) {
                hud::fill_rc(r, x + 42, y + 2, 10, 3, Color{196, 196, 192, 190});
                hud::fill_rc(r, x + 48, y + 4, 10, 3, Color{176, 176, 172, 150});
            }
            for (int i = 0; i < 4; ++i) {
                hud::fill_rc(r, x + 12 + i * 9, y + 22, 6, 6, Color{216, 178, 92, 190});
            }
            break;
        }
        case province::BuildingType::Railroad: {
            // Vías + locomotora a vapor
            hud::fill_rc(r, x + 2, y + 28, w - 4, 2, stone_dark);
            hud::fill_rc(r, x + 2, y + 31, w - 4, 3, hud::kInk);
            for (int tx = 4; tx < w - 4; tx += 6) {
                hud::fill_rc(r, x + tx, y + 30, 3, 5, Color{92, 64, 42, 255});
            }
            hud::fill_rc(r, x + 14, y + 17, 30, 11, roof);
            hud::fill_rc(r, x + 14, y + 11, 12, 6, Color{62, 62, 66, 255});
            hud::fill_rc(r, x + 38, y + 10, 4, 7, hud::kInk);
            hud::fill_rc(r, x + 18, y + 27, 6, 5, stone_dark);
            hud::fill_rc(r, x + 28, y + 27, 6, 5, stone_dark);
            hud::fill_rc(r, x + 38, y + 27, 5, 5, stone_dark);
            if (!locked) {
                hud::fill_rc(r, x + 34, y + 4, 14, 4, Color{212, 212, 206, 180});
            }
            break;
        }
        case province::BuildingType::Harbor: {
            // Mar + muelle de piedra + casco de vapor
            hud::fill_rc(r, x, y + 20, w, h - 20, locked ? Color{44, 52, 62, 255} : Color{46, 98, 124, 255});
            hud::fill_rc(r, x, y + 22, 26, 10, stone_dark);
            hud::fill_rc(r, x + 12, y + 10, 3, 14, roof);
            hud::fill_rc(r, x + 12, y + 10, 14, 2, roof);
            hud::fill_rc(r, x + 30, y + 20, 28, 7, Color{58, 62, 68, 255});
            hud::fill_rc(r, x + 36, y + 15, 14, 5, stone);
            hud::fill_rc(r, x + 41, y + 9, 4, 6, hud::kBrass);
            break;
        }
        case province::BuildingType::Aerodrome: {
            // Hangar curvo + silueta de biplano
            hud::fill_rc(r, x + 6, y + 16, 36, 14, stone);
            hud::fill_rc(r, x + 10, y + 12, 28, 4, roof);
            hud::fill_rc(r, x + 12, y + 20, 24, 10, hud::kInk);
            hud::fill_rc(r, x + 40, y + 23, 20, 2, hud::kCream);
            hud::fill_rc(r, x + 46, y + 21, 10, 2, hud::kBrass);
            hud::fill_rc(r, x + 48, y + 17, 2, 10, hud::kCream);
            break;
        }
    }

    hud::draw_rc(r, x, y, w, h, locked ? Color{144, 68, 64, 255} : kCardEdge);
    if (locked) {
        draw_lock_icon(r, x + 4, y + 4, hud::kCream);
    }
}

void draw_unit_thumbnail(
    SDL_Renderer* r,
    military::UnitType ut,
    military::UnitDomain dom,
    int x,
    int y,
    int w,
    int h,
    bool locked) noexcept {
    Color bg1{48, 62, 54, 255};
    Color bg2{34, 44, 38, 255};
    if (dom == military::UnitDomain::Naval) {
        bg1 = Color{36, 68, 92, 255};
        bg2 = Color{24, 46, 66, 255};
    } else if (dom == military::UnitDomain::Air) {
        bg1 = Color{62, 86, 106, 255};
        bg2 = Color{40, 56, 72, 255};
    }
    if (locked) {
        bg1 = Color{58, 30, 30, 255};
        bg2 = Color{40, 20, 20, 255};
    }
    hud::fill_rc(r, x, y, w, h / 2, bg1);
    hud::fill_rc(r, x, y + h / 2, w, h - h / 2, bg2);
    // Sombra + icono militar x2 centrado
    const int ix = x + (w - 16) / 2;
    const int iy = y + (h - 16) / 2;
    military::draw_unit_icon(r, ut, ix + 1, iy + 1, Color{10, 12, 14, 220}, 2);
    military::draw_unit_icon(r, ut, ix, iy, locked ? Color{178, 148, 144, 255} : hud::kCream, 2);
    hud::draw_rc(r, x, y, w, h, locked ? Color{144, 68, 64, 255} : kCardEdge);
    if (locked) {
        draw_lock_icon(r, x + 4, y + 4, hud::kCream);
    }
}

void draw_queue_slot_circle(SDL_Renderer* r, int cx, int cy, int rad, Color fill, Color border) noexcept {
    hud::fill_rc(r, cx - rad + 2, cy - rad, (rad - 2) * 2 + 1, rad * 2 + 1, border);
    hud::fill_rc(r, cx - rad, cy - rad + 2, rad * 2 + 1, (rad - 2) * 2 + 1, border);
    hud::fill_rc(r, cx - rad + 1, cy - rad + 1, rad * 2 - 1, rad * 2 - 1, border);
    const int ir = rad - 2;
    hud::fill_rc(r, cx - ir + 1, cy - ir, (ir - 1) * 2 + 1, ir * 2 + 1, fill);
    hud::fill_rc(r, cx - ir, cy - ir + 1, ir * 2 + 1, (ir - 1) * 2 + 1, fill);
}

struct QueuePreviewItem {
    bool is_unit = false;
    province::BuildingType btype = province::BuildingType::Fortress;
    military::UnitType utype = military::UnitType::Infantry;
    std::uint8_t target_level = 1;
    std::int32_t quantity = 1;
    std::int64_t remaining_seconds = 0;
    std::uint8_t parcel_index = 0;
    std::uint32_t id = 0;
};

void collect_province_queues(
    const QuickBuildUiContext& ctx,
    std::uint16_t pid,
    bool& out_has_act_bld,
    QueuePreviewItem& out_act_bld,
    std::int64_t& out_act_bld_total,
    bool& out_has_act_unit,
    QueuePreviewItem& out_act_unit,
    std::int64_t& out_act_unit_total,
    std::vector<QueuePreviewItem>& out_next) noexcept {
    out_has_act_bld = false;
    out_has_act_unit = false;
    out_act_bld_total = 1;
    out_act_unit_total = 1;
    out_next.clear();

    if (ctx.pm == nullptr || ctx.sim == nullptr) return;
    const auto now = ctx.sim->current_time();
    const auto* ps = ctx.pm->province_state(pid);
    if (ps != nullptr) {
        for (std::size_t s = 1U; s < province::kMaxProvinceParcels; ++s) {
            const auto& sl = ps->slots[s];
            if (!sl.is_busy()) continue;
            QueuePreviewItem it;
            it.is_unit = false;
            it.btype = sl.type;
            it.target_level = sl.target_level;
            it.remaining_seconds = std::max<std::int64_t>(0, sl.build_complete_time - now);
            it.parcel_index = static_cast<std::uint8_t>(s);
            if (!out_has_act_bld) {
                out_has_act_bld = true;
                out_act_bld = it;
                out_act_bld_total = std::max<std::int64_t>(1, sl.build_complete_time - sl.build_start_time);
            } else {
                out_next.push_back(it);
            }
        }
        for (const auto& q : ps->construction_queue) {
            QueuePreviewItem it;
            it.is_unit = false;
            it.btype = q.type;
            it.target_level = q.target_level;
            it.remaining_seconds = std::max<std::int64_t>(0, q.duration_seconds);
            it.parcel_index = q.parcel_index;
            it.id = q.queue_id;
            out_next.push_back(it);
        }
    }
    if (ctx.mil != nullptr) {
        for (const auto& po : ctx.mil->production_orders()) {
            if (po.province_id != pid) continue;
            QueuePreviewItem it;
            it.is_unit = true;
            it.utype = po.unit_type;
            it.quantity = po.quantity;
            it.remaining_seconds = std::max<std::int64_t>(0, po.completion_time - now);
            it.id = po.order_id;
            if (!out_has_act_unit) {
                out_has_act_unit = true;
                out_act_unit = it;
                out_act_unit_total = std::max<std::int64_t>(1, po.completion_time - po.start_time);
            } else {
                out_next.push_back(it);
            }
        }
    }
}

void draw_cost_chips(
    SDL_Renderer* r,
    const economy::EconomySystem* econ,
    std::uint8_t pnat,
    const std::array<std::int64_t, economy::kResourceCount>& cost,
    int start_x,
    int y,
    int max_x) noexcept {
    // Mostrar primero Dinero y luego los recursos con coste > 0 (estilo Supremacy 1914)
    static constexpr std::array<economy::ResourceId, economy::kResourceCount> kOrder = {
        economy::ResourceId::Money,
        economy::ResourceId::Iron,
        economy::ResourceId::Wood,
        economy::ResourceId::Grain,
        economy::ResourceId::Fish,
        economy::ResourceId::Coal,
        economy::ResourceId::Oil,
        economy::ResourceId::Gas
    };
    int cx = start_x;
    int shown = 0;
    const auto* ne = (econ != nullptr) ? econ->nation_economy(pnat) : nullptr;
    for (auto rid : kOrder) {
        const std::size_t idx = static_cast<std::size_t>(rid);
        const std::int64_t need = cost[idx];
        if (need <= 0) continue;
        if (shown >= 4 || cx + 44 > max_x) break;
        const bool ok = (ne == nullptr) || (ne->resources[idx].stock >= need);
        hud::draw_resource_icon(r, cx, y + 4, rid);
        char vb[20];
        format_cost_val(need, vb, sizeof(vb));
        hud::draw_text(r, cx + 13, y + 6, vb, ok ? hud::kCream : hud::kBad, 36);
        cx += 50;
        ++shown;
    }
}

} // namespace

void open_quick_build_ui(
    QuickBuildUiState& ui,
    std::uint16_t province_id,
    QuickBuildTab tab) noexcept {
    ui.open = true;
    ui.province_id = province_id;
    ui.tab = tab;
    ui.scroll = 0;
    ui.feedback_msg.clear();
    ui.feedback_is_error = false;
}

void close_quick_build_ui(QuickBuildUiState& ui) noexcept {
    ui.open = false;
}

void render_quick_build_ui(
    SDL_Renderer* renderer,
    const QuickBuildUiState& ui,
    const QuickBuildUiContext& ctx,
    int ox,
    int oy,
    int mouse_lx,
    int mouse_ly) noexcept {
    if (!ui.open || renderer == nullptr || ctx.world == nullptr || ctx.pm == nullptr) return;
    const std::uint16_t pid = ui.province_id;
    if (pid >= ctx.world->provinces.size()) return;

    const auto& wp = ctx.world->provinces[pid];
    const auto* ps = ctx.pm->province_state(pid);
    const std::uint8_t pnat = eff_nat(ctx);
    const bool is_owned = (wp.nation_id == pnat) || ctx.dev_mode;

    // Atenuación sutil del fondo para destacar el menú flotante sobre el mapa
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    hud::fill_rc(renderer, ox, oy + hud::kTopBarH, hud::kLogicalW, hud::kLogicalH - hud::kTopBarH - 54,
                 Color{8, 12, 16, 118});

    const int px = ox + kPanelX;
    const int py = oy + kPanelY;

    // Sombra proyectada y marco principal
    hud::fill_rc(renderer, px + 5, py + 5, kPanelW, kPanelH, Color{0, 0, 0, 145});
    hud::draw_panel(renderer, px, py, kPanelW, kPanelH, true);

    // Flechas laterales < y > para cambiar rápido de provincia
    const bool hov_prev = in_rc(mouse_lx, mouse_ly, kPrevArrowX, kArrowY, kArrowW, kArrowH);
    const bool hov_next = in_rc(mouse_lx, mouse_ly, kNextArrowX, kArrowY, kArrowW, kArrowH);
    hud::fill_rc(renderer, ox + kPrevArrowX, oy + kArrowY, kArrowW, kArrowH,
                 hov_prev ? Color{48, 62, 66, 240} : Color{18, 24, 28, 220});
    hud::draw_rc(renderer, ox + kPrevArrowX, oy + kArrowY, kArrowW, kArrowH,
                 hov_prev ? hud::kBrass : hud::kBorder);
    hud::draw_text(renderer, ox + kPrevArrowX + 6, oy + kArrowY + 15, "<", hov_prev ? hud::kBrass : hud::kCream, 14, 2);

    hud::fill_rc(renderer, ox + kNextArrowX, oy + kArrowY, kArrowW, kArrowH,
                 hov_next ? Color{48, 62, 66, 240} : Color{18, 24, 28, 220});
    hud::draw_rc(renderer, ox + kNextArrowX, oy + kArrowY, kArrowW, kArrowH,
                 hov_next ? hud::kBrass : hud::kBorder);
    hud::draw_text(renderer, ox + kNextArrowX + 6, oy + kArrowY + 15, ">", hov_next ? hud::kBrass : hud::kCream, 14, 2);

    // 1. Cabecera: Bandera + Nombre provincia + CIUDAD + X
    hud::fill_rc(renderer, px + 1, py + 1, kPanelW - 2, kHeaderH - 1, Color{20, 27, 31, 255});
    hud::fill_rc(renderer, px + 1, py + kHeaderH - 1, kPanelW - 2, 1, hud::kBrassDim);
    draw_flag_1908(renderer, px + 8, py + 6, 24, 16, wp.nation_id);
    hud::draw_rc(renderer, px + 8, py + 6, 24, 16, hud::kBrassDim);

    char title[80];
    std::snprintf(title, sizeof(title), "%s%s",
                  wp.name.c_str(),
                  (ps != nullptr && ps->is_capital) ? " [CAPITAL]" : "");
    hud::draw_text(renderer, px + 38, py + 7, title, is_owned ? hud::kCream : hud::kMuted, 350, 2);

    // Indicador de moral en cabecera
    const int mor = (ps != nullptr) ? ps->morale : 85;
    const Color mor_c = (mor >= 70) ? hud::kGood : (mor >= 40 ? hud::kWarn : hud::kBad);
    char mtxt[24];
    std::snprintf(mtxt, sizeof(mtxt), "MORAL %d%%", mor);
    hud::draw_text(renderer, px + 438, py + 10, mtxt, mor_c, 92);

    const bool hov_city = in_rc(mouse_lx, mouse_ly, kBtnCityX, kPanelY + 5, kBtnCityW, 18);
    hud::draw_button_box(renderer, ox + kBtnCityX, py + 5, kBtnCityW, 18, "CIUDAD", false, hov_city, hud::kBrass);
    const bool hov_close = in_rc(mouse_lx, mouse_ly, kBtnCloseX, kPanelY + 5, kBtnCloseW, 18);
    hud::draw_button_box(renderer, ox + kBtnCloseX, py + 5, kBtnCloseW, 18, "X", false, hov_close, hud::kCream, hov_close);

    // 2. Franja de 3 columnas: CONSTRUCCIÓN ACTUAL | PRODUCCIÓN ACTUAL | SIGUIENTE EN COLA
    const int qy = py + kHeaderH;
    hud::fill_rc(renderer, px + 1, qy, kPanelW - 2, kQueueH, kQueueBg);
    hud::fill_rc(renderer, px + 1, qy + kQueueH - 1, kPanelW - 2, 1, hud::kBorder);

    const int col1_x = px + 1;
    const int col2_x = px + 210;
    const int col3_x = px + 418;
    hud::fill_rc(renderer, col2_x, qy + 8, 1, kQueueH - 16, Color{58, 68, 68, 255});
    hud::fill_rc(renderer, col3_x, qy + 8, 1, kQueueH - 16, Color{58, 68, 68, 255});

    bool has_act_bld = false;
    bool has_act_unit = false;
    QueuePreviewItem act_bld, act_unit;
    std::int64_t act_bld_tot = 1;
    std::int64_t act_unit_tot = 1;
    std::vector<QueuePreviewItem> next_items;
    collect_province_queues(ctx, pid, has_act_bld, act_bld, act_bld_tot,
                            has_act_unit, act_unit, act_unit_tot, next_items);

    // Col 1: Construcción actual
    hud::draw_text(renderer, col1_x + 30, qy + 8, "CONSTRUCCIÓN ACTUAL", hud::kCream, 174);
    if (has_act_bld) {
        draw_building_thumbnail(renderer, act_bld.btype, col1_x + 10, qy + 22, 46, 32, false);
        char binfo[48];
        std::snprintf(binfo, sizeof(binfo), "%s Nv%u",
                      province::building_short_es(act_bld.btype),
                      static_cast<unsigned>(act_bld.target_level));
        hud::draw_text(renderer, col1_x + 62, qy + 24, binfo, hud::kBrass, 120);
        char tbuf[32];
        format_duration_es(act_bld.remaining_seconds, tbuf, sizeof(tbuf));
        hud::draw_text(renderer, col1_x + 62, qy + 36, tbuf, hud::kCream, 120);
        const int pct = static_cast<int>(std::clamp<std::int64_t>(
            100 - (act_bld.remaining_seconds * 100) / std::max<std::int64_t>(1, act_bld_tot), 0, 100));
        hud::draw_bar(renderer, col1_x + 62, qy + 48, 114, 5, pct, hud::kGood);
        const bool hov_cx = in_rc(mouse_lx, mouse_ly, kPanelX + 184, kPanelY + kHeaderH + 24, 18, 16);
        hud::draw_button_box(renderer, col1_x + 183, qy + 24, 18, 16, "X", false, hov_cx, hud::kCream, true);
    } else {
        draw_hammer_icon(renderer, col1_x + 92, qy + 26, Color{84, 96, 96, 255});
        hud::draw_text(renderer, col1_x + 56, qy + 44, "Sin obra activa", hud::kMuted, 130);
    }

    // Col 2: Producción actual
    hud::draw_text(renderer, col2_x + 34, qy + 8, "PRODUCCIÓN ACTUAL", hud::kCream, 168);
    if (has_act_unit && ctx.mil != nullptr) {
        const auto& udef = military::unit_def(ctx.mil->config(), act_unit.utype);
        draw_unit_thumbnail(renderer, act_unit.utype, udef.domain, col2_x + 10, qy + 22, 46, 32, false);
        char uinfo[48];
        std::snprintf(uinfo, sizeof(uinfo), "%s x%d", udef.short_code, act_unit.quantity);
        hud::draw_text(renderer, col2_x + 62, qy + 24, uinfo, hud::kCyan, 118);
        char tbuf[32];
        format_duration_es(act_unit.remaining_seconds, tbuf, sizeof(tbuf));
        hud::draw_text(renderer, col2_x + 62, qy + 36, tbuf, hud::kCream, 118);
        const int pct = static_cast<int>(std::clamp<std::int64_t>(
            100 - (act_unit.remaining_seconds * 100) / std::max<std::int64_t>(1, act_unit_tot), 0, 100));
        hud::draw_bar(renderer, col2_x + 62, qy + 48, 114, 5, pct, hud::kCyan);
        const bool hov_ux = in_rc(mouse_lx, mouse_ly, kPanelX + 392, kPanelY + kHeaderH + 24, 18, 16);
        hud::draw_button_box(renderer, col2_x + 182, qy + 24, 18, 16, "X", false, hov_ux, hud::kCream, true);
    } else {
        draw_helmet_icon(renderer, col2_x + 92, qy + 26, Color{84, 96, 96, 255});
        hud::draw_text(renderer, col2_x + 56, qy + 44, "Sin producción", hud::kMuted, 130);
    }

    // Col 3: Siguiente en cola (4 nodos circulares conectados)
    hud::draw_text(renderer, col3_x + 42, qy + 8, "SIGUIENTE EN COLA", hud::kCream, 150);
    const int slot_cy = qy + 38;
    const int slot_xs[4] = {col3_x + 34, col3_x + 78, col3_x + 122, col3_x + 166};
    hud::fill_rc(renderer, slot_xs[0], slot_cy, slot_xs[3] - slot_xs[0], 2, Color{72, 82, 82, 255});
    for (int i = 0; i < 4; ++i) {
        const bool filled = (static_cast<std::size_t>(i) < next_items.size());
        draw_queue_slot_circle(renderer, slot_xs[i], slot_cy, 15,
                               filled ? Color{38, 54, 52, 255} : Color{20, 24, 24, 255},
                               filled ? hud::kBrass : Color{86, 96, 94, 255});
        if (filled) {
            const auto& qi = next_items[static_cast<std::size_t>(i)];
            if (qi.is_unit) {
                military::draw_unit_icon(renderer, qi.utype, slot_xs[i] - 4, slot_cy - 5, hud::kCyan, 1);
                char qtag[8];
                std::snprintf(qtag, sizeof(qtag), "x%d", qi.quantity);
                hud::draw_text(renderer, slot_xs[i] - 6, slot_cy + 4, qtag, hud::kCream, 20);
            } else {
                draw_hammer_icon(renderer, slot_xs[i] - 5, slot_cy - 7, hud::kBrass);
                char qtag[8];
                std::snprintf(qtag, sizeof(qtag), "%u", static_cast<unsigned>(qi.target_level));
                hud::draw_text(renderer, slot_xs[i] - 2, slot_cy + 4, qtag, hud::kCream, 12);
            }
            if (ctx.tooltips != nullptr && in_rc(mouse_lx, mouse_ly,
                                                 (slot_xs[i] - ox) - 15, (slot_cy - oy) - 15, 30, 30)) {
                TooltipCard tc;
                if (qi.is_unit && ctx.mil != nullptr) {
                    const auto& ud = military::unit_def(ctx.mil->config(), qi.utype);
                    tc.reset(TooltipCardKind::Info, ud.name_es, "Orden en cola");
                    char qb[24];
                    std::snprintf(qb, sizeof(qb), "x%d", qi.quantity);
                    tc.add_pair("Cantidad", qb, TooltipTone::Cyan);
                } else {
                    tc.reset(TooltipCardKind::Info, province::building_name_es(qi.btype), "En cola de obra");
                    char lb[24];
                    std::snprintf(lb, sizeof(lb), "Nv %u", static_cast<unsigned>(qi.target_level));
                    tc.add_pair("Nivel objetivo", lb, TooltipTone::Brass);
                }
                char tbuf[32];
                format_duration_es(qi.remaining_seconds, tbuf, sizeof(tbuf));
                tc.add_pair("Tiempo est.", tbuf, TooltipTone::Text);
                ctx.tooltips->set_hover(slot_xs[i], slot_cy - 18, tc);
            }
        }
    }
    if (next_items.size() > 4U) {
        char more[12];
        std::snprintf(more, sizeof(more), "+%zu", next_items.size() - 4U);
        hud::draw_text(renderer, col3_x + 184, slot_cy - 3, more, hud::kBrass, 24);
    }

    // 3. Barra de pestañas: EDIFICIOS | TIERRA | MAR | AIRE
    const int ty = py + kHeaderH + kQueueH;
    hud::fill_rc(renderer, px + 1, ty, kPanelW - 2, kTabsH, Color{18, 24, 28, 255});
    hud::fill_rc(renderer, px + 1, ty + kTabsH - 1, kPanelW - 2, 1, hud::kBorder);
    static constexpr const char* kTabNames[4] = {"EDIFICIOS", "TIERRA", "MAR", "AIRE"};
    constexpr int kTabW = 112;
    for (int t = 0; t < 4; ++t) {
        const int tx = px + 8 + t * (kTabW + 4);
        const bool active = (static_cast<int>(ui.tab) == t);
        const bool hov = in_rc(mouse_lx, mouse_ly, kPanelX + 8 + t * (kTabW + 4), kPanelY + kHeaderH + kQueueH, kTabW, kTabsH);
        if (active) {
            hud::fill_rc(renderer, tx, ty + 1, kTabW, kTabsH - 1, Color{34, 44, 48, 255});
            hud::fill_rc(renderer, tx, ty + kTabsH - 3, kTabW, 3, hud::kCream);
        } else if (hov) {
            hud::fill_rc(renderer, tx, ty + 1, kTabW, kTabsH - 2, Color{26, 36, 40, 255});
        }
        const Color ic_col = active ? hud::kBrass : hud::kMuted;
        if (t == 0) draw_hammer_icon(renderer, tx + 10, ty + 6, ic_col);
        else if (t == 1) military::draw_unit_icon(renderer, military::UnitType::Infantry, tx + 10, ty + 7, ic_col, 1);
        else if (t == 2) military::draw_unit_icon(renderer, military::UnitType::Cruiser, tx + 10, ty + 7, ic_col, 1);
        else military::draw_unit_icon(renderer, military::UnitType::Fighter, tx + 10, ty + 7, ic_col, 1);
        hud::draw_text(renderer, tx + 26, ty + 8, kTabNames[t], active ? hud::kCream : hud::kMuted, kTabW - 30);
    }

    // 4. Lista desplazable de edificios o unidades
    const int ly_base = oy + kListY;
    hud::fill_rc(renderer, px + 1, ly_base, kPanelW - 2, kListH, Color{16, 22, 26, 255});

    int total_items = 0;
    const bool coastal = is_coastal_prov(ctx, pid);
    const std::int32_t cur_day = current_campaign_day(ctx);

    if (ui.tab == QuickBuildTab::Buildings) {
        const auto catalog = build_catalog_order();
        total_items = static_cast<int>(catalog.size());
        const int max_scroll = std::max(0, total_items - kVisibleRows);
        const int start_i = std::clamp(ui.scroll, 0, max_scroll);
        for (int r = 0; r < kVisibleRows && (start_i + r) < total_items; ++r) {
            const auto bt = catalog[static_cast<std::size_t>(start_i + r)];
            const auto& spec = province::building_spec(bt);
            bool exists = false;
            const std::uint8_t target_parcel = find_target_parcel_for_build(*ctx.pm, pid, bt, coastal, exists);
            const auto* slot = exists ? ctx.pm->find_parcel(pid, target_parcel) : nullptr;
            std::uint8_t base_lvl = (slot != nullptr) ? (slot->is_busy() ? slot->target_level : slot->level) : 0U;
            if (ps != nullptr) {
                for (const auto& q : ps->construction_queue) {
                    if (q.type == bt && q.target_level > base_lvl) base_lvl = q.target_level;
                }
            }
            const bool is_max = (base_lvl >= spec.max_level);
            const std::uint8_t next_lvl = is_max ? spec.max_level : static_cast<std::uint8_t>(base_lvl + 1U);
            const auto cost = ctx.pm->calculate_build_cost(bt, next_lvl);
            const std::int64_t dur_sec = ctx.pm->calculate_build_duration_seconds(bt, next_lvl, pid);
            const bool can_pay = is_owned && (ctx.econ == nullptr || ctx.econ->can_afford(pnat, cost));

            std::string lock_reason;
            bool available = is_owned && !is_max;
            if (!is_owned) {
                lock_reason = "Provincia ajena";
            } else if (is_max) {
                lock_reason = "Nivel máximo";
            } else if (cur_day < spec.unlock_day) {
                char yb[32];
                std::snprintf(yb, sizeof(yb), "Disp. Día %d", spec.unlock_day);
                lock_reason = yb;
                available = false;
            } else if (spec.requires_coast && !coastal) {
                lock_reason = "Requiere costa";
                available = false;
            } else if (!exists && target_parcel == 0U) {
                lock_reason = "Sin parcelas";
                available = false;
            } else if (!exists) {
                std::string rsn;
                if (!ctx.pm->can_build_in_parcel(pnat, pid, target_parcel, bt, &rsn)) {
                    lock_reason = rsn;
                    available = false;
                }
            }

            const int ry = ly_base + 2 + r * (kRowH + kRowGap);
            const int lry = kListY + 2 + r * (kRowH + kRowGap);
            const bool hov = in_rc(mouse_lx, mouse_ly, kPanelX + 4, lry, kPanelW - 14, kRowH);
            const Color bg = !available ? kRowLockBg : (hov ? kRowHoverBg : ((r % 2 == 0) ? kRowBg : kRowAltBg));
            hud::fill_rc(renderer, px + 4, ry, kPanelW - 14, kRowH, bg);
            hud::draw_rc(renderer, px + 4, ry, kPanelW - 14, kRowH, hov ? hud::kBrassDim : Color{44, 56, 60, 255});

            draw_building_thumbnail(renderer, bt, px + 8, ry + 4, 66, 40, !available && !is_max);

            hud::draw_text(renderer, px + 82, ry + 9, province::building_name_es(bt),
                           available ? hud::kCream : Color{214, 184, 180, 255}, 148);
            char lvl_buf[36];
            if (is_max) {
                std::snprintf(lvl_buf, sizeof(lvl_buf), "Nivel %u/%u (MAX)",
                              static_cast<unsigned>(base_lvl), static_cast<unsigned>(spec.max_level));
            } else if (!available && !lock_reason.empty()) {
                std::snprintf(lvl_buf, sizeof(lvl_buf), "%s", lock_reason.c_str());
            } else {
                std::snprintf(lvl_buf, sizeof(lvl_buf), "Nivel %u -> %u",
                              static_cast<unsigned>(base_lvl), static_cast<unsigned>(next_lvl));
            }
            hud::draw_text(renderer, px + 82, ry + 26, lvl_buf,
                           is_max ? hud::kGood : (!available ? hud::kWarn : hud::kMuted), 148);

            // Costes con iconos (rojo si faltan recursos)
            draw_cost_chips(renderer, ctx.econ, pnat, cost, px + 232, ry + 16, px + 432);

            // Duración y efecto de moral
            char dbuf[32];
            format_duration_es(dur_sec, dbuf, sizeof(dbuf));
            hud::draw_text(renderer, px + 434, ry + 10, dbuf, hud::kCream, 82);
            if (spec.target_morale_bonus_per_level > 0) {
                char mb[28];
                std::snprintf(mb, sizeof(mb), "Moral +%d/nv", spec.target_morale_bonus_per_level);
                hud::draw_text(renderer, px + 434, ry + 26, mb, hud::kGood, 84);
            } else if (spec.flat_morale_on_complete > 0) {
                char mb[28];
                std::snprintf(mb, sizeof(mb), "Moral +%d", spec.flat_morale_on_complete);
                hud::draw_text(renderer, px + 434, ry + 26, mb, hud::kGood, 84);
            } else if (mor < 50) {
                hud::draw_text(renderer, px + 434, ry + 26, "Moral baja", hud::kBad, 84);
            }

            // Botón de acción (1 clic)
            const int bx = px + kPanelW - 102;
            const int by = ry + 12;
            const bool hov_b = in_rc(mouse_lx, mouse_ly, kPanelX + kPanelW - 102, lry + 12, 86, 24);
            const bool enq = available && ctx.pm->has_active_construction(pid);
            const char* blbl = is_max ? "MAX"
                             : (!available ? "BLOQ."
                             : (!can_pay ? "FALTAN $"
                             : (enq ? "ENCOLAR" : (exists ? "MEJORAR" : "CONSTR."))));
            hud::draw_button_box(renderer, bx, by, 86, 24, blbl,
                                 false, hov_b && available,
                                 (available && can_pay) ? (enq ? hud::kBrass : hud::kGood) : hud::kMuted,
                                 available && !can_pay);

            if (ctx.tooltips != nullptr && hov) {
                TooltipCard tc;
                tc.reset(TooltipCardKind::Action, province::building_name_es(bt),
                         available ? (enq ? "Se añadirá a la cola" : "Inicio inmediato") : lock_reason.c_str());
                tc.add_wrap(spec.summary_es, TooltipTone::Text);
                tc.add_pair("Duración", dbuf, TooltipTone::Brass);
                if (!available && !lock_reason.empty()) {
                    tc.add_pair("Bloqueado", lock_reason.c_str(), TooltipTone::Bad);
                } else if (!can_pay) {
                    tc.add_pair("Recursos", "Insuficientes en tesorería", TooltipTone::Bad);
                }
                ctx.tooltips->set_hover(px + 220, ry - 4, tc);
            }
        }
    } else if (ctx.mil != nullptr) {
        const auto units = units_for_tab(ui.tab);
        total_items = static_cast<int>(units.size());
        const int max_scroll = std::max(0, total_items - kVisibleRows);
        const int start_i = std::clamp(ui.scroll, 0, max_scroll);
        for (int r = 0; r < kVisibleRows && (start_i + r) < total_items; ++r) {
            const auto ut = units[static_cast<std::size_t>(start_i + r)];
            const auto& udef = military::unit_def(ctx.mil->config(), ut);
            std::int64_t eff_sec = udef.production_time_seconds;
            const char* deny = nullptr;
            const bool can_rec = is_owned &&
                ctx.pm->can_recruit_unit_in_province(pnat, pid, ut, udef.production_time_seconds, eff_sec, &deny);
            const bool can_pay = is_owned && (ctx.econ == nullptr || ctx.econ->can_afford(pnat, udef.build_cost));

            const int ry = ly_base + 2 + r * (kRowH + kRowGap);
            const int lry = kListY + 2 + r * (kRowH + kRowGap);
            const bool hov = in_rc(mouse_lx, mouse_ly, kPanelX + 4, lry, kPanelW - 14, kRowH);
            const Color bg = !can_rec ? kRowLockBg : (hov ? kRowHoverBg : ((r % 2 == 0) ? kRowBg : kRowAltBg));
            hud::fill_rc(renderer, px + 4, ry, kPanelW - 14, kRowH, bg);
            hud::draw_rc(renderer, px + 4, ry, kPanelW - 14, kRowH, hov ? hud::kBrassDim : Color{44, 56, 60, 255});

            draw_unit_thumbnail(renderer, ut, udef.domain, px + 8, ry + 4, 66, 40, !can_rec);

            hud::draw_text(renderer, px + 82, ry + 9, udef.name_es,
                           can_rec ? hud::kCream : Color{214, 184, 180, 255}, 148);
            char stbuf[48];
            if (!can_rec && deny != nullptr) {
                std::snprintf(stbuf, sizeof(stbuf), "%s", deny);
            } else {
                std::snprintf(stbuf, sizeof(stbuf), "ATQ %d  DEF %d", udef.attack, udef.defense);
            }
            hud::draw_text(renderer, px + 82, ry + 26, stbuf, can_rec ? hud::kMuted : hud::kWarn, 148);

            draw_cost_chips(renderer, ctx.econ, pnat, udef.build_cost, px + 232, ry + 16, px + 432);

            char dbuf[32];
            format_duration_es(eff_sec, dbuf, sizeof(dbuf));
            hud::draw_text(renderer, px + 434, ry + 10, dbuf, hud::kCream, 82);
            char hpbuf[24];
            std::snprintf(hpbuf, sizeof(hpbuf), "VIDA %d", udef.max_hp);
            hud::draw_text(renderer, px + 434, ry + 26, hpbuf, hud::kCyan, 82);

            const int bx = px + kPanelW - 102;
            const int by = ry + 12;
            const bool hov_b = in_rc(mouse_lx, mouse_ly, kPanelX + kPanelW - 102, lry + 12, 86, 24);
            const char* blbl = !can_rec ? "BLOQ." : (!can_pay ? "FALTAN $" : "PRODUC.");
            hud::draw_button_box(renderer, bx, by, 86, 24, blbl,
                                 false, hov_b && can_rec,
                                 (can_rec && can_pay) ? hud::kCyan : hud::kMuted,
                                 can_rec && !can_pay);

            if (ctx.tooltips != nullptr && hov) {
                TooltipCard tc;
                tc.reset(TooltipCardKind::Action, udef.name_es,
                         can_rec ? "Reclutamiento disponible" : (deny != nullptr ? deny : "Bloqueado"));
                tc.add_wrap(udef.description_es, TooltipTone::Text);
                tc.add_pair("Tiempo", dbuf, TooltipTone::Brass);
                if (!can_rec && deny != nullptr) {
                    tc.add_pair("Requisito", deny, TooltipTone::Bad);
                } else if (!can_pay) {
                    tc.add_pair("Recursos", "Insuficientes en tesorería", TooltipTone::Bad);
                }
                ctx.tooltips->set_hover(px + 220, ry - 4, tc);
            }
        }
    }

    // Barra de scroll vertical si hay más elementos que filas visibles
    if (total_items > kVisibleRows) {
        const int sb_x = px + kPanelW - 8;
        const int sb_y = ly_base + 4;
        const int sb_h = kListH - 8;
        hud::fill_rc(renderer, sb_x, sb_y, 5, sb_h, Color{24, 30, 34, 255});
        const int max_scroll = std::max(1, total_items - kVisibleRows);
        const int thumb_h = std::max(24, (sb_h * kVisibleRows) / total_items);
        const int thumb_y = sb_y + (std::clamp(ui.scroll, 0, max_scroll) * (sb_h - thumb_h)) / max_scroll;
        hud::fill_rc(renderer, sb_x, thumb_y, 5, thumb_h, hud::kBrassDim);
    }

    // 5. Pie de feedback / ayuda
    const int fy = oy + kFooterY;
    hud::fill_rc(renderer, px + 1, fy, kPanelW - 2, kFooterH - 1, Color{20, 26, 30, 255});
    hud::fill_rc(renderer, px + 1, fy, kPanelW - 2, 1, hud::kBorder);
    const bool show_fb = !ui.feedback_msg.empty() && (SDL_GetTicks() - ui.feedback_ms < 5000U);
    if (show_fb) {
        hud::draw_text(renderer, px + 10, fy + 8, ui.feedback_msg.c_str(),
                       ui.feedback_is_error ? hud::kBad : hud::kGood, kPanelW - 20);
    } else {
        hud::draw_text(renderer, px + 10, fy + 8,
                       "Flechas < >: cambiar provincia  |  Rueda: desplazar  |  ESC: cerrar",
                       hud::kMuted, kPanelW - 20);
    }
}

bool handle_quick_build_ui_click(
    QuickBuildUiState& ui,
    QuickBuildUiContext& ctx,
    int lx,
    int ly) noexcept {
    if (!ui.open || ctx.world == nullptr || ctx.pm == nullptr) return false;
    ctx.action_out = QuickBuildAction::None;
    ctx.action_msg.clear();

    // Flechas laterales de cambio de provincia
    if (in_rc(lx, ly, kPrevArrowX, kArrowY, kArrowW, kArrowH)) {
        cycle_owned_province(ui, ctx, -1);
        return true;
    }
    if (in_rc(lx, ly, kNextArrowX, kArrowY, kArrowW, kArrowH)) {
        cycle_owned_province(ui, ctx, 1);
        return true;
    }

    // Clic fuera del panel: cerrar limpiamente
    if (!in_rc(lx, ly, kPanelX, kPanelY, kPanelW, kPanelH)) {
        close_quick_build_ui(ui);
        return true;
    }

    const std::uint16_t pid = ui.province_id;
    const std::uint8_t pnat = eff_nat(ctx);

    // Cabecera: CIUDAD y X
    if (in_rc(lx, ly, kBtnCloseX, kPanelY + 5, kBtnCloseW, 18)) {
        close_quick_build_ui(ui);
        return true;
    }
    if (in_rc(lx, ly, kBtnCityX, kPanelY + 5, kBtnCityW, 18)) {
        ctx.action_out = QuickBuildAction::OpenCityView;
        close_quick_build_ui(ui);
        return true;
    }

    // Botones X para cancelar obra activa o producción actual en la franja superior
    bool has_act_bld = false;
    bool has_act_unit = false;
    QueuePreviewItem act_bld, act_unit;
    std::int64_t t1 = 1, t2 = 1;
    std::vector<QueuePreviewItem> next_items;
    collect_province_queues(ctx, pid, has_act_bld, act_bld, t1, has_act_unit, act_unit, t2, next_items);

    if (has_act_bld && in_rc(lx, ly, kPanelX + 184, kPanelY + kHeaderH + 24, 18, 16)) {
        std::string msg;
        const auto err = ctx.pm->cancel_construction(pnat, pid, act_bld.parcel_index, 0U, &msg);
        ui.feedback_msg = msg.empty() ? ctx.pm->last_status_message() : msg;
        ui.feedback_is_error = !err.is_ok();
        ui.feedback_ms = SDL_GetTicks();
        ctx.action_out = err.is_ok() ? QuickBuildAction::FeedbackSuccess : QuickBuildAction::FeedbackError;
        ctx.action_msg = ui.feedback_msg;
        return true;
    }
    if (has_act_unit && ctx.mil != nullptr && in_rc(lx, ly, kPanelX + 392, kPanelY + kHeaderH + 24, 18, 16)) {
        const auto err = ctx.mil->cancel_production_order(act_unit.id, 75);
        ui.feedback_msg = err.is_ok() ? ctx.mil->last_status_message() : (err.message != nullptr ? err.message : "Error");
        ui.feedback_is_error = !err.is_ok();
        ui.feedback_ms = SDL_GetTicks();
        ctx.action_out = err.is_ok() ? QuickBuildAction::FeedbackSuccess : QuickBuildAction::FeedbackError;
        ctx.action_msg = ui.feedback_msg;
        return true;
    }

    // Pestañas: EDIFICIOS | TIERRA | MAR | AIRE
    constexpr int kTabW = 112;
    const int tab_y = kPanelY + kHeaderH + kQueueH;
    for (int t = 0; t < 4; ++t) {
        if (in_rc(lx, ly, kPanelX + 8 + t * (kTabW + 4), tab_y, kTabW, kTabsH)) {
            ui.tab = static_cast<QuickBuildTab>(t);
            ui.scroll = 0;
            return true;
        }
    }

    // Filas de acción rápida
    const bool coastal = is_coastal_prov(ctx, pid);
    if (ui.tab == QuickBuildTab::Buildings) {
        const auto catalog = build_catalog_order();
        const int max_scroll = std::max(0, static_cast<int>(catalog.size()) - kVisibleRows);
        const int start_i = std::clamp(ui.scroll, 0, max_scroll);
        for (int r = 0; r < kVisibleRows && (start_i + r) < static_cast<int>(catalog.size()); ++r) {
            const int lry = kListY + 2 + r * (kRowH + kRowGap);
            if (!in_rc(lx, ly, kPanelX + kPanelW - 102, lry + 12, 86, 24)) continue;
            const auto bt = catalog[static_cast<std::size_t>(start_i + r)];
            bool exists = false;
            const std::uint8_t target_parcel = find_target_parcel_for_build(*ctx.pm, pid, bt, coastal, exists);
            std::string reason;
            core::Error err = core::Error::ok();
            if (exists) {
                err = ctx.pm->upgrade_building(pnat, pid, target_parcel, &reason);
            } else if (target_parcel != 0U) {
                err = ctx.pm->start_building(pnat, pid, target_parcel, bt, &reason);
            } else {
                reason = "No hay parcelas libres compatibles en esta provincia.";
                err = core::Error::make(core::ErrorCode::InvalidState, reason.c_str());
            }
            ui.feedback_msg = reason.empty() ? ctx.pm->last_status_message() : reason;
            ui.feedback_is_error = !err.is_ok();
            ui.feedback_ms = SDL_GetTicks();
            ctx.action_out = err.is_ok() ? QuickBuildAction::FeedbackSuccess : QuickBuildAction::FeedbackError;
            ctx.action_msg = ui.feedback_msg;
            return true;
        }
    } else if (ctx.mil != nullptr) {
        const auto units = units_for_tab(ui.tab);
        const int max_scroll = std::max(0, static_cast<int>(units.size()) - kVisibleRows);
        const int start_i = std::clamp(ui.scroll, 0, max_scroll);
        for (int r = 0; r < kVisibleRows && (start_i + r) < static_cast<int>(units.size()); ++r) {
            const int lry = kListY + 2 + r * (kRowH + kRowGap);
            if (!in_rc(lx, ly, kPanelX + kPanelW - 102, lry + 12, 86, 24)) continue;
            const auto ut = units[static_cast<std::size_t>(start_i + r)];
            const auto err = ctx.mil->order_unit_production(pnat, pid, ut, 1);
            ui.feedback_msg = err.is_ok()
                ? ctx.mil->last_status_message()
                : (err.message != nullptr && err.message[0] != '\0' ? err.message : ctx.mil->last_status_message());
            ui.feedback_is_error = !err.is_ok();
            ui.feedback_ms = SDL_GetTicks();
            ctx.action_out = err.is_ok() ? QuickBuildAction::FeedbackSuccess : QuickBuildAction::FeedbackError;
            ctx.action_msg = ui.feedback_msg;
            return true;
        }
    }

    return true;
}

void handle_quick_build_ui_wheel(
    QuickBuildUiState& ui,
    const QuickBuildUiContext& ctx,
    int wheel_y) noexcept {
    if (!ui.open) return;
    int total = 0;
    if (ui.tab == QuickBuildTab::Buildings) {
        total = static_cast<int>(build_catalog_order().size());
    } else if (ctx.mil != nullptr) {
        total = static_cast<int>(units_for_tab(ui.tab).size());
    }
    const int max_scroll = std::max(0, total - kVisibleRows);
    ui.scroll = std::clamp(ui.scroll - wheel_y, 0, max_scroll);
}

} // namespace engine::runtime
