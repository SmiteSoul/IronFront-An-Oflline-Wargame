#include "engine/runtime/province_ui.hpp"

#include <SDL.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>

#include "engine/military/military_data.hpp"
#include "engine/military/unit_sprites_16bit.hpp"
#include "engine/platform/bitmap_font.hpp"
#include "engine/runtime/tooltip_system.hpp"

namespace engine::runtime {

namespace {

using engine::graphics::Color;

constexpr int kTopY = 22;
constexpr int kPanelH = 490;
constexpr int kLeftW = 256;
constexpr int kCenterX = 256;
constexpr int kCenterW = 448;
constexpr int kRightX = 704;
constexpr int kRightW = 256;

constexpr Color kBgDark{18, 26, 31, 255};
constexpr Color kBgSub{26, 36, 42, 255};
constexpr Color kBorder{64, 82, 86, 255};
constexpr Color kBtnIdle{34, 46, 54, 255};
constexpr Color kBtnAct{56, 84, 68, 255};
constexpr Color kBtnWarn{102, 42, 38, 255};
constexpr Color kCream{232, 226, 208, 255};
constexpr Color kMuted{148, 164, 168, 255};
constexpr Color kBrass{218, 184, 98, 255};
constexpr Color kGood{116, 212, 130, 255};
constexpr Color kWarn{236, 98, 84, 255};
constexpr Color kCyan{108, 206, 228, 255};

std::uint8_t effective_player_nat(const ProvinceUiContext& ctx) noexcept {
    if (ctx.dev_mode && ctx.selected_nation != nullptr) return *ctx.selected_nation;
    return ctx.player_nation_id;
}

bool is_multi_selected(const ProvinceUiState& ui, std::uint16_t pid) noexcept {
    for (std::uint16_t id : ui.multi_selected) {
        if (id == pid) return true;
    }
    return false;
}

void toggle_multi_select(ProvinceUiState& ui, std::uint16_t pid) noexcept {
    for (std::size_t i = 0; i < ui.multi_selected.size(); ++i) {
        if (ui.multi_selected[i] == pid) {
            ui.multi_selected.erase(ui.multi_selected.begin() + static_cast<std::ptrdiff_t>(i));
            return;
        }
    }
    ui.multi_selected.push_back(pid);
}

constexpr std::array<military::UnitType, 12> kCityRecruitableUnits = {{
    military::UnitType::Infantry,
    military::UnitType::Cavalry,
    military::UnitType::Artillery,
    military::UnitType::ArmoredCar,
    military::UnitType::Tank,
    military::UnitType::Submarine,
    military::UnitType::Cruiser,
    military::UnitType::Battleship,
    military::UnitType::Fighter,
    military::UnitType::Bomber,
    military::UnitType::RailroadGun,
    military::UnitType::ObservationBalloon
}};

struct UiRect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

bool in_rect(int px, int py, UiRect r) noexcept {
    return px >= r.x && px < (r.x + r.w) && py >= r.y && py < (r.y + r.h);
}

void set_c(SDL_Renderer* renderer, Color c) noexcept {
    SDL_SetRenderDrawColor(renderer, c.r, c.g, c.b, c.a);
}

void draw_txt(
    SDL_Renderer* renderer,
    int x,
    int y,
    const char* text,
    Color c,
    int max_w = 240) noexcept {
    if (renderer == nullptr || text == nullptr) return;
    set_c(renderer, c);
    const char* p = text;
    int cx = x;
    while (*p != '\0') {
        const std::uint32_t cp = engine::platform::next_utf8_codepoint(p);
        if (cp == '\n') break;
        if (max_w > 0 && (cx + 5 - x) > max_w) break;
        const std::uint8_t* glyph = engine::platform::get_glyph_5x7_cp(cp);
        if (glyph != nullptr) {
            for (int row = 0; row < 7; ++row) {
                const std::uint8_t bits = glyph[row];
                for (int col = 0; col < 5; ++col) {
                    if ((bits & (0x10U >> col)) != 0U) {
                        SDL_RenderDrawPoint(renderer, cx + col, y + row);
                    }
                }
            }
        }
        cx += 6;
    }
}

void draw_btn(
    SDL_Renderer* renderer,
    UiRect r,
    const char* label,
    bool active,
    Color fg,
    bool warn_bg = false) noexcept {
    const SDL_Rect sr{r.x, r.y, r.w, r.h};
    set_c(renderer, warn_bg ? kBtnWarn : (active ? kBtnAct : kBtnIdle));
    SDL_RenderFillRect(renderer, &sr);
    set_c(renderer, active ? kBrass : kBorder);
    SDL_RenderDrawRect(renderer, &sr);
    const int tw = engine::platform::utf8_glyph_count(label) * 6 - 1;
    draw_txt(renderer, r.x + std::max(2, (r.w - tw) / 2), r.y + std::max(2, (r.h - 7) / 2),
             label, fg, r.w - 4);
}

void format_cost_short(
    const std::array<std::int64_t, engine::economy::kResourceCount>& cost,
    char* buf,
    std::size_t sz) noexcept {
    static constexpr const char* kTags[engine::economy::kResourceCount] = {
        "G", "P", "M", "H", "C", "Pt", "Gs", "$"
    };
    buf[0] = '\0';
    std::size_t pos = 0;
    for (std::size_t i = 0; i < engine::economy::kResourceCount; ++i) {
        if (cost[i] <= 0) continue;
        const int n = std::snprintf(
            buf + pos, (pos < sz) ? (sz - pos) : 0U,
            "%s%s:%lld", (pos > 0) ? " " : "", kTags[i], static_cast<long long>(cost[i]));
        if (n > 0) pos += static_cast<std::size_t>(n);
        if (pos >= sz) break;
    }
    if (pos == 0) std::snprintf(buf, sz, "Gratis");
}

void format_compact_cost(
    const std::array<std::int64_t, engine::economy::kResourceCount>& cost,
    char* buf,
    std::size_t sz) noexcept {
    buf[0] = '\0';
    static constexpr const char* kTags[engine::economy::kResourceCount] = {
        "GRA", "PES", "MAD", "HIE", "CAR", "PET", "GAS", "$"
    };
    std::size_t pos = 0;
    for (std::size_t i = 0; i < engine::economy::kResourceCount; ++i) {
        if (cost[i] <= 0) continue;
        const int n = std::snprintf(
            buf + pos, (pos < sz) ? (sz - pos) : 0U,
            "%s%s:%lld", (pos > 0) ? " " : "", kTags[i], static_cast<long long>(cost[i]));
        if (n > 0) pos += static_cast<std::size_t>(n);
        if (pos >= sz) break;
    }
    if (pos == 0) std::snprintf(buf, sz, "Sin coste");
}

std::int32_t count_garrison_units(const engine::military::MilitarySystem& mil, std::uint16_t pid) noexcept {
    std::int32_t sum = 0;
    for (const auto& a : mil.armies()) {
        if (a.is_alive() && a.location_province == pid) {
            sum += a.total_quantity();
        }
    }
    return sum;
}

std::vector<std::uint16_t> build_sorted_province_list(
    const ProvinceUiState& ui,
    const ProvinceUiContext& ctx) {
    std::vector<std::uint16_t> list;
    if (ctx.world == nullptr) return list;
    const std::uint8_t sel_nat = effective_player_nat(ctx);
    const bool show_all = ctx.dev_mode && ui.list_all_world;
    for (const auto& wp : ctx.world->provinces) {
        if (!show_all && wp.nation_id != sel_nat) continue;
        if (ui.filter_occupied_only && ctx.pm != nullptr) {
            const auto* ps = ctx.pm->province_state(wp.id);
            const bool is_occ = (ps != nullptr) &&
                (ps->recent_occupation_days > 0 || ps->morale < 55 ||
                 ctx.pm->damaged_or_destroyed_count(wp.id) > 0 ||
                 (ps->core_nation_id != world::kNoNation && ps->core_nation_id != wp.nation_id));
            if (!is_occ) continue;
        }
        if (ui.filter_res != 0xFFU && ctx.econ != nullptr) {
            const auto* pe = ctx.econ->province_economy(wp.id);
            if (pe == nullptr) continue;
            const bool match_prim = (static_cast<std::uint8_t>(pe->primary_resource) == ui.filter_res);
            const bool match_sec = pe->has_secondary_resource &&
                (static_cast<std::uint8_t>(pe->secondary_resource) == ui.filter_res);
            if (!match_prim && !match_sec) continue;
        }
        list.push_back(wp.id);
    }

    auto prod_val = [&](std::uint16_t pid) -> std::int64_t {
        const auto* pe = (ctx.econ != nullptr) ? ctx.econ->province_economy(pid) : nullptr;
        return (pe != nullptr) ? (pe->effective_production + pe->secondary_production) : 0;
    };
    auto tax_val = [&](std::uint16_t pid) -> std::int64_t {
        const auto* pe = (ctx.econ != nullptr) ? ctx.econ->province_economy(pid) : nullptr;
        return (pe != nullptr) ? pe->tax_income : 0;
    };

    std::sort(list.begin(), list.end(), [&](std::uint16_t a, std::uint16_t b) {
        int cmp = 0;
        switch (ui.sort_key) {
            case ProvinceSortKey::Morale: {
                const auto* pa = ctx.pm->province_state(a);
                const auto* pb = ctx.pm->province_state(b);
                cmp = ((pa ? pa->morale : 0) - (pb ? pb->morale : 0));
                break;
            }
            case ProvinceSortKey::Production:
                cmp = (prod_val(a) < prod_val(b)) ? -1 : ((prod_val(a) > prod_val(b)) ? 1 : 0);
                break;
            case ProvinceSortKey::Tax:
                cmp = (tax_val(a) < tax_val(b)) ? -1 : ((tax_val(a) > tax_val(b)) ? 1 : 0);
                break;
            case ProvinceSortKey::Buildings:
                cmp = ctx.pm->operational_building_count(a) - ctx.pm->operational_building_count(b);
                break;
            case ProvinceSortKey::Garrison:
                cmp = count_garrison_units(*ctx.mil, a) - count_garrison_units(*ctx.mil, b);
                break;
            case ProvinceSortKey::Works:
                cmp = static_cast<int>(ctx.pm->total_pending_constructions(a)) -
                      static_cast<int>(ctx.pm->total_pending_constructions(b));
                break;
            case ProvinceSortKey::Name:
            default:
                cmp = ctx.world->provinces[a].name.compare(ctx.world->provinces[b].name);
                break;
        }
        if (cmp == 0) cmp = static_cast<int>(a) - static_cast<int>(b);
        return ui.sort_desc ? (cmp > 0) : (cmp < 0);
    });
    return list;
}

std::vector<province::BuildingType> valid_types_for_parcel(
    std::uint8_t parcel_index,
    bool is_coastal) noexcept {
    std::vector<province::BuildingType> out;
    if (parcel_index == 0U || parcel_index >= province::kMaxProvinceParcels) return out;
    const auto& layout = province::default_parcel_layout()[parcel_index];
    if (layout.is_rail_corridor) {
        out.push_back(province::BuildingType::Railroad);
        return out;
    }
    if (layout.is_coastal_dock) {
        if (is_coastal) out.push_back(province::BuildingType::Harbor);
        return out;
    }
    out.push_back(province::BuildingType::RecruitingOffice);
    out.push_back(province::BuildingType::Barracks);
    out.push_back(province::BuildingType::Factory);
    out.push_back(province::BuildingType::Fortress);
    out.push_back(province::BuildingType::Aerodrome);
    return out;
}

void cycle_province(ProvinceUiContext& ctx, int delta) noexcept {
    if (ctx.world == nullptr || ctx.selected_province == nullptr || ctx.world->provinces.empty()) return;
    const std::uint8_t nat = effective_player_nat(ctx);
    std::vector<std::uint16_t> pool;
    if (nat < ctx.world->nations.size() && !ctx.world->nations[nat].provinces.empty()) {
        pool = ctx.world->nations[nat].provinces;
    } else {
        for (const auto& p : ctx.world->provinces) pool.push_back(p.id);
    }
    std::size_t idx = 0;
    for (std::size_t i = 0; i < pool.size(); ++i) {
        if (pool[i] == *ctx.selected_province) {
            idx = i;
            break;
        }
    }
    const std::size_t next = (idx + pool.size() + static_cast<std::size_t>(delta % static_cast<int>(pool.size()))) % pool.size();
    *ctx.selected_province = pool[next];
    if (ctx.map_dirty != nullptr) *ctx.map_dirty = true;
}

// Geometría botones fijos Vista Ciudad
constexpr UiRect kCityBtnPrevProv {kCenterX + 6,   26, 52, 16};
constexpr UiRect kCityBtnNextProv {kCenterX + 62,  26, 52, 16};
constexpr UiRect kCityBtnList     {kCenterX + 120, 26, 70, 16};
constexpr UiRect kCityBtnMap      {kCenterX + 194, 26, 72, 16};
constexpr UiRect kCityBtnZoomOut  {kCenterX + 274, 26, 24, 16};
constexpr UiRect kCityBtnZoomIn   {kCenterX + 301, 26, 24, 16};
constexpr UiRect kCityBtnCamRst   {kCenterX + 328, 26, 36, 16};
constexpr UiRect kCityBtnStepDay  {kCenterX + 370, 26, 72, 16};

constexpr UiRect kLeftTabGen {6,   62, 58, 15};
constexpr UiRect kLeftTabEco {68,  62, 58, 15};
constexpr UiRect kLeftTabMil {130, 62, 58, 15};
constexpr UiRect kLeftTabQue {192, 62, 58, 15};

constexpr UiRect kBtnMoveCap {142, 42, 106, 15};

constexpr int kListPerPage = 20;

bool is_province_occupied_postconquest(
    const province::ProvinceManager& pm,
    const world::Province& wp) noexcept {
    const auto* ps = pm.province_state(wp.id);
    if (ps == nullptr) return false;
    return ps->recent_occupation_days > 0 || ps->morale < 55 ||
           pm.damaged_or_destroyed_count(wp.id) > 0 ||
           (ps->core_nation_id != world::kNoNation && ps->core_nation_id != wp.nation_id);
}

std::uint8_t find_empty_general_parcel(
    const province::ProvinceState& ps,
    const std::array<std::uint8_t, 5>& order) noexcept {
    for (std::uint8_t idx : order) {
        if (idx < province::kMaxProvinceParcels) {
            const auto& slot = ps.slots[idx];
            if (!slot.occupied && slot.state == province::BuildingState::Empty) {
                return idx;
            }
        }
    }
    return 0xFFU;
}

enum class GlobalQueueKind : std::uint8_t {
    ActiveBuilding = 0,
    QueuedBuilding = 1,
    UnitProduction = 2
};

struct GlobalQueueEntry {
    GlobalQueueKind kind = GlobalQueueKind::ActiveBuilding;
    std::uint16_t province_id = 0;
    std::uint8_t parcel_index = 0;
    std::uint32_t id = 0; // queue_id for queued building, order_id for unit
    std::uint8_t queue_pos = 0;
    std::int64_t remaining_seconds = 0;
    char prov_name[36] = {};
    char label[56] = {};
};

std::int32_t count_province_unit_orders(
    const military::MilitarySystem& mil,
    std::uint8_t nation_id,
    std::uint16_t province_id) noexcept {
    std::int32_t count = 0;
    for (const auto& po : mil.production_orders()) {
        if (po.nation_id == nation_id && po.province_id == province_id) {
            ++count;
        }
    }
    return count;
}

std::vector<GlobalQueueEntry> build_global_queue_entries(
    const ProvinceUiState& ui,
    const ProvinceUiContext& ctx,
    std::size_t& out_active_bld,
    std::size_t& out_queued_bld,
    std::size_t& out_unit_orders) {
    out_active_bld = 0U;
    out_queued_bld = 0U;
    out_unit_orders = 0U;
    std::vector<GlobalQueueEntry> out;
    if (ctx.world == nullptr || ctx.pm == nullptr || ctx.mil == nullptr || ctx.sim == nullptr) {
        return out;
    }
    const std::uint8_t pnat = effective_player_nat(ctx);
    const std::int64_t now = ctx.sim->current_time();

    for (const auto& wp : ctx.world->provinces) {
        if (wp.nation_id != pnat) continue;
        const auto* ps = ctx.pm->province_state(wp.id);
        if (ps == nullptr) continue;

        for (std::size_t s = 1U; s < province::kMaxProvinceParcels; ++s) {
            const auto& sl = ps->slots[s];
            if (!sl.is_busy()) continue;
            ++out_active_bld;
            if (ui.queue_filter == 2U) continue;
            GlobalQueueEntry e;
            e.kind = GlobalQueueKind::ActiveBuilding;
            e.province_id = wp.id;
            e.parcel_index = static_cast<std::uint8_t>(s);
            e.remaining_seconds = std::max<std::int64_t>(0, sl.build_complete_time - now);
            std::snprintf(e.prov_name, sizeof(e.prov_name), "%s", wp.name.c_str());
            std::snprintf(e.label, sizeof(e.label), "%s Nv%u%s",
                          province::building_short_es(sl.type),
                          static_cast<unsigned>(sl.target_level),
                          (sl.state == province::BuildingState::Repairing) ? " (REP)" : "");
            out.push_back(e);
        }

        for (std::size_t qi = 0U; qi < ps->construction_queue.size(); ++qi) {
            const auto& q = ps->construction_queue[qi];
            ++out_queued_bld;
            if (ui.queue_filter == 2U) continue;
            GlobalQueueEntry e;
            e.kind = GlobalQueueKind::QueuedBuilding;
            e.province_id = wp.id;
            e.parcel_index = q.parcel_index;
            e.id = q.queue_id;
            e.queue_pos = static_cast<std::uint8_t>(qi + 1U);
            e.remaining_seconds = std::max<std::int64_t>(0, q.duration_seconds);
            std::snprintf(e.prov_name, sizeof(e.prov_name), "%s", wp.name.c_str());
            std::snprintf(e.label, sizeof(e.label), "%s Nv%u%s",
                          province::building_short_es(q.type),
                          static_cast<unsigned>(q.target_level),
                          (q.kind == province::ConstructionOrderKind::Repair) ? " (REP)" : "");
            out.push_back(e);
        }
    }

    for (const auto& po : ctx.mil->production_orders()) {
        if (po.nation_id != pnat || po.province_id >= ctx.world->provinces.size()) continue;
        ++out_unit_orders;
        if (ui.queue_filter == 1U) continue;
        GlobalQueueEntry e;
        e.kind = GlobalQueueKind::UnitProduction;
        e.province_id = po.province_id;
        e.id = po.order_id;
        e.remaining_seconds = std::max<std::int64_t>(0, po.completion_time - now);
        std::snprintf(e.prov_name, sizeof(e.prov_name), "%s", ctx.world->provinces[po.province_id].name.c_str());
        const auto& udef = military::unit_def(ctx.mil->config(), po.unit_type);
        std::snprintf(e.label, sizeof(e.label), "%s x%d", udef.name_es, po.quantity);
        out.push_back(e);
    }

    std::sort(out.begin(), out.end(), [](const GlobalQueueEntry& a, const GlobalQueueEntry& b) {
        const int ka = static_cast<int>(a.kind);
        const int kb = static_cast<int>(b.kind);
        if (ka != kb) return ka < kb;
        if (a.province_id != b.province_id) return a.province_id < b.province_id;
        if (a.kind == GlobalQueueKind::QueuedBuilding && a.queue_pos != b.queue_pos) {
            return a.queue_pos < b.queue_pos;
        }
        return a.remaining_seconds < b.remaining_seconds;
    });
    return out;
}

void format_remaining_hm(std::int64_t secs, char* buf, std::size_t sz) noexcept {
    if (secs <= 0) {
        std::snprintf(buf, sz, "0m");
        return;
    }
    const long long total_m = static_cast<long long>((secs + 59) / 60);
    const long long h = total_m / 60;
    const long long m = total_m % 60;
    if (h >= 48) {
        std::snprintf(buf, sz, "%lldd %lldh", h / 24, h % 24);
    } else if (h >= 1) {
        std::snprintf(buf, sz, "%lldh%02lldm", h, m);
    } else {
        std::snprintf(buf, sz, "%lldm", m);
    }
}

} // namespace

void update_province_ui_hover(
    ProvinceUiState& ui,
    const ProvinceUiContext& ctx,
    int lx,
    int ly) noexcept {
    if (ui.screen != ScreenMode::ProvinceCity || ctx.world == nullptr || ctx.pm == nullptr ||
        ctx.iso == nullptr || ctx.mil == nullptr || ctx.selected_province == nullptr) {
        ui.hovered_parcel = 0xFFU;
        return;
    }
    const std::uint16_t pid = *ctx.selected_province;
    if (pid >= ctx.world->provinces.size()) {
        ui.hovered_parcel = 0xFFU;
        return;
    }
    const auto* ps = ctx.pm->province_state(pid);
    if (ps == nullptr) return;
    const auto pick = ctx.iso->pick_parcel(
        ui.iso_cam, *ps, ctx.world->provinces[pid],
        count_garrison_units(*ctx.mil, pid), ctx.sim->current_time(), lx, ly);
    ui.hovered_parcel = pick.hit ? pick.parcel_index : 0xFFU;
}

void handle_province_ui_wheel(ProvinceUiState& ui, int wheel_y) noexcept {
    if (ui.screen == ScreenMode::ProvinceCity) {
        if (wheel_y > 0) ui.iso_cam.zoom = std::min(2, ui.iso_cam.zoom + 1);
        else if (wheel_y < 0) ui.iso_cam.zoom = std::max(1, ui.iso_cam.zoom - 1);
    } else if (ui.screen == ScreenMode::ProvinceList) {
        if (ui.list_show_queues) {
            if (wheel_y > 0) ui.queue_page = std::max(0, ui.queue_page - 1);
            else if (wheel_y < 0) ++ui.queue_page;
        } else {
            if (wheel_y > 0) ui.list_page = std::max(0, ui.list_page - 1);
            else if (wheel_y < 0) ++ui.list_page;
        }
    }
}

void handle_province_ui_click(
    ProvinceUiState& ui,
    ProvinceUiContext& ctx,
    int lx,
    int ly) noexcept {
    if (ctx.world == nullptr || ctx.pm == nullptr || ctx.sim == nullptr ||
        ctx.econ == nullptr || ctx.mil == nullptr || ctx.selected_province == nullptr) {
        return;
    }

    auto set_feedback = [&](const std::string& msg, bool is_err = false) {
        ui.feedback_msg = msg;
        ui.feedback_is_error = is_err;
        ui.feedback_timer = 4.5;
    };

    if (ui.screen == ScreenMode::ProvinceList) {
        if (ui.list_show_queues) {
            const std::uint8_t pnat = effective_player_nat(ctx);
            std::size_t ab = 0, qb = 0, uo = 0;
            const auto qentries = build_global_queue_entries(ui, ctx, ab, qb, uo);
            const int total_qpages = std::max(1, static_cast<int>((qentries.size() + kListPerPage - 1U) / kListPerPage));
            ui.queue_page = std::clamp(ui.queue_page, 0, total_qpages - 1);

            if (in_rect(lx, ly, UiRect{12, 26, 72, 16})) { ui.queue_filter = 0U; ui.queue_page = 0; return; }
            if (in_rect(lx, ly, UiRect{88, 26, 80, 16})) { ui.queue_filter = 1U; ui.queue_page = 0; return; }
            if (in_rect(lx, ly, UiRect{172, 26, 80, 16})) { ui.queue_filter = 2U; ui.queue_page = 0; return; }
            if (in_rect(lx, ly, UiRect{590, 26, 94, 16})) { ui.list_show_queues = false; return; }
            if (in_rect(lx, ly, UiRect{690, 26, 46, 16})) { ui.queue_page = std::max(0, ui.queue_page - 1); return; }
            if (in_rect(lx, ly, UiRect{740, 26, 46, 16})) { ui.queue_page = std::min(total_qpages - 1, ui.queue_page + 1); return; }
            if (in_rect(lx, ly, UiRect{810, 26, 138, 16})) {
                ui.list_show_queues = false;
                ui.screen = ScreenMode::StrategicMap;
                return;
            }

            const int start_y = 70;
            const int row_h = 19;
            const int start_idx = ui.queue_page * kListPerPage;
            for (int i = 0; i < kListPerPage && (start_idx + i) < static_cast<int>(qentries.size()); ++i) {
                const auto& e = qentries[static_cast<std::size_t>(start_idx + i)];
                const int ry = start_y + i * row_h;
                if (in_rect(lx, ly, UiRect{776, ry + 1, 76, 15})) {
                    *ctx.selected_province = e.province_id;
                    ui.selected_parcel = (e.kind == GlobalQueueKind::UnitProduction) ? 0U : e.parcel_index;
                    ui.left_tab = CityLeftTab::Queue;
                    ui.list_show_queues = false;
                    ui.screen = ScreenMode::ProvinceCity;
                    if (ctx.map_dirty != nullptr) *ctx.map_dirty = true;
                    return;
                }
                if (in_rect(lx, ly, UiRect{858, ry + 1, 82, 15})) {
                    if (e.kind == GlobalQueueKind::UnitProduction) {
                        const auto err = ctx.mil->cancel_production_order(e.id, 75);
                        set_feedback(err.is_ok() ? ctx.mil->last_status_message() : err.message, !err.is_ok());
                    } else if (e.kind == GlobalQueueKind::QueuedBuilding) {
                        std::string msg;
                        const auto err = ctx.pm->cancel_construction(pnat, e.province_id, 0U, e.id, &msg);
                        set_feedback(msg.empty() ? ctx.pm->last_status_message() : msg, !err.is_ok());
                    } else {
                        std::string msg;
                        const auto err = ctx.pm->cancel_construction(pnat, e.province_id, e.parcel_index, 0U, &msg);
                        set_feedback(msg.empty() ? ctx.pm->last_status_message() : msg, !err.is_ok());
                    }
                    return;
                }
            }
            return;
        }
        // Barra superior de la lista provincial (y = 26..46)
        if (ctx.dev_mode) {
            if (in_rect(lx, ly, UiRect{12, 26, 78, 16})) {
                ui.list_all_world = false;
                ui.filter_occupied_only = false;
                ui.list_page = 0;
                return;
            }
            if (in_rect(lx, ly, UiRect{94, 26, 72, 16})) {
                ui.list_all_world = true;
                ui.list_page = 0;
                return;
            }
            if (in_rect(lx, ly, UiRect{170, 26, 52, 16})) {
                ui.filter_occupied_only = !ui.filter_occupied_only;
                ui.list_page = 0;
                return;
            }
        } else {
            ui.list_all_world = false;
            // Filtros rápidos: Todas, Ocupadas y por recurso (x = 12..334)
            if (in_rect(lx, ly, UiRect{12, 26, 40, 16})) {
                ui.filter_res = 0xFFU;
                ui.filter_occupied_only = false;
                ui.list_page = 0;
                return;
            }
            if (in_rect(lx, ly, UiRect{55, 26, 44, 16})) {
                ui.filter_occupied_only = !ui.filter_occupied_only;
                ui.list_page = 0;
                return;
            }
            for (int ri = 0; ri < 8; ++ri) {
                if (in_rect(lx, ly, UiRect{102 + ri * 29, 26, 27, 16})) {
                    ui.filter_res = (ui.filter_res == static_cast<std::uint8_t>(ri))
                        ? 0xFFU : static_cast<std::uint8_t>(ri);
                    ui.list_page = 0;
                    return;
                }
            }
        }
        const auto rows = build_sorted_province_list(ui, ctx);
        const int total_pages = std::max(1, static_cast<int>((rows.size() + kListPerPage - 1U) / kListPerPage));
        ui.list_page = std::clamp(ui.list_page, 0, total_pages - 1);
        const std::uint8_t player_nat = effective_player_nat(ctx);

        if (in_rect(lx, ly, UiRect{498, 26, 66, 16})) {
            ui.list_show_queues = true;
            ui.queue_page = 0;
            return;
        }
        if (in_rect(lx, ly, UiRect{568, 26, 114, 16})) {
            const std::int32_t reactivated = ctx.pm->reactivate_suspended_buildings(player_nat);
            char msg[80];
            if (reactivated > 0) {
                std::snprintf(msg, sizeof(msg), "Reactivados %d edificio(s) suspendido(s).", reactivated);
            } else {
                std::snprintf(msg, sizeof(msg), "Sin edificios suspendidos reactivables.");
            }
            set_feedback(msg, false);
            return;
        }
        if (in_rect(lx, ly, UiRect{690, 26, 46, 16})) {
            ui.list_page = std::max(0, ui.list_page - 1);
            return;
        }
        if (in_rect(lx, ly, UiRect{740, 26, 46, 16})) {
            ui.list_page = std::min(total_pages - 1, ui.list_page + 1);
            return;
        }
        if (in_rect(lx, ly, UiRect{810, 26, 138, 16})) {
            ui.screen = ScreenMode::StrategicMap;
            return;
        }

        // Franja inferior de acciones rápidas post-conquista (y = 480..500)
        auto collect_bulk_targets = [&]() -> std::vector<std::uint16_t> {
            std::vector<std::uint16_t> targets;
            if (!ui.multi_selected.empty()) {
                for (std::uint16_t pid_m : ui.multi_selected) {
                    if (pid_m < ctx.world->provinces.size() &&
                        ctx.world->provinces[pid_m].nation_id == player_nat) {
                        targets.push_back(pid_m);
                    }
                }
            } else {
                for (std::uint16_t pid_r : rows) {
                    if (pid_r < ctx.world->provinces.size() &&
                        ctx.world->provinces[pid_r].nation_id == player_nat) {
                        targets.push_back(pid_r);
                    }
                }
            }
            return targets;
        };

        if (in_rect(lx, ly, UiRect{16, 480, 112, 20})) {
            ui.multi_selected.clear();
            for (const auto& wp : ctx.world->provinces) {
                if (wp.nation_id == player_nat && is_province_occupied_postconquest(*ctx.pm, wp)) {
                    ui.multi_selected.push_back(wp.id);
                }
            }
            if (!ui.multi_selected.empty()) {
                ui.filter_occupied_only = true;
                ui.list_page = 0;
                char msg[80];
                std::snprintf(msg, sizeof(msg), "%zu provincia(s) ocupada(s) seleccionada(s).", ui.multi_selected.size());
                set_feedback(msg);
            } else {
                set_feedback("No hay provincias recién ocupadas o dañadas.");
            }
            return;
        }
        if (in_rect(lx, ly, UiRect{134, 480, 148, 20})) {
            const auto targets = collect_bulk_targets();
            int actions = 0;
            std::string last_err;
            for (std::uint16_t tpid : targets) {
                const auto* ps = ctx.pm->province_state(tpid);
                if (ps == nullptr) continue;
                for (std::uint8_t p_idx = 0U; p_idx < province::kMaxProvinceParcels; ++p_idx) {
                    const auto& sl = ps->slots[p_idx];
                    if (sl.state == province::BuildingState::Destroyed) {
                        if (ctx.pm->rebuild_destroyed_building(player_nat, tpid, p_idx, &last_err).is_ok()) {
                            ++actions;
                        }
                    } else if (sl.occupied && sl.level > 0U && sl.integrity_pct < 100) {
                        if (ctx.pm->repair_building(player_nat, tpid, p_idx, &last_err).is_ok()) {
                            ++actions;
                        }
                    }
                }
            }
            if (actions > 0) {
                char msg[80];
                std::snprintf(msg, sizeof(msg), "Iniciada reparación/reconstrucción en %d edificio(s).", actions);
                set_feedback(msg);
                if (ctx.map_dirty != nullptr) *ctx.map_dirty = true;
            } else {
                set_feedback(last_err.empty() ? "Sin edificios dañados o recursos suficientes." : last_err);
            }
            return;
        }
        if (in_rect(lx, ly, UiRect{288, 480, 148, 20})) {
            const auto targets = collect_bulk_targets();
            int started = 0;
            std::string last_err;
            static constexpr std::array<std::uint8_t, 5> kFortOrder = {4U, 1U, 2U, 3U, 7U};
            for (std::uint16_t tpid : targets) {
                if (ctx.pm->installed_building_level(tpid, province::BuildingType::Fortress) > 0U) {
                    continue;
                }
                const auto* ps = ctx.pm->province_state(tpid);
                if (ps == nullptr) continue;
                const std::uint8_t p_idx = find_empty_general_parcel(*ps, kFortOrder);
                if (p_idx != 0xFFU &&
                    ctx.pm->start_building(player_nat, tpid, p_idx, province::BuildingType::Fortress, &last_err).is_ok()) {
                    ++started;
                }
            }
            if (started > 0) {
                char msg[80];
                std::snprintf(msg, sizeof(msg), "Fortaleza iniciada en %d provincia(s).", started);
                set_feedback(msg);
                if (ctx.map_dirty != nullptr) *ctx.map_dirty = true;
            } else {
                set_feedback(last_err.empty() ? "Sin provincias aptas para iniciar Fortaleza." : last_err);
            }
            return;
        }
        if (in_rect(lx, ly, UiRect{442, 480, 148, 20})) {
            const auto targets = collect_bulk_targets();
            int started = 0;
            std::string last_err;
            static constexpr std::array<std::uint8_t, 5> kRecOrder = {1U, 2U, 4U, 3U, 7U};
            for (std::uint16_t tpid : targets) {
                if (ctx.pm->installed_building_level(tpid, province::BuildingType::RecruitingOffice) > 0U) {
                    continue;
                }
                const auto* ps = ctx.pm->province_state(tpid);
                if (ps == nullptr) continue;
                const std::uint8_t p_idx = find_empty_general_parcel(*ps, kRecOrder);
                if (p_idx != 0xFFU &&
                    ctx.pm->start_building(player_nat, tpid, p_idx, province::BuildingType::RecruitingOffice, &last_err).is_ok()) {
                    ++started;
                }
            }
            if (started > 0) {
                char msg[80];
                std::snprintf(msg, sizeof(msg), "Oficina de reclutamiento en %d provincia(s).", started);
                set_feedback(msg);
                if (ctx.map_dirty != nullptr) *ctx.map_dirty = true;
            } else {
                set_feedback(last_err.empty() ? "Sin provincias pendientes de Oficina de Reclutamiento." : last_err);
            }
            return;
        }
        if (in_rect(lx, ly, UiRect{596, 480, 144, 20})) {
            const std::int32_t reactivated = ctx.pm->reactivate_suspended_buildings(player_nat);
            char msg[80];
            if (reactivated > 0) {
                std::snprintf(msg, sizeof(msg), "Reactivados %d edificio(s) suspendido(s).", reactivated);
            } else {
                std::snprintf(msg, sizeof(msg), "Sin edificios suspendidos reactivables.");
            }
            set_feedback(msg);
            return;
        }
        if (in_rect(lx, ly, UiRect{746, 480, 108, 20})) {
            ui.multi_selected.clear();
            set_feedback("Selección múltiple limpiada.");
            return;
        }

        // Cabeceras ordenables (y = 50..66)
        static constexpr struct { UiRect r; ProvinceSortKey key; } kSortHeaders[] = {
            {{12,  50, 150, 16}, ProvinceSortKey::Name},
            {{280, 50, 54,  16}, ProvinceSortKey::Morale},
            {{338, 50, 150, 16}, ProvinceSortKey::Production},
            {{492, 50, 56,  16}, ProvinceSortKey::Tax},
            {{552, 50, 64,  16}, ProvinceSortKey::Buildings},
            {{690, 50, 62,  16}, ProvinceSortKey::Garrison},
            {{756, 50, 62,  16}, ProvinceSortKey::Works}
        };
        for (const auto& h : kSortHeaders) {
            if (in_rect(lx, ly, h.r)) {
                if (ui.sort_key == h.key) ui.sort_desc = !ui.sort_desc;
                else { ui.sort_key = h.key; ui.sort_desc = (h.key != ProvinceSortKey::Name); }
                return;
            }
        }

        // Clic en fila de provincia (CTRL+clic alterna selección múltiple)
        const int start_y = 70;
        const int row_h = 19;
        if (ly >= start_y && ly < (start_y + kListPerPage * row_h) && lx >= 12 && lx < 948) {
            const int row_idx = (ly - start_y) / row_h;
            const std::size_t item_idx = static_cast<std::size_t>(ui.list_page * kListPerPage + row_idx);
            if (item_idx < rows.size()) {
                const std::uint16_t pid_clicked = rows[item_idx];
                if (ui.ctrl_held && lx < 820) {
                    toggle_multi_select(ui, pid_clicked);
                    char msg[64];
                    std::snprintf(msg, sizeof(msg), "%zu provincia(s) seleccionada(s).", ui.multi_selected.size());
                    set_feedback(msg);
                    return;
                }
                *ctx.selected_province = pid_clicked;
                ui.selected_parcel = 0;
                ui.build_list_page = 0;
                ui.screen = ScreenMode::ProvinceCity;
                if (ctx.map_dirty != nullptr) *ctx.map_dirty = true;
                return;
            }
        }
        return;
    }

    // ScreenMode::ProvinceCity
    if (*ctx.selected_province >= ctx.world->provinces.size()) {
        *ctx.selected_province = 0U;
    }
    const std::uint16_t pid = *ctx.selected_province;
    const world::Province& wp = ctx.world->provinces[pid];
    const province::ProvinceState* ps = ctx.pm->province_state(pid);
    if (ps == nullptr) return;
    const std::uint8_t player_nat = effective_player_nat(ctx);
    const bool is_owned = (wp.nation_id == player_nat);

    // 1. Subbarra central
    if (in_rect(lx, ly, kCityBtnPrevProv)) {
        cycle_province(ctx, -1);
        ui.selected_parcel = 0;
        return;
    }
    if (in_rect(lx, ly, kCityBtnNextProv)) {
        cycle_province(ctx, +1);
        ui.selected_parcel = 0;
        return;
    }
    if (in_rect(lx, ly, kCityBtnList)) {
        ui.screen = ScreenMode::ProvinceList;
        return;
    }
    if (in_rect(lx, ly, kCityBtnMap)) {
        ui.screen = ScreenMode::StrategicMap;
        return;
    }
    if (in_rect(lx, ly, kCityBtnZoomOut)) {
        ui.iso_cam.zoom = std::max(1, ui.iso_cam.zoom - 1);
        return;
    }
    if (in_rect(lx, ly, kCityBtnZoomIn)) {
        ui.iso_cam.zoom = std::min(2, ui.iso_cam.zoom + 1);
        return;
    }
    if (in_rect(lx, ly, kCityBtnCamRst)) {
        ui.iso_cam.reset();
        return;
    }
    if (ctx.dev_mode && in_rect(lx, ly, kCityBtnStepDay)) {
        ctx.sim->step_one_day();
        set_feedback("Avanzado 1 día en la simulación.");
        return;
    }

    // 2. Picking isométrico en el viewport central
    if (lx >= kCenterX && lx < kCenterX + kCenterW && ly >= 46 && ly < 488) {
        if (ctx.iso != nullptr) {
            const auto pick = ctx.iso->pick_parcel(
                ui.iso_cam, *ps, wp, count_garrison_units(*ctx.mil, pid),
                ctx.sim->current_time(), lx, ly);
            if (pick.hit) {
                ui.selected_parcel = pick.parcel_index;
                ui.build_list_page = 0;
            }
        }
        return;
    }

    // Strip inferior rápido de parcelas (y = 490..510 dentro de centro)
    if (lx >= kCenterX && lx < kCenterX + kCenterW && ly >= 490 && ly < 510) {
        const int idx = (lx - (kCenterX + 4)) / 55;
        if (idx >= 0 && idx < static_cast<int>(province::kMaxProvinceParcels)) {
            if (!(province::default_parcel_layout()[static_cast<std::size_t>(idx)].is_coastal_dock && !wp.is_coastal)) {
                ui.selected_parcel = static_cast<std::uint8_t>(idx);
                ui.build_list_page = 0;
            }
        }
        return;
    }

    // 3. Panel izquierdo
    if (lx < kLeftW) {
        if (is_owned && !ps->is_capital && in_rect(lx, ly, kBtnMoveCap)) {
            std::string msg;
            ctx.pm->move_capital(player_nat, pid, &msg);
            set_feedback(msg.empty() ? ctx.pm->last_status_message() : msg);
            return;
        }
        if (in_rect(lx, ly, kLeftTabGen)) { ui.left_tab = CityLeftTab::General; return; }
        if (in_rect(lx, ly, kLeftTabEco)) { ui.left_tab = CityLeftTab::Economy; return; }
        if (in_rect(lx, ly, kLeftTabMil)) { ui.left_tab = CityLeftTab::Military; return; }
        if (in_rect(lx, ly, kLeftTabQue)) { ui.left_tab = CityLeftTab::Queue; return; }

        if (ui.left_tab == CityLeftTab::Military && is_owned) {
            if (in_rect(lx, ly, UiRect{184, 82, 28, 14})) {
                ui.mil_recruit_page = std::max(0, ui.mil_recruit_page - 1);
                return;
            }
            if (in_rect(lx, ly, UiRect{216, 82, 28, 14})) {
                ui.mil_recruit_page = std::min(2, ui.mil_recruit_page + 1);
                return;
            }
            if (in_rect(lx, ly, UiRect{182, 190, 66, 15})) {
                ui.left_tab = CityLeftTab::Queue;
                return;
            }
            const int per_pg = 4;
            const int start_i = ui.mil_recruit_page * per_pg;
            for (int r = 0; r < per_pg; ++r) {
                const int uidx = start_i + r;
                if (uidx < 0 || uidx >= static_cast<int>(kCityRecruitableUnits.size())) break;
                const int ry = 212 + r * 62;
                if (in_rect(lx, ly, UiRect{182, ry + 34, 62, 16})) {
                    const auto ut = kCityRecruitableUnits[static_cast<std::size_t>(uidx)];
                    const auto err = ctx.mil->order_unit_production(player_nat, pid, ut, 1);
                    set_feedback(ctx.mil->last_status_message(), !err.is_ok());
                    return;
                }
            }
        } else if (ui.left_tab == CityLeftTab::Queue && is_owned) {
            if (in_rect(lx, ly, UiRect{166, 82, 82, 15})) {
                ui.list_show_queues = true;
                ui.queue_page = 0;
                ui.screen = ScreenMode::ProvinceList;
                return;
            }
            // Cancelar obra activa desde pestaña OBRAS
            int row_y = 104;
            int active_shown = 0;
            for (std::size_t s = 1U; s < province::kMaxProvinceParcels; ++s) {
                if (!ps->slots[s].is_busy()) continue;
                if (in_rect(lx, ly, UiRect{196, row_y + 1, 50, 14})) {
                    std::string msg;
                    const auto err = ctx.pm->cancel_construction(player_nat, pid, static_cast<std::uint8_t>(s), 0U, &msg);
                    set_feedback(msg.empty() ? ctx.pm->last_status_message() : msg, !err.is_ok());
                    return;
                }
                row_y += 20;
                if (++active_shown >= 2) break;
            }
            // Cancelar elementos en cola de edificios
            const int qstart = std::max(row_y + 8, 134);
            int qy = qstart + 16;
            for (std::size_t qi = 0; qi < ps->construction_queue.size() && qi < 4U; ++qi) {
                if (in_rect(lx, ly, UiRect{196, qy + 1, 50, 14})) {
                    std::string msg;
                    const auto err = ctx.pm->cancel_construction(player_nat, pid, 0U, ps->construction_queue[qi].queue_id, &msg);
                    set_feedback(msg.empty() ? ctx.pm->last_status_message() : msg, !err.is_ok());
                    return;
                }
                qy += 18;
            }
            // Cancelar órdenes de producción de unidades en esta provincia
            const int ustart = std::max(qy + 8, 240);
            int uy = ustart + 16;
            int u_shown = 0;
            for (const auto& po : ctx.mil->production_orders()) {
                if (po.nation_id != player_nat || po.province_id != pid) continue;
                if (in_rect(lx, ly, UiRect{196, uy + 1, 50, 14})) {
                    const auto err = ctx.mil->cancel_production_order(po.order_id, 75);
                    set_feedback(err.is_ok() ? ctx.mil->last_status_message() : err.message, !err.is_ok());
                    return;
                }
                uy += 18;
                if (++u_shown >= 5) break;
            }
        }
        return;
    }

    // 4. Panel derecho (Inspector de edificio o parcela)
    if (lx >= kRightX) {
        const std::uint8_t p_idx = std::min<std::uint8_t>(ui.selected_parcel, province::kMaxProvinceParcels - 1U);
        const auto* slot = ctx.pm->find_parcel(pid, p_idx);
        if (slot == nullptr) return;

        if (p_idx == 0U) {
            if (is_owned && !ps->is_capital && in_rect(lx, ly, UiRect{kRightX + 10, 446, kRightW - 20, 20})) {
                std::string msg;
                ctx.pm->move_capital(player_nat, pid, &msg);
                set_feedback(msg.empty() ? ctx.pm->last_status_message() : msg);
            }
            return;
        }

        if (!is_owned) {
            set_feedback("Provincia extranjera: solo inspección.");
            return;
        }

        if (!slot->occupied) {
            const auto candidates = valid_types_for_parcel(p_idx, wp.is_coastal);
            const int per_pg = 3;
            const int max_pg = std::max(0, (static_cast<int>(candidates.size()) - 1) / per_pg);
            if (candidates.size() > 3U) {
                if (in_rect(lx, ly, UiRect{kRightX + 168, 56, 36, 14})) {
                    ui.build_list_page = std::max(0, ui.build_list_page - 1);
                    return;
                }
                if (in_rect(lx, ly, UiRect{kRightX + 208, 56, 36, 14})) {
                    ui.build_list_page = std::min(max_pg, ui.build_list_page + 1);
                    return;
                }
            }
            const int start_c = ui.build_list_page * per_pg;
            for (int i = 0; i < per_pg && (start_c + i) < static_cast<int>(candidates.size()); ++i) {
                const int cy = 82 + i * 132;
                if (in_rect(lx, ly, UiRect{kRightX + 12, cy + 98, kRightW - 24, 18})) {
                    std::string msg;
                    const auto err = ctx.pm->start_building(player_nat, pid, p_idx, candidates[static_cast<std::size_t>(start_c + i)], &msg);
                    set_feedback(msg.empty() ? ctx.pm->last_status_message() : msg, !err.is_ok());
                    return;
                }
            }
            return;
        }

        // Edificio ocupado
        if (slot->is_busy()) {
            if (in_rect(lx, ly, UiRect{kRightX + 12, 396, kRightW - 24, 22})) {
                std::string msg;
                const auto err = ctx.pm->cancel_construction(player_nat, pid, p_idx, 0U, &msg);
                set_feedback(msg.empty() ? ctx.pm->last_status_message() : msg, !err.is_ok());
            }
            return;
        }

        if (slot->state == province::BuildingState::Destroyed) {
            if (in_rect(lx, ly, UiRect{kRightX + 12, 344, kRightW - 24, 22})) {
                std::string msg;
                const auto err = ctx.pm->rebuild_destroyed_building(player_nat, pid, p_idx, &msg);
                set_feedback(msg.empty() ? ctx.pm->last_status_message() : msg, !err.is_ok());
                return;
            }
            if (in_rect(lx, ly, UiRect{kRightX + 12, 444, kRightW - 24, 20})) {
                std::string msg;
                const auto err = ctx.pm->demolish_building(player_nat, pid, p_idx, &msg);
                set_feedback(msg.empty() ? ctx.pm->last_status_message() : msg, !err.is_ok());
                return;
            }
            return;
        }

        // Control operativo ON/OFF y Suspender
        const bool is_disabled = (slot->state == province::BuildingState::Disabled || !slot->enabled);
        const bool is_suspended = (slot->state == province::BuildingState::Suspended || slot->auto_suspended);
        if (in_rect(lx, ly, UiRect{kRightX + 12, 288, 112, 20})) {
            std::string msg;
            const auto err = ctx.pm->set_building_enabled(player_nat, pid, p_idx, is_disabled || is_suspended, &msg);
            set_feedback(msg.empty() ? ctx.pm->last_status_message() : msg, !err.is_ok());
            return;
        }
        if (!is_disabled && !is_suspended && in_rect(lx, ly, UiRect{kRightX + 132, 288, 112, 20})) {
            std::string msg;
            const auto err = ctx.pm->suspend_building(player_nat, pid, p_idx, "Suspensión manual", &msg);
            set_feedback(msg.empty() ? ctx.pm->last_status_message() : msg, !err.is_ok());
            return;
        }

        const auto& spec = province::building_spec(slot->type);
        if (slot->integrity_pct < 100 && in_rect(lx, ly, UiRect{kRightX + 12, 344, kRightW - 24, 20})) {
            std::string msg;
            const auto err = ctx.pm->repair_building(player_nat, pid, p_idx, &msg);
            set_feedback(msg.empty() ? ctx.pm->last_status_message() : msg, !err.is_ok());
            return;
        }
        if (slot->level < spec.max_level && in_rect(lx, ly, UiRect{kRightX + 12, 398, kRightW - 24, 22})) {
            std::string msg;
            const auto err = ctx.pm->upgrade_building(player_nat, pid, p_idx, &msg);
            set_feedback(msg.empty() ? ctx.pm->last_status_message() : msg, !err.is_ok());
            return;
        }
        if (in_rect(lx, ly, UiRect{kRightX + 12, 444, kRightW - 24, 20})) {
            std::string msg;
            const auto err = ctx.pm->demolish_building(player_nat, pid, p_idx, &msg);
            set_feedback(msg.empty() ? ctx.pm->last_status_message() : msg, !err.is_ok());
            return;
        }
    }
}

void render_province_ui(
    SDL_Renderer* renderer,
    const ProvinceUiState& ui,
    const ProvinceUiContext& ctx,
    int ox,
    int oy,
    int mouse_lx,
    int mouse_ly) noexcept {
    if (renderer == nullptr || ctx.world == nullptr || ctx.pm == nullptr ||
        ctx.econ == nullptr || ctx.mil == nullptr || ctx.sim == nullptr) {
        return;
    }

    if (ui.screen == ScreenMode::ProvinceList) {
        const SDL_Rect full{ox, oy + kTopY, 960, kPanelH};
        set_c(renderer, kBgDark);
        SDL_RenderFillRect(renderer, &full);
        set_c(renderer, kBorder);
        SDL_RenderDrawRect(renderer, &full);

        auto sbtn = [&](UiRect r, const char* lbl, bool act, Color c, bool warn_bg = false) {
            draw_btn(renderer, UiRect{ox + r.x, oy + r.y, r.w, r.h}, lbl, act, c, warn_bg);
        };

        if (ui.list_show_queues) {
            std::size_t ab = 0, qb = 0, uo = 0;
            const auto qentries = build_global_queue_entries(ui, ctx, ab, qb, uo);
            const int total_qpages = std::max(1, static_cast<int>((qentries.size() + kListPerPage - 1U) / kListPerPage));
            const int qpage = std::clamp(ui.queue_page, 0, total_qpages - 1);

            sbtn({12, 26, 72, 16}, "TODAS", ui.queue_filter == 0U, kBrass);
            sbtn({88, 26, 80, 16}, "EDIFICIOS", ui.queue_filter == 1U, kCream);
            sbtn({172, 26, 80, 16}, "UNIDADES", ui.queue_filter == 2U, kCyan);

            char sum_hdr[96];
            std::snprintf(sum_hdr, sizeof(sum_hdr), "ACT:%zu | COLA:%zu | UNID:%zu | P%d/%d",
                          ab, qb, uo, qpage + 1, total_qpages);
            draw_txt(renderer, ox + 264, oy + 31, sum_hdr, kCream, 316);

            sbtn({590, 26, 94, 16}, "PROVINCIAS", false, kCream);
            sbtn({690, 26, 46, 16}, "< ANT", qpage > 0, kCream);
            sbtn({740, 26, 46, 16}, "SIG >", qpage + 1 < total_qpages, kCream);
            sbtn({810, 26, 138, 16}, "VOLVER AL MAPA (ESC)", false, kBrass);

            draw_txt(renderer, ox + 16, oy + 54, "PROVINCIA", kBrass, 180);
            draw_txt(renderer, ox + 216, oy + 54, "ESTADO", kBrass, 110);
            draw_txt(renderer, ox + 338, oy + 54, "ELEMENTO / ORDEN", kBrass, 290);
            draw_txt(renderer, ox + 650, oy + 54, "TIEMPO REST.", kBrass, 110);
            draw_txt(renderer, ox + 786, oy + 54, "ACCIONES", kBrass, 150);

            if (qentries.empty()) {
                draw_txt(renderer, ox + 28, oy + 110,
                         "No hay obras ni producciones de unidades activas o en cola.", kMuted, 600);
            } else {
                const int start_idx = qpage * kListPerPage;
                for (int i = 0; i < kListPerPage && (start_idx + i) < static_cast<int>(qentries.size()); ++i) {
                    const auto& e = qentries[static_cast<std::size_t>(start_idx + i)];
                    const int ry = oy + 70 + i * 19;
                    const SDL_Rect row_bg{ox + 12, ry, 936, 17};
                    set_c(renderer, (i & 1) ? kBgSub : Color{22, 31, 36, 255});
                    SDL_RenderFillRect(renderer, &row_bg);

                    draw_txt(renderer, ox + 16, ry + 5, e.prov_name, kCream, 190);
                    char st_lbl[24];
                    Color st_col = kBrass;
                    if (e.kind == GlobalQueueKind::ActiveBuilding) {
                        std::snprintf(st_lbl, sizeof(st_lbl), "OBRA ACTIVA");
                        st_col = kGood;
                    } else if (e.kind == GlobalQueueKind::QueuedBuilding) {
                        std::snprintf(st_lbl, sizeof(st_lbl), "COLA #%u", static_cast<unsigned>(e.queue_pos));
                        st_col = kBrass;
                    } else {
                        std::snprintf(st_lbl, sizeof(st_lbl), "UNIDAD");
                        st_col = kCyan;
                    }
                    draw_txt(renderer, ox + 216, ry + 5, st_lbl, st_col, 112);
                    draw_txt(renderer, ox + 338, ry + 5, e.label, kCream, 300);

                    char rtime[32];
                    format_remaining_hm(e.remaining_seconds, rtime, sizeof(rtime));
                    char rdisp[44];
                    if (e.kind == GlobalQueueKind::QueuedBuilding) {
                        std::snprintf(rdisp, sizeof(rdisp), "dur. %s", rtime);
                    } else {
                        std::snprintf(rdisp, sizeof(rdisp), "%s", rtime);
                    }
                    draw_txt(renderer, ox + 650, ry + 5, rdisp, (e.kind == GlobalQueueKind::QueuedBuilding) ? kMuted : kBrass, 116);

                    sbtn({776, 70 + i * 19 + 1, 76, 15}, "IR CIUDAD", false, kCream);
                    sbtn({858, 70 + i * 19 + 1, 82, 15},
                         (e.kind == GlobalQueueKind::QueuedBuilding) ? "QUITAR" : "CANCELAR",
                         true, kCream, true);
                }
            }

            const SDL_Rect foot{ox + 10, oy + 458, 940, 48};
            set_c(renderer, kBgSub);
            SDL_RenderFillRect(renderer, &foot);
            set_c(renderer, kBorder);
            SDL_RenderDrawRect(renderer, &foot);
            draw_txt(renderer, ox + 16, oy + 468,
                     "GESTIÓN GENERAL DE COLAS DE CONSTRUCCIÓN Y UNIDADES (REEMBOLSO 75% EN CURSO / 100% EN COLA).",
                     kBrass, 920);
            if (!ui.feedback_msg.empty()) {
                draw_txt(renderer, ox + 16, oy + 486, ui.feedback_msg.c_str(),
                         ui.feedback_is_error ? kWarn : kGood, 920);
            }
            return;
        }

        if (ctx.dev_mode) {
            sbtn({12, 26, 78, 16}, "MIS PROV.", !ui.list_all_world && !ui.filter_occupied_only, kBrass);
            sbtn({94, 26, 72, 16}, "TODAS", ui.list_all_world, kCream);
            sbtn({170, 26, 52, 16}, "OCUP.", ui.filter_occupied_only, kWarn);
        } else {
            static constexpr const char* kResTag[8] = {"GRA", "PES", "MAD", "HIE", "CAR", "PET", "GAS", "$"};
            sbtn({12, 26, 40, 16}, "TODAS", ui.filter_res == 0xFFU && !ui.filter_occupied_only, kBrass);
            sbtn({55, 26, 44, 16}, "OCUP.", ui.filter_occupied_only, kWarn);
            for (int ri = 0; ri < 8; ++ri) {
                sbtn({102 + ri * 29, 26, 27, 16}, kResTag[ri], ui.filter_res == static_cast<std::uint8_t>(ri), kCream);
            }
        }

        const auto rows = build_sorted_province_list(ui, ctx);
        const int total_pages = std::max(1, static_cast<int>((rows.size() + kListPerPage - 1U) / kListPerPage));
        const int page = std::clamp(ui.list_page, 0, total_pages - 1);

        char info_hdr[80];
        if (!ui.multi_selected.empty()) {
            std::snprintf(info_hdr, sizeof(info_hdr), "%zu PROV. | %zu SEL. | P%d/%d",
                          rows.size(), ui.multi_selected.size(), page + 1, total_pages);
        } else {
            std::snprintf(info_hdr, sizeof(info_hdr), "%zu PROV. | PÁG %d/%d",
                          rows.size(), page + 1, total_pages);
        }
        draw_txt(renderer, ox + (ctx.dev_mode ? 228 : 342), oy + 31, info_hdr, kCream, 152);

        sbtn({498, 26, 66, 16}, "COLAS", false, kCyan);
        sbtn({568, 26, 114, 16}, "REACTIVAR SUSP.", false, kGood);
        sbtn({690, 26, 46, 16}, "< ANT", page > 0, kCream);
        sbtn({740, 26, 46, 16}, "SIG >", page + 1 < total_pages, kCream);
        sbtn({810, 26, 138, 16}, "VOLVER AL MAPA (ESC)", false, kBrass);

        sbtn({12,  50, 150, 16}, "PROVINCIA", ui.sort_key == ProvinceSortKey::Name, kBrass);
        draw_txt(renderer, ox + 170, oy + 54, "NACIÓN", kMuted, 104);
        sbtn({280, 50, 54,  16}, "MORAL", ui.sort_key == ProvinceSortKey::Morale, kBrass);
        sbtn({338, 50, 150, 16}, "RECURSO / PROD", ui.sort_key == ProvinceSortKey::Production, kBrass);
        sbtn({492, 50, 56,  16}, "FISC", ui.sort_key == ProvinceSortKey::Tax, kBrass);
        sbtn({552, 50, 64,  16}, "EDIF", ui.sort_key == ProvinceSortKey::Buildings, kBrass);
        draw_txt(renderer, ox + 622, oy + 54, "F / P", kMuted, 60);
        sbtn({690, 50, 62,  16}, "GUARN", ui.sort_key == ProvinceSortKey::Garrison, kBrass);
        sbtn({756, 50, 62,  16}, "OBRAS", ui.sort_key == ProvinceSortKey::Works, kBrass);
        draw_txt(renderer, ox + 836, oy + 54, "GESTIÓN", kBrass, 100);

        const int start_idx = page * kListPerPage;
        for (int i = 0; i < kListPerPage && (start_idx + i) < static_cast<int>(rows.size()); ++i) {
            const std::uint16_t pid = rows[static_cast<std::size_t>(start_idx + i)];
            const auto& wp = ctx.world->provinces[pid];
            const auto* ps = ctx.pm->province_state(pid);
            const auto* pe = ctx.econ->province_economy(pid);
            const int ry = oy + 70 + i * 19;
            const bool is_sel = (ctx.selected_province != nullptr && *ctx.selected_province == pid);
            const bool is_multi = is_multi_selected(ui, pid);
            const SDL_Rect row_bg{ox + 12, ry, 936, 17};
            set_c(renderer, is_multi ? Color{58, 78, 56, 255}
                : (is_sel ? Color{44, 62, 62, 255} : ((i & 1) ? kBgSub : Color{22, 31, 36, 255})));
            SDL_RenderFillRect(renderer, &row_bg);
            if (is_multi) {
                set_c(renderer, kBrass);
                SDL_RenderDrawRect(renderer, &row_bg);
            }

            char pname[40];
            std::snprintf(pname, sizeof(pname), "%s%s", (ps && ps->is_capital) ? "* " : "", wp.name.c_str());
            draw_txt(renderer, ox + 16, ry + 5, pname, (ps && ps->is_capital) ? kBrass : kCream, 146);

            const char* nat_name = (wp.nation_id < ctx.world->nations.size())
                ? ctx.world->nations[wp.nation_id].name.c_str() : "Neutral";
            draw_txt(renderer, ox + 168, ry + 5, nat_name, kMuted, 106);

            if (ps != nullptr) {
                char mbuf[16];
                std::snprintf(mbuf, sizeof(mbuf), "%d%%", ps->morale);
                draw_txt(renderer, ox + 290, ry + 5, mbuf,
                         ps->morale >= 70 ? kGood : (ps->morale >= 33 ? kBrass : kWarn), 44);
            }
            if (pe != nullptr) {
                char rbuf[40];
                std::snprintf(rbuf, sizeof(rbuf), "%s +%lld (%d%%)",
                              engine::economy::resource_subtype_name_es(pe->primary_subtype, pe->primary_resource),
                              static_cast<long long>(pe->effective_production),
                              pe->modifier_pct);
                draw_txt(renderer, ox + 342, ry + 5, rbuf, kCream, 144);
                char tbuf[16];
                std::snprintf(tbuf, sizeof(tbuf), "+%lld$", static_cast<long long>(pe->tax_income));
                draw_txt(renderer, ox + 498, ry + 5, tbuf, kBrass, 48);
            }

            const std::int32_t op_cnt = ctx.pm->operational_building_count(pid);
            const std::int32_t inact_cnt = ctx.pm->inactive_building_count(pid);
            const std::int32_t dmg_cnt = ctx.pm->damaged_or_destroyed_count(pid);
            char ebuf[24];
            if (inact_cnt > 0) {
                std::snprintf(ebuf, sizeof(ebuf), "%d/7-%d%s", op_cnt, inact_cnt, dmg_cnt > 0 ? "!" : "");
            } else {
                std::snprintf(ebuf, sizeof(ebuf), "%d/7%s", op_cnt, dmg_cnt > 0 ? "!" : "");
            }
            const Color ecol = (dmg_cnt > 0) ? kWarn : ((inact_cnt > 0) ? kBrass : kCream);
            draw_txt(renderer, ox + 558, ry + 5, ebuf, ecol, 56);

            const bool inst_r = ctx.pm->installed_building_level(pid, province::BuildingType::Railroad) > 0U;
            const bool act_r = ctx.pm->is_building_active(pid, province::BuildingType::Railroad);
            const bool inst_h = ctx.pm->installed_building_level(pid, province::BuildingType::Harbor) > 0U;
            const bool act_h = ctx.pm->is_building_active(pid, province::BuildingType::Harbor);
            const auto* rslot = ctx.pm->find_building_by_type(pid, province::BuildingType::Railroad);
            const auto* hslot = ctx.pm->find_building_by_type(pid, province::BuildingType::Harbor);
            const bool r_dest = (rslot != nullptr && rslot->state == province::BuildingState::Destroyed);
            const bool h_dest = (hslot != nullptr && hslot->state == province::BuildingState::Destroyed);
            char ibuf[16];
            std::snprintf(ibuf, sizeof(ibuf), "%s/%s",
                          r_dest ? "X" : (act_r ? "F" : (inst_r ? "f" : "-")),
                          wp.is_coastal ? (h_dest ? "X" : (act_h ? "P" : (inst_h ? "p" : "."))) : "x");
            const Color icol = (r_dest || h_dest) ? kWarn : ((act_r || act_h) ? kCyan : ((inst_r || inst_h) ? kBrass : kMuted));
            draw_txt(renderer, ox + 628, ry + 5, ibuf, icol, 50);

            char gbuf[16];
            std::snprintf(gbuf, sizeof(gbuf), "%d", count_garrison_units(*ctx.mil, pid));
            draw_txt(renderer, ox + 710, ry + 5, gbuf, kCream, 44);

            const std::size_t qn = ctx.pm->total_pending_constructions(pid);
            char wbuf[16];
            std::snprintf(wbuf, sizeof(wbuf), "%zu", qn);
            draw_txt(renderer, ox + 780, ry + 5, wbuf, qn > 0U ? kBrass : kMuted, 36);

            sbtn({826, 70 + i * 19 + 1, 114, 15}, "ABRIR CIUDAD >", is_sel, kCream);
            if (ctx.tooltips != nullptr && mouse_lx >= 0 && mouse_ly >= 0 &&
                in_rect(mouse_lx, mouse_ly, UiRect{12, 70 + i * 19, 936, 17})) {
                TooltipCard tc = build_province_morale_card(ctx.tooltips->context(), pid);
                tc.add_concept_link("Ferrocarril", ConceptId::Railroad);
                tc.add_concept_link("Fortaleza", ConceptId::Fortress);
                ctx.tooltips->set_hover(ox + mouse_lx, oy + mouse_ly, tc);
            }
        }

        // Franja inferior de gestión rápida post-conquista
        const SDL_Rect bulk_bg{ox + 10, oy + 458, 940, 48};
        set_c(renderer, kBgSub);
        SDL_RenderFillRect(renderer, &bulk_bg);
        set_c(renderer, kBorder);
        SDL_RenderDrawRect(renderer, &bulk_bg);
        draw_txt(renderer, ox + 16, oy + 464,
                 "GESTIÓN RÁPIDA POST-CONQUISTA (CTRL+CLIC PARA MULTI-SELECCIÓN):",
                 kBrass, 420);
        if (!ui.feedback_msg.empty()) {
            draw_txt(renderer, ox + 452, oy + 464, ui.feedback_msg.c_str(), kGood, 492);
        }
        sbtn({16,  480, 112, 20}, "SEL. OCUPADAS", !ui.multi_selected.empty(), kWarn);
        sbtn({134, 480, 148, 20}, "REPARAR DAÑOS", false, kBrass);
        sbtn({288, 480, 148, 20}, "CONSTR. FORTALEZA", false, kCream);
        sbtn({442, 480, 148, 20}, "OFIC. RECLUTAM.", false, kCream);
        sbtn({596, 480, 144, 20}, "REACTIVAR SUSP.", false, kGood);
        sbtn({746, 480, 108, 20}, "LIMPIAR SEL.", false, kMuted);

        return;
    }

    // ScreenMode::ProvinceCity
    const std::uint16_t pid = (ctx.selected_province != nullptr && *ctx.selected_province < ctx.world->provinces.size())
        ? *ctx.selected_province : 0U;
    const auto& wp = ctx.world->provinces[pid];
    const auto* ps = ctx.pm->province_state(pid);
    const auto* pe = ctx.econ->province_economy(pid);
    if (ps == nullptr) return;
    const std::uint8_t player_nat = effective_player_nat(ctx);
    const bool is_owned = (wp.nation_id == player_nat);
    const std::int32_t garrison = count_garrison_units(*ctx.mil, pid);

    auto lbtn = [&](UiRect r, const char* lbl, bool act, Color c, bool warn = false) {
        draw_btn(renderer, UiRect{ox + r.x, oy + r.y, r.w, r.h}, lbl, act, c, warn);
    };

    // --- ZONA IZQUIERDA ---
    const SDL_Rect left_bg{ox, oy + kTopY, kLeftW, kPanelH};
    set_c(renderer, kBgDark);
    SDL_RenderFillRect(renderer, &left_bg);
    set_c(renderer, kBorder);
    SDL_RenderDrawRect(renderer, &left_bg);

    char hdr[48];
    std::snprintf(hdr, sizeof(hdr), "#%u %s", static_cast<unsigned>(pid + 1U), wp.name.c_str());
    draw_txt(renderer, ox + 8, oy + 28, hdr, kBrass, 240);

    const char* owner_name = (wp.nation_id < ctx.world->nations.size())
        ? ctx.world->nations[wp.nation_id].name.c_str() : "Neutral";
    draw_txt(renderer, ox + 8, oy + 44, owner_name, is_owned ? kGood : kWarn, 130);
    if (ps->is_capital) {
        draw_txt(renderer, ox + 144, oy + 44, "[CAPITAL NACIONAL]", kBrass, 108);
    } else if (is_owned) {
        lbtn(kBtnMoveCap, "MOVER CAP ($150)", false, kBrass);
    }

    lbtn(kLeftTabGen, "GEN", ui.left_tab == CityLeftTab::General, kCream);
    lbtn(kLeftTabEco, "ECO", ui.left_tab == CityLeftTab::Economy, kCream);
    lbtn(kLeftTabMil, "MIL", ui.left_tab == CityLeftTab::Military, kCream);
    lbtn(kLeftTabQue, "OBRAS", ui.left_tab == CityLeftTab::Queue, kBrass);

    if (ui.left_tab == CityLeftTab::General) {
        draw_txt(renderer, ox + 8, oy + 86, "ESTADO Y MORAL PROVINCIAL", kBrass, 240);
        // Barra visual de moral 0..100
        const SDL_Rect m_bg{ox + 8, oy + 100, 174, 12};
        set_c(renderer, Color{16, 18, 20, 255});
        SDL_RenderFillRect(renderer, &m_bg);
        const int mw = (172 * std::clamp(ps->morale, 0, 100)) / 100;
        const SDL_Rect m_fg{ox + 9, oy + 101, mw, 10};
        set_c(renderer, ps->morale >= 70 ? kGood : (ps->morale >= 33 ? kBrass : kWarn));
        SDL_RenderFillRect(renderer, &m_fg);
        char mb[32];
        std::snprintf(mb, sizeof(mb), "%d%% (%+d)", ps->morale, ps->morale_delta);
        draw_txt(renderer, ox + 188, oy + 102, mb, kCream, 64);

        char t1[64], t2[64], t3[64];
        std::snprintf(t1, sizeof(t1), "OBJETIVO: %d%% | RIESGO REV.: %d%%", ps->target_morale, ps->revolt_risk_pct);
        draw_txt(renderer, ox + 8, oy + 120, t1, (ps->revolt_risk_pct > 0) ? kWarn : kMuted, 240);
        if (ps->is_capital) {
            std::snprintf(t2, sizeof(t2), "SEDE CENTRAL (DIST. CAPITAL: 0)");
        } else if (ps->capital_distance_hops < 0) {
            std::snprintf(t2, sizeof(t2), "INCOMUNICADA CON LA CAPITAL");
        } else {
            std::snprintf(t2, sizeof(t2), "DIST. CAPITAL: %d SALTOS%s",
                          ps->capital_distance_hops, ps->capital_link_by_rail ? " (FERROC.)" : "");
        }
        draw_txt(renderer, ox + 8, oy + 134, t2, (ps->capital_distance_hops < 0) ? kWarn : kCyan, 240);
        const auto* ti = ctx.mil->province_terrain(pid);
        const char* terr_lbl = (ti != nullptr)
            ? (((ti->flags & engine::military::kTerrainMountains) != 0U &&
                ti->primary_terrain != engine::military::TerrainType::Mountains)
                   ? "Montaña"
                   : engine::military::terrain_name_es(ti->primary_terrain))
            : "Llanura";
        std::snprintf(t3, sizeof(t3), "TERRENO: %s (%s) | GUARN: %d",
                      terr_lbl, wp.is_coastal ? "COSTA" : "INT.", garrison);
        draw_txt(renderer, ox + 8, oy + 148, t3,
                 (ti != nullptr && (ti->flags & engine::military::kTerrainMountains) != 0U) ? kBrass : kCream, 240);

        // Tarjeta compacta de desglose bajo demanda (reemplaza la lista de 8 líneas permanentes)
        const auto& mf = ps->morale_factors;
        const std::int32_t net_pen = mf.capital_distance_penalty + mf.food_shortage_penalty +
                                     mf.energy_money_penalty + mf.war_weariness_penalty +
                                     mf.occupation_shock_penalty;
        const std::int32_t net_bon = mf.garrison_effect + mf.building_bonus + mf.neighbor_pull;

        const SDL_Rect fbox{ox + 8, oy + 170, 240, 74};
        set_c(renderer, kBgSub);
        SDL_RenderFillRect(renderer, &fbox);
        set_c(renderer, (mouse_lx >= 8 && mouse_lx < 248 && mouse_ly >= 98 && mouse_ly < 244) ? kBrass : kBorder);
        SDL_RenderDrawRect(renderer, &fbox);
        draw_txt(renderer, ox + 14, oy + 178, "RESUMEN DE FACTORES (TOOLTIP)", kBrass, 228);
        char s_row1[56], s_row2[56];
        std::snprintf(s_row1, sizeof(s_row1), "Base territorial:   %+4d", mf.base_core_or_occupied);
        std::snprintf(s_row2, sizeof(s_row2), "Penaliz.: %+d | Bonos: %+d", net_pen, net_bon);
        draw_txt(renderer, ox + 14, oy + 196, s_row1, kCream, 228);
        draw_txt(renderer, ox + 14, oy + 212, s_row2, (net_pen < 0) ? kWarn : kGood, 228);
        draw_txt(renderer, ox + 14, oy + 228, "Pasa el cursor o pulsa F2 p/ fijar", kCyan, 228);

        // Resumen defensivo y productivo
        char psum1[64], psum2[64], psum3[64];
        std::snprintf(psum1, sizeof(psum1), "MOD. PRODUCCIÓN: %d %%", ctx.pm->compute_province_production_modifier_pct(pid));
        std::snprintf(psum2, sizeof(psum2), "REDUCCIÓN DAÑO FORTALEZA: -%d %%", ctx.pm->fortress_damage_reduction_pct(pid));
        std::snprintf(psum3, sizeof(psum3), "OCULTACIÓN ESPIONAJE: NV %d", ctx.pm->fortress_concealment_level(pid));
        draw_txt(renderer, ox + 8, oy + 266, psum1, kGood, 240);
        draw_txt(renderer, ox + 8, oy + 282, psum2, kCyan, 240);
        draw_txt(renderer, ox + 8, oy + 298, psum3, (ctx.pm->fortress_concealment_level(pid) >= 2) ? kBrass : kMuted, 240);

        if (ctx.tooltips != nullptr && mouse_lx >= 0 && mouse_ly >= 0) {
            const auto& tctx = ctx.tooltips->context();
            if (in_rect(mouse_lx, mouse_ly, UiRect{8, 86, 240, 158})) {
                if (in_rect(mouse_lx, mouse_ly, UiRect{8, 116, 240, 18}) && ps->revolt_risk_pct > 0) {
                    ctx.tooltips->set_hover(ox + mouse_lx, oy + mouse_ly, build_province_revolt_card(tctx, pid));
                } else {
                    ctx.tooltips->set_hover(ox + mouse_lx, oy + mouse_ly, build_province_morale_card(tctx, pid));
                }
            } else if (in_rect(mouse_lx, mouse_ly, UiRect{8, 278, 240, 34})) {
                ctx.tooltips->set_hover_concept(ox + mouse_lx, oy + mouse_ly, ConceptId::Fortress);
            } else if (in_rect(mouse_lx, mouse_ly, UiRect{8, 262, 240, 16})) {
                ctx.tooltips->set_hover_concept(ox + mouse_lx, oy + mouse_ly, ConceptId::MoraleProvincial);
            }
        }
    } else if (ui.left_tab == CityLeftTab::Economy) {
        draw_txt(renderer, ox + 8, oy + 86, "ECONOMÍA DE LA PROVINCIA", kBrass, 240);
        if (pe != nullptr) {
            char e1[64], e2[64], e3[64];
            std::snprintf(e1, sizeof(e1), "PRIMARIO: %s +%lld (BASE %lld)",
                          engine::economy::resource_subtype_name_es(pe->primary_subtype, pe->primary_resource),
                          static_cast<long long>(pe->effective_production),
                          static_cast<long long>(pe->base_production));
            draw_txt(renderer, ox + 8, oy + 104, e1, kCream, 240);
            if (pe->has_secondary_resource) {
                std::snprintf(e2, sizeof(e2), "DOBLE FUENTE: 2x %s (+%lld c/u)",
                              engine::economy::resource_subtype_name_es(pe->primary_subtype, pe->primary_resource),
                              static_cast<long long>(pe->effective_production));
                draw_txt(renderer, ox + 8, oy + 118, e2, kBrass, 240);
            } else {
                draw_txt(renderer, ox + 8, oy + 118, "FUENTE: Simple (1 yacimiento)", kMuted, 240);
            }
            std::snprintf(e3, sizeof(e3), "EFICIENCIA TOTAL: %d %% | FISCAL: %d %%",
                          pe->modifier_pct, pe->tax_modifier_pct);
            draw_txt(renderer, ox + 8, oy + 134, e3, kGood, 240);
        }
        {
            const auto mr = ctx.pm->calculate_maintenance_savings(wp.nation_id, pid);
            const std::size_t mi = static_cast<std::size_t>(engine::economy::ResourceId::Money);
            char mbuf[64];
            std::snprintf(mbuf, sizeof(mbuf), "MANT: %lld$/d | AHORRO: %lld$/d",
                          static_cast<long long>(mr.active_upkeep[mi]),
                          static_cast<long long>(mr.saved_upkeep[mi]));
            draw_txt(renderer, ox + 8, oy + 148, mbuf, mr.saved_upkeep[mi] > 0 ? kCyan : kMuted, 240);
        }
        if (const auto* ne = ctx.econ->nation_economy(wp.nation_id)) {
            draw_txt(renderer, ox + 8, oy + 168, "RESERVAS NACIONALES DISPONIBLES:", kBrass, 240);
            for (std::size_t r = 0; r < engine::economy::kResourceCount; ++r) {
                const auto rid = static_cast<engine::economy::ResourceId>(r);
                const auto& lg = ne->resources[r];
                char line[64];
                std::snprintf(line, sizeof(line), "%-9s %6lld (%+lld/d)",
                              engine::economy::resource_name_es(rid),
                              static_cast<long long>(lg.stock),
                              static_cast<long long>(lg.net_variation));
                draw_txt(renderer, ox + 8, oy + 186 + static_cast<int>(r) * 14, line,
                         lg.last_deficit > 0 ? kWarn : kCream, 240);
                if (ctx.tooltips != nullptr && in_rect(mouse_lx, mouse_ly, UiRect{8, 184 + static_cast<int>(r) * 14, 240, 14})) {
                    ctx.tooltips->set_hover(ox + mouse_lx, oy + mouse_ly,
                                            build_resource_card(ctx.tooltips->context(), wp.nation_id, rid));
                }
            }
        }
    } else if (ui.left_tab == CityLeftTab::Military) {
        draw_txt(renderer, ox + 8, oy + 84, "GUARNICIÓN Y RECLUTAMIENTO", kBrass, 210);
        lbtn({184, 82, 28, 14}, "<", ui.mil_recruit_page > 0, kCream);
        lbtn({216, 82, 28, 14}, ">", ui.mil_recruit_page < 2, kCream);

        // Lista breve de ejércitos estacionados
        int gy = 104;
        int shown = 0;
        for (const auto& a : ctx.mil->armies()) {
            if (!a.is_alive() || a.location_province != pid) continue;
            char al[64];
            std::snprintf(al, sizeof(al), "%s (%d ud, M:%d%%)", a.name.c_str(), a.total_quantity(), a.morale);
            draw_txt(renderer, ox + 8, oy + gy, al, (a.owner_nation == player_nat) ? kGood : kWarn, 240);
            gy += 14;
            if (++shown >= 5) break;
        }
        if (shown == 0) {
            draw_txt(renderer, ox + 8, oy + 104, "Sin tropas estacionadas en la ciudad.", kMuted, 240);
        }

        draw_txt(renderer, ox + 8, oy + 194, "FABRICAR UNIDADES:", kBrass, 168);
        const std::int32_t local_u_orders = count_province_unit_orders(*ctx.mil, player_nat, pid);
        char qbadge[24];
        std::snprintf(qbadge, sizeof(qbadge), "COLA:%d", local_u_orders);
        lbtn({182, 190, 66, 15}, qbadge, local_u_orders > 0, local_u_orders > 0 ? kCyan : kMuted);
        const int per_pg = 4;
        const int start_i = ui.mil_recruit_page * per_pg;
        for (int r = 0; r < per_pg; ++r) {
            const int uidx = start_i + r;
            if (uidx < 0 || uidx >= static_cast<int>(kCityRecruitableUnits.size())) break;
            const auto ut = kCityRecruitableUnits[static_cast<std::size_t>(uidx)];
            const auto& udef = military::unit_def(ctx.mil->config(), ut);
            const int ry = 212 + r * 62;
            const SDL_Rect ubox{ox + 8, oy + ry, 240, 56};
            set_c(renderer, kBgSub);
            SDL_RenderFillRect(renderer, &ubox);
            set_c(renderer, kBorder);
            SDL_RenderDrawRect(renderer, &ubox);

            std::int64_t eff_sec = udef.production_time_seconds;
            const char* deny = nullptr;
            const bool allowed = is_owned &&
                ctx.pm->can_recruit_unit_in_province(player_nat, pid, ut, udef.production_time_seconds, eff_sec, &deny) &&
                (!udef.requires_coast || wp.is_coastal);

            Color nat_col{96, 128, 160, 255};
            if (ctx.world != nullptr && player_nat < ctx.world->nations.size()) {
                nat_col = ctx.world->nations[player_nat].color;
            }
            military::draw_unit_sprite_16bit(renderer, ut, ox + 216, oy + ry + 6, nat_col, 1);

            char tline[64], cline[64];
            std::snprintf(tline, sizeof(tline), "%s (%.1fh)", udef.name_es, static_cast<double>(eff_sec) / 3600.0);
            draw_txt(renderer, ox + 12, oy + ry + 5, tline, allowed ? kCream : kMuted, 200);
            format_compact_cost(udef.build_cost, cline, sizeof(cline));
            draw_txt(renderer, ox + 12, oy + ry + 18, cline, kMuted, 200);
            if (!allowed) {
                const char* rsn = !is_owned ? "Provincia extranjera"
                    : ((deny != nullptr) ? deny : "Requiere costa");
                draw_txt(renderer, ox + 12, oy + ry + 36, rsn, kWarn, 166);
            } else {
                draw_txt(renderer, ox + 12, oy + ry + 36, "LISTO PARA PRODUCIR", kGood, 166);
            }
            if (is_owned) {
                lbtn({182, ry + 34, 62, 16}, "RECLUTAR", allowed, allowed ? kGood : kMuted);
            }
            if (ctx.tooltips != nullptr && in_rect(mouse_lx, mouse_ly, UiRect{8, ry, 240, 56})) {
                TooltipCard tc;
                tc.reset(TooltipCardKind::Action, udef.name_es, allowed ? "Listo para reclutar" : "NO DISPONIBLE");
                char stat_b[48];
                std::snprintf(stat_b, sizeof(stat_b), "%d", udef.attack);
                tc.add_pair("Ataque base:", stat_b, TooltipTone::Text);
                std::snprintf(stat_b, sizeof(stat_b), "%d | HP %d", udef.defense, udef.max_hp);
                tc.add_pair("Defensa / Resistencia:", stat_b, TooltipTone::Cyan);
                std::snprintf(stat_b, sizeof(stat_b), "%.1f h", static_cast<double>(eff_sec) / 3600.0);
                tc.add_pair("Tiempo construcción:", stat_b, TooltipTone::Brass);
                tc.add_pair("Coste:", cline, TooltipTone::Muted);
                if (!allowed) {
                    const char* rsn = !is_owned ? "Provincia extranjera" : ((deny != nullptr) ? deny : "Requiere costa");
                    tc.add_pair("Motivo bloqueo:", rsn, TooltipTone::Bad);
                }
                tc.add_concept_link("Suministros", ConceptId::Supplies);
                tc.add_concept_link("Cap. industrial", ConceptId::IndustrialCapacity);
                ctx.tooltips->set_hover(ox + mouse_lx, oy + mouse_ly, tc);
            }
        }
    } else { // CityLeftTab::Queue
        draw_txt(renderer, ox + 8, oy + 86, "OBRAS ACTIVAS:", kBrass, 152);
        lbtn({166, 82, 82, 15}, "COLAS GLOB.>", false, kCyan);
        int row_y = 104;
        int active_cnt = 0;
        const std::int64_t now = ctx.sim->current_time();
        for (std::size_t s = 1U; s < province::kMaxProvinceParcels; ++s) {
            const auto& sl = ps->slots[s];
            if (!sl.is_busy()) continue;
            ++active_cnt;
            char rtb[24];
            format_remaining_hm(std::max<std::int64_t>(0, sl.build_complete_time - now), rtb, sizeof(rtb));
            char lb[48];
            std::snprintf(lb, sizeof(lb), "%s Nv%u (%s)",
                          province::building_short_es(sl.type),
                          static_cast<unsigned>(sl.target_level), rtb);
            draw_txt(renderer, ox + 8, oy + row_y + 4, lb, kBrass, 184);
            if (is_owned) {
                lbtn({196, row_y + 1, 50, 14}, "CANC", true, kCream, true);
            }
            row_y += 20;
            if (active_cnt >= 2) break;
        }
        if (active_cnt == 0) {
            draw_txt(renderer, ox + 8, oy + 104, "Ninguna obra activa ahora.", kMuted, 240);
        }

        const int qstart = std::max(row_y + 8, 134);
        draw_txt(renderer, ox + 8, oy + qstart, "COLA DE EDIFICIOS:", kBrass, 240);
        int qy = qstart + 16;
        if (ps->construction_queue.empty()) {
            draw_txt(renderer, ox + 8, oy + qy, "Sin obras en espera.", kMuted, 240);
        } else {
            for (std::size_t qi = 0; qi < ps->construction_queue.size() && qi < 4U; ++qi) {
                const auto& q = ps->construction_queue[qi];
                char rtb[24];
                format_remaining_hm(std::max<std::int64_t>(0, q.duration_seconds), rtb, sizeof(rtb));
                char qb[48];
                std::snprintf(qb, sizeof(qb), "#%zu %s Nv%u (%s)",
                              qi + 1U, province::building_short_es(q.type),
                              static_cast<unsigned>(q.target_level), rtb);
                draw_txt(renderer, ox + 8, oy + qy + 4, qb, kCream, 184);
                if (is_owned) {
                    lbtn({196, qy + 1, 50, 14}, "QUITAR", false, kWarn);
                }
                qy += 18;
            }
        }

        const int ustart = std::max(qy + 8, 240);
        draw_txt(renderer, ox + 8, oy + ustart, "PRODUCCIÓN DE UNIDADES:", kCyan, 240);
        int uy = ustart + 16;
        int u_shown = 0;
        for (const auto& po : ctx.mil->production_orders()) {
            if (po.nation_id != wp.nation_id || po.province_id != pid) continue;
            const auto& udef = military::unit_def(ctx.mil->config(), po.unit_type);
            char rtb[24];
            format_remaining_hm(std::max<std::int64_t>(0, po.completion_time - now), rtb, sizeof(rtb));
            char ub[48];
            std::snprintf(ub, sizeof(ub), "%s x%d (%s)", udef.name_es, po.quantity, rtb);
            draw_txt(renderer, ox + 8, oy + uy + 4, ub, kCream, 184);
            if (is_owned) {
                lbtn({196, uy + 1, 50, 14}, "CANC", true, kCream, true);
            }
            uy += 18;
            if (++u_shown >= 5) break;
        }
        if (u_shown == 0) {
            draw_txt(renderer, ox + 8, oy + uy, "Sin unidades en cola aquí.", kMuted, 240);
        }

        const int log_y = 376;
        draw_txt(renderer, ox + 8, oy + log_y, "REGISTRO RECIENTE:", kBrass, 240);
        for (std::size_t k = 0; k < 4U; ++k) {
            const auto* ev = ctx.pm->recent_event(k);
            if (ev == nullptr) break;
            draw_txt(renderer, ox + 8, oy + log_y + 16 + static_cast<int>(k) * 14, ev->text,
                     ev->is_warning ? kWarn : kCream, 240);
        }
    }

    // --- ZONA CENTRAL (ESCENA ISOMÉTRICA INTERACTIVA) ---
    const SDL_Rect center_hdr{ox + kCenterX, oy + kTopY, kCenterW, 24};
    set_c(renderer, kBgSub);
    SDL_RenderFillRect(renderer, &center_hdr);
    set_c(renderer, kBorder);
    SDL_RenderDrawRect(renderer, &center_hdr);

    lbtn(kCityBtnPrevProv, "< ANT", false, kCream);
    lbtn(kCityBtnNextProv, "SIG >", false, kCream);
    lbtn(kCityBtnList, "LISTA (L)", false, kBrass);
    lbtn(kCityBtnMap, "MAPA (ESC)", false, kCream);
    lbtn(kCityBtnZoomOut, "Z-", false, kBrass);
    lbtn(kCityBtnZoomIn, "Z+", false, kBrass);
    lbtn(kCityBtnCamRst, "RST", false, kMuted);
    if (ctx.dev_mode) {
        lbtn(kCityBtnStepDay, "+1 DÍA", false, kGood);
    } else {
        draw_txt(renderer, ox + kCityBtnStepDay.x + 2, oy + kCityBtnStepDay.y + 4,
                 is_owned ? "PROPIA" : "EXTRANJ.", is_owned ? kGood : kWarn, 68);
    }

    province::IsoCamera cam = ui.iso_cam;
    cam.viewport_x = ox + kCenterX;
    cam.viewport_y = oy + 46;
    cam.viewport_w = kCenterW;
    cam.viewport_h = 442;
    if (ctx.iso != nullptr) {
        ctx.iso->render_scene(
            renderer, cam, *ps, wp, garrison, ctx.sim->current_time(),
            ui.anim_tick, ui.hovered_parcel, ui.selected_parcel);
    }

    // Tira selectora directa de las 8 parcelas bajo el lienzo isométrico
    const SDL_Rect strip_bg{ox + kCenterX, oy + 488, kCenterW, 24};
    set_c(renderer, kBgSub);
    SDL_RenderFillRect(renderer, &strip_bg);
    set_c(renderer, kBorder);
    SDL_RenderDrawRect(renderer, &strip_bg);
    static constexpr const char* kSlotShort[8] = {
        "AYUN", "P1", "P2", "P3", "P4", "FERR", "PUER", "EXT"
    };
    for (std::size_t p = 0; p < province::kMaxProvinceParcels; ++p) {
        const auto& sl = ps->slots[p];
        const bool na = (province::default_parcel_layout()[p].is_coastal_dock && !wp.is_coastal);
        const char* lbl = (p > 0U && sl.occupied) ? province::building_short_es(sl.type) : kSlotShort[p];
        const UiRect pr{kCenterX + 4 + static_cast<int>(p) * 55, 491, 52, 18};
        const bool sel = (ui.selected_parcel == p);
        const bool is_dest = (p > 0U && sl.state == province::BuildingState::Destroyed);
        const bool is_inact = (p > 0U && sl.occupied && !sl.is_busy() && !is_dest && !sl.is_active());
        const Color sc = na ? kMuted
            : (is_dest ? kWarn
            : (sl.is_busy() ? kBrass
            : (is_inact ? kMuted
            : (sl.occupied ? kGood : kCream))));
        draw_btn(renderer, UiRect{ox + pr.x, oy + pr.y, pr.w, pr.h},
                 na ? "N/A" : lbl, sel, sc);
    }

    // --- ZONA DERECHA (GESTIÓN DEL ELEMENTO SELECCIONADO) ---
    const SDL_Rect right_bg{ox + kRightX, oy + kTopY, kRightW, kPanelH};
    set_c(renderer, kBgDark);
    SDL_RenderFillRect(renderer, &right_bg);
    set_c(renderer, kBorder);
    SDL_RenderDrawRect(renderer, &right_bg);

    const std::uint8_t p_idx = std::min<std::uint8_t>(ui.selected_parcel, province::kMaxProvinceParcels - 1U);
    const auto* slot = ctx.pm->find_parcel(pid, p_idx);
    if (slot == nullptr) return;

    const auto& layout = province::default_parcel_layout()[p_idx];
    draw_txt(renderer, ox + kRightX + 10, oy + 28,
             (p_idx == 0U) ? (ps->is_capital ? "PALACIO CAPITAL" : "AYUNTAMIENTO")
                           : (slot->occupied ? province::building_name_es(slot->type) : "PARCELA DISPONIBLE"),
             kBrass, 236);
    draw_txt(renderer, ox + kRightX + 10, oy + 42, layout.zone_label_es, kMuted, 236);

    if (p_idx == 0U) {
        draw_txt(renderer, ox + kRightX + 10, oy + 72, "NÚCLEO ADMINISTRATIVO LOCAL", kCream, 236);
        char s1[64], s2[64], s3[64];
        std::snprintf(s1, sizeof(s1), "EDIFICIOS ACTIVOS: %d / 7", ctx.pm->operational_building_count(pid));
        std::snprintf(s2, sizeof(s2), "MORAL ACTUAL: %d %% (OBJ %d %%)", ps->morale, ps->target_morale);
        std::snprintf(s3, sizeof(s3), "OBRAS EN CURSO / COLA: %zu", ctx.pm->total_pending_constructions(pid));
        draw_txt(renderer, ox + kRightX + 10, oy + 94, s1, kGood, 236);
        draw_txt(renderer, ox + kRightX + 10, oy + 110, s2, kCream, 236);
        draw_txt(renderer, ox + kRightX + 10, oy + 126, s3, kBrass, 236);

        draw_txt(renderer, ox + kRightX + 10, oy + 162, "HAZ CLIC EN UNA PARCELA ESTACADA", kCyan, 236);
        draw_txt(renderer, ox + kRightX + 10, oy + 176, "PARA CONSTRUIR NUEVAS INSTALACIONES.", kCyan, 236);
        if (is_owned && !ps->is_capital) {
            lbtn({kRightX + 10, 446, kRightW - 20, 20}, "TRASLADAR CAPITAL AQUÍ ($150)", false, kBrass);
        }
    } else if (!slot->occupied) {
        const auto candidates = valid_types_for_parcel(p_idx, wp.is_coastal);
        if (candidates.empty()) {
            draw_txt(renderer, ox + kRightX + 10, oy + 80, "Requiere provincia costera.", kWarn, 236);
            return;
        }
        if (candidates.size() > 3U) {
            lbtn({kRightX + 168, 56, 36, 14}, "< ANT", ui.build_list_page > 0, kCream);
            lbtn({kRightX + 208, 56, 36, 14}, "SIG >", (ui.build_list_page + 1) * 3 < static_cast<int>(candidates.size()), kCream);
        }
        const int start_c = ui.build_list_page * 3;
        for (int i = 0; i < 3 && (start_c + i) < static_cast<int>(candidates.size()); ++i) {
            const auto bt = candidates[static_cast<std::size_t>(start_c + i)];
            const auto& spec = province::building_spec(bt);
            const auto cost = ctx.pm->calculate_build_cost(bt, 1U);
            const std::int64_t dur_h = ctx.pm->calculate_build_duration_seconds(bt, 1U, pid) / 3600;
            const int cy = 82 + i * 132;
            const SDL_Rect card{ox + kRightX + 8, oy + cy, kRightW - 16, 122};
            set_c(renderer, kBgSub);
            SDL_RenderFillRect(renderer, &card);
            set_c(renderer, kBorder);
            SDL_RenderDrawRect(renderer, &card);

            std::string reason;
            const bool can_b = is_owned && ctx.pm->can_build_in_parcel(player_nat, pid, p_idx, bt, &reason);
            const bool can_pay = is_owned && ctx.econ->can_afford(player_nat, cost);

            char hdr_b[64];
            std::snprintf(hdr_b, sizeof(hdr_b), "%s (Max %u, %lldh)",
                          province::building_name_es(bt), static_cast<unsigned>(spec.max_level), static_cast<long long>(dur_h));
            draw_txt(renderer, ox + kRightX + 14, oy + cy + 6, hdr_b, (can_b && can_pay) ? kBrass : kCream, 228);

            char cbuf[72];
            format_cost_short(cost, cbuf, sizeof(cbuf));
            draw_txt(renderer, ox + kRightX + 14, oy + cy + 22, cbuf, can_pay ? kGood : kWarn, 228);

            draw_txt(renderer, ox + kRightX + 14, oy + cy + 38, spec.summary_es, kMuted, 228);
            std::string warn_msg;
            const bool has_warn = can_b && ctx.pm->has_unnecessary_building_warning(
                player_nat, pid, p_idx, bt, &warn_msg);
            if (!can_b && !reason.empty()) {
                draw_txt(renderer, ox + kRightX + 14, oy + cy + 78, reason.c_str(), kWarn, 228);
            } else if (has_warn && !warn_msg.empty()) {
                draw_txt(renderer, ox + kRightX + 14, oy + cy + 62, warn_msg.c_str(), kBrass, 228);
                char uline[64];
                format_compact_cost(spec.upkeep_per_level, uline, sizeof(uline));
                char ufull[80];
                std::snprintf(ufull, sizeof(ufull), "Mant/día: %s", uline);
                draw_txt(renderer, ox + kRightX + 14, oy + cy + 78, ufull, kCyan, 228);
            } else {
                char uline[64];
                format_compact_cost(spec.upkeep_per_level, uline, sizeof(uline));
                char ufull[80];
                std::snprintf(ufull, sizeof(ufull), "Mant/día: %s", uline);
                draw_txt(renderer, ox + kRightX + 14, oy + cy + 78, ufull, kCyan, 228);
            }
            const bool enq = can_b && ctx.pm->has_active_construction(pid);
            if (is_owned) {
                lbtn({kRightX + 12, cy + 98, kRightW - 24, 18},
                     enq ? "PONER EN COLA" : "CONSTRUIR",
                     can_b && can_pay,
                     (can_b && can_pay) ? kCream : kMuted);
            }
            if (ctx.tooltips != nullptr && in_rect(mouse_lx, mouse_ly, UiRect{kRightX + 8, cy, kRightW - 16, 122})) {
                TooltipCard tc;
                tc.reset(TooltipCardKind::Action, province::building_name_es(bt),
                         (can_b && can_pay) ? (enq ? "Entra en cola" : "Construcción inmediata") : "NO DISPONIBLE");
                tc.add_wrap(spec.summary_es, TooltipTone::Text);
                tc.add_pair("Coste:", cbuf, can_pay ? TooltipTone::Good : TooltipTone::Bad);
                char uline_t[64];
                format_compact_cost(spec.upkeep_per_level, uline_t, sizeof(uline_t));
                tc.add_pair("Mantenimiento/nv:", uline_t, TooltipTone::Cyan);
                char dur_t[32];
                std::snprintf(dur_t, sizeof(dur_t), "%lld h", static_cast<long long>(dur_h));
                tc.add_pair("Duración prevista:", dur_t, TooltipTone::Brass);
                if (!can_b && !reason.empty()) {
                    tc.add_pair("Requisito incumplido:", reason.c_str(), TooltipTone::Bad);
                } else if (!can_pay) {
                    tc.add_pair("Requisito incumplido:", "Recursos insuficientes", TooltipTone::Bad);
                }
                if (bt == province::BuildingType::Fortress) tc.add_concept_link("Fortaleza", ConceptId::Fortress);
                else if (bt == province::BuildingType::Railroad) tc.add_concept_link("Ferrocarril", ConceptId::Railroad);
                else if (bt == province::BuildingType::Harbor) tc.add_concept_link("Puerto", ConceptId::Harbor);
                else if (bt == province::BuildingType::Factory) tc.add_concept_link("Cap. industrial", ConceptId::IndustrialCapacity);
                ctx.tooltips->set_hover(ox + mouse_lx, oy + mouse_ly, tc);
            }
        }
    } else {
        // Detalles de edificio existente / en obra
        const auto& spec = province::building_spec(slot->type);
        const bool is_dest = (slot->state == province::BuildingState::Destroyed);
        const bool is_disabled = (slot->state == province::BuildingState::Disabled || !slot->enabled);
        const bool is_suspended = (slot->state == province::BuildingState::Suspended || slot->auto_suspended);
        const Color state_col = is_dest ? kWarn : ((is_disabled || is_suspended) ? kBrass : kCream);

        char l1[64], l2[64], l3[64];
        std::snprintf(l1, sizeof(l1), "NV: %u/%u | %s",
                      static_cast<unsigned>(slot->level), static_cast<unsigned>(spec.max_level),
                      province::building_state_es(slot->state));
        std::snprintf(l2, sizeof(l2), "INTEGRIDAD: %d %%", slot->integrity_pct);
        draw_txt(renderer, ox + kRightX + 10, oy + 68, l1, state_col, 236);
        draw_txt(renderer, ox + kRightX + 10, oy + 84, l2,
                 (is_dest || slot->integrity_pct < 100) ? kWarn : kGood, 236);
        draw_txt(renderer, ox + kRightX + 10, oy + 102, spec.summary_es, kMuted, 236);

        const auto unit_upkeep = is_dest ? std::array<std::int64_t, engine::economy::kResourceCount>{}
                                         : ctx.pm->slot_daily_upkeep(*slot);
        char uline[64];
        format_compact_cost(unit_upkeep, uline, sizeof(uline));
        if (slot->is_active()) {
            std::snprintf(l3, sizeof(l3), "MANT. ACTIVO: %s", uline);
            draw_txt(renderer, ox + kRightX + 10, oy + 124, l3, kCyan, 236);
        } else if (!is_dest && slot->level > 0U) {
            std::snprintf(l3, sizeof(l3), "AHORRO/DÍA: %s", uline);
            draw_txt(renderer, ox + kRightX + 10, oy + 124, l3, kGood, 236);
        } else {
            draw_txt(renderer, ox + kRightX + 10, oy + 124, "MANT. ACTIVO: 0 (INACTIVO)", kMuted, 236);
        }

        const auto mr = ctx.pm->calculate_maintenance_savings(wp.nation_id, pid);
        const std::size_t mi = static_cast<std::size_t>(engine::economy::ResourceId::Money);
        char mprov[64];
        std::snprintf(mprov, sizeof(mprov), "PROV.: %lld$/d | AHORRO: %lld$/d",
                      static_cast<long long>(mr.active_upkeep[mi]),
                      static_cast<long long>(mr.saved_upkeep[mi]));
        draw_txt(renderer, ox + kRightX + 10, oy + 140, mprov, kMuted, 236);

        if (slot->type == province::BuildingType::Factory) {
            draw_txt(renderer, ox + kRightX + 10, oy + 162, "DESBLOQUEOS (DÍAS 1–30):", kBrass, 236);
            draw_txt(renderer, ox + kRightX + 10, oy + 176, "Nv1: Art./Sub. (Día 6)", kCream, 236);
            draw_txt(renderer, ox + kRightX + 10, oy + 190, "Nv2: Bli.(D5)/Cru.(D8)/Caz.(D10)", kCream, 236);
            draw_txt(renderer, ox + kRightX + 10, oy + 204, "Nv3: Aco.(D14)/Bom.(D16)/Fer.(D22)", kCream, 236);
            draw_txt(renderer, ox + kRightX + 10, oy + 218, "Nv4: Tanques pesados (Día 12)", kMuted, 236);
        } else if (slot->type == province::BuildingType::Fortress) {
            char f1[64], f2[64];
            std::snprintf(f1, sizeof(f1), "REDUCCIÓN DAÑO: -%d %%", ctx.pm->fortress_damage_reduction_pct(pid));
            std::snprintf(f2, sizeof(f2), "OCULTACIÓN GUARN.: %s",
                          ctx.pm->fortress_concealment_level(pid) >= 2 ? "ACTIVA (NV 2+)" : "INACTIVA (<NV 2)");
            draw_txt(renderer, ox + kRightX + 10, oy + 164, f1, kGood, 236);
            draw_txt(renderer, ox + kRightX + 10, oy + 180, f2, kBrass, 236);
        }

        // Resumen persistente de incidentes (daños, sabotajes, destrucciones)
        char inc1[64];
        std::snprintf(inc1, sizeof(inc1), "HIST: Daños:%u Sab:%u Dest:%u",
                      static_cast<unsigned>(slot->damage_events),
                      static_cast<unsigned>(slot->sabotage_events),
                      static_cast<unsigned>(slot->times_destroyed));
        draw_txt(renderer, ox + kRightX + 10, oy + 240, inc1,
                 (slot->damage_events > 0U || slot->sabotage_events > 0U || slot->times_destroyed > 0U) ? kWarn : kMuted, 236);
        if (slot->last_incident_reason[0] != '\0') {
            draw_txt(renderer, ox + kRightX + 10, oy + 256, slot->last_incident_reason, kCream, 236);
        }

        if (is_owned) {
            if (slot->is_busy()) {
                const std::int64_t rem_h = std::max<std::int64_t>(
                    0, (slot->build_complete_time - ctx.sim->current_time() + 3599) / 3600);
                char rem_s[48];
                std::snprintf(rem_s, sizeof(rem_s), "TIEMPO RESTANTE: %lld h (OBJ NV %u)",
                              static_cast<long long>(rem_h), static_cast<unsigned>(slot->target_level));
                draw_txt(renderer, ox + kRightX + 10, oy + 368, rem_s, kBrass, 236);
                lbtn({kRightX + 12, 396, kRightW - 24, 22}, "CANCELAR OBRA (REEMB 75%)", true, kCream, true);
            } else if (is_dest) {
                const auto bcost = ctx.pm->calculate_build_cost(slot->type, 1U);
                char bcb[72];
                format_cost_short(bcost, bcb, sizeof(bcb));
                draw_txt(renderer, ox + kRightX + 10, oy + 328, bcb,
                         ctx.econ->can_afford(player_nat, bcost) ? kGood : kWarn, 236);
                lbtn({kRightX + 12, 344, kRightW - 24, 22}, "RECONSTRUIR",
                     ctx.econ->can_afford(player_nat, bcost), kGood);
                lbtn({kRightX + 12, 444, kRightW - 24, 20}, "LIMPIAR ESCOMBROS", false, kWarn);
            } else {
                const char* toggle_lbl = is_suspended ? "REACTIVAR" : (is_disabled ? "ENCENDER" : "APAGAR");
                const Color toggle_col = (is_disabled || is_suspended) ? kGood : kBrass;
                lbtn({kRightX + 12, 288, 112, 20}, toggle_lbl, is_disabled || is_suspended, toggle_col);
                if (!is_disabled && !is_suspended) {
                    lbtn({kRightX + 132, 288, 112, 20}, "SUSPENDER", false, kCream);
                }
                if (slot->integrity_pct < 100) {
                    const auto rcost = ctx.pm->calculate_repair_cost(*slot);
                    char rcb[72];
                    format_compact_cost(rcost, rcb, sizeof(rcb));
                    draw_txt(renderer, ox + kRightX + 10, oy + 328, rcb, kWarn, 236);
                    lbtn({kRightX + 12, 344, kRightW - 24, 20}, "REPARAR ESTRUCTURA", true, kBrass);
                }
                if (slot->level < spec.max_level) {
                    const std::uint8_t nl = static_cast<std::uint8_t>(slot->level + 1U);
                    const auto ucost = ctx.pm->calculate_build_cost(slot->type, nl);
                    char ucb[72];
                    format_cost_short(ucost, ucb, sizeof(ucb));
                    draw_txt(renderer, ox + kRightX + 10, oy + 382, ucb,
                             ctx.econ->can_afford(player_nat, ucost) ? kGood : kWarn, 236);
                    char ulbl[36];
                    std::snprintf(ulbl, sizeof(ulbl), "MEJORAR A NIVEL %u", static_cast<unsigned>(nl));
                    lbtn({kRightX + 12, 398, kRightW - 24, 22}, ulbl,
                         ctx.econ->can_afford(player_nat, ucost), kCream);
                }
                lbtn({kRightX + 12, 444, kRightW - 24, 20}, "DEMOLER (RECUPERA 40%)", false, kWarn);
            }
        }
        if (ctx.tooltips != nullptr && mouse_lx >= kRightX && mouse_ly >= 26 && mouse_ly < 480) {
            if (in_rect(mouse_lx, mouse_ly, UiRect{kRightX + 10, 62, kRightW - 20, 88})) {
                TooltipCard tc;
                tc.reset(TooltipCardKind::Info, province::building_name_es(slot->type), province::building_state_es(slot->state));
                tc.add_wrap(spec.summary_es, TooltipTone::Muted);
                tc.add_pair("Mantenimiento:", uline, slot->is_active() ? TooltipTone::Cyan : TooltipTone::Good);
                if (slot->type == province::BuildingType::Fortress) tc.add_concept_link("Fortaleza", ConceptId::Fortress);
                else if (slot->type == province::BuildingType::Railroad) tc.add_concept_link("Ferrocarril", ConceptId::Railroad);
                else if (slot->type == province::BuildingType::Harbor) tc.add_concept_link("Puerto", ConceptId::Harbor);
                else if (slot->type == province::BuildingType::Factory) tc.add_concept_link("Cap. industrial", ConceptId::IndustrialCapacity);
                ctx.tooltips->set_hover(ox + mouse_lx, oy + mouse_ly, tc);
            }
        }
    }

    if (!ui.feedback_msg.empty() && ui.feedback_timer > 0.0) {
        const SDL_Rect fbar{ox + kCenterX + 8, oy + 462, kCenterW - 16, 20};
        set_c(renderer, Color{18, 22, 26, 235});
        SDL_RenderFillRect(renderer, &fbar);
        set_c(renderer, kBrass);
        SDL_RenderDrawRect(renderer, &fbar);
        draw_txt(renderer, ox + kCenterX + 14, oy + 468, ui.feedback_msg.c_str(), kBrass, kCenterW - 28);
    }
}

} // namespace engine::runtime
