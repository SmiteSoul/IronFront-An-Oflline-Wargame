#include "engine/runtime/newspaper_ui.hpp"

#include <SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "engine/platform/bitmap_font.hpp"
#include "engine/runtime/tooltip_system.hpp"

namespace engine::runtime {

namespace {

using engine::graphics::Color;
using engine::newspaper::AlertCategory;
using engine::newspaper::AlertSeverity;
using engine::newspaper::AlertTier;
using engine::newspaper::NewsArticle;
using engine::newspaper::NewspaperEdition;
using engine::newspaper::NewsTopic;
using engine::newspaper::NotificationPreset;

// Área útil entre barra superior (22) e inferior (512) dentro de 960x540.
constexpr int kTopY = 22;
constexpr int kScreenW = 960;
constexpr int kScreenH = 490; // 22..512

// Paleta prensa histórica de principios del siglo XX (papel crema, tinta sepia y carmesí).
constexpr Color kPaperBase     {233, 224, 200, 255};
constexpr Color kPaperAlt      {222, 211, 184, 255};
constexpr Color kPaperBright   {243, 237, 220, 255};
constexpr Color kPaperRowSel   {212, 196, 158, 255};
constexpr Color kInkDark       { 28,  22,  17, 255};
constexpr Color kInkSepia      { 78,  64,  48, 255};
constexpr Color kInkMuted      {118, 102,  82, 255};
constexpr Color kRuleDark      { 46,  36,  26, 255};
constexpr Color kRuleMid       {138, 120,  94, 255};
constexpr Color kCrimson       {142,  32,  26, 255};
constexpr Color kCrimsonBg     {228, 198, 190, 255};
constexpr Color kBrassInk      {122,  86,  18, 255};
constexpr Color kNavyInk       { 28,  54,  88, 255};
constexpr Color kForestInk     { 34,  78,  42, 255};
constexpr Color kPlumInk       { 84,  40,  86, 255};

constexpr Color kBtnIdle       {218, 206, 178, 255};
constexpr Color kBtnActive     { 46,  36,  26, 255};
constexpr Color kBtnActiveText {243, 237, 220, 255};

struct UiRect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

bool in_rect(int px, int py, UiRect r) noexcept {
    return px >= r.x && px < (r.x + r.w) && py >= r.y && py < (r.y + r.h);
}

void set_c(SDL_Renderer* r, Color c) noexcept {
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
}

void fill_rect(SDL_Renderer* r, int x, int y, int w, int h, Color c) noexcept {
    const SDL_Rect sr{x, y, w, h};
    set_c(r, c);
    SDL_RenderFillRect(r, &sr);
}

void draw_rect(SDL_Renderer* r, int x, int y, int w, int h, Color c) noexcept {
    const SDL_Rect sr{x, y, w, h};
    set_c(r, c);
    SDL_RenderDrawRect(r, &sr);
}

void draw_double_border(SDL_Renderer* r, int x, int y, int w, int h, Color outer, Color inner) noexcept {
    draw_rect(r, x, y, w, h, outer);
    draw_rect(r, x + 2, y + 2, w - 4, h - 4, inner);
}

void draw_txt(
    SDL_Renderer* r,
    int x,
    int y,
    const char* text,
    Color c,
    int scale = 1,
    int max_w = 0) noexcept {
    if (r == nullptr || text == nullptr || scale <= 0) return;
    set_c(r, c);
    const char* p = text;
    int cx = x;
    const int adv = 6 * scale;
    while (*p != '\0') {
        const std::uint32_t cp = engine::platform::next_utf8_codepoint(p);
        if (cp == '\n') break;
        if (max_w > 0 && (cx + 5 * scale - x) > max_w) break;

        std::uint32_t base_cp = cp;
        int diacritic = 0;
        switch (cp) {
            case 0x00C1U: case 0x00E1U: base_cp = 'A'; diacritic = 1; break;
            case 0x00C9U: case 0x00E9U: base_cp = 'E'; diacritic = 1; break;
            case 0x00CDU: case 0x00EDU: base_cp = 'I'; diacritic = 1; break;
            case 0x00D3U: case 0x00F3U: base_cp = 'O'; diacritic = 1; break;
            case 0x00DAU: case 0x00FAU: base_cp = 'U'; diacritic = 1; break;
            case 0x00D1U: case 0x00F1U: base_cp = 'N'; diacritic = 2; break;
            case 0x00DCU: case 0x00FCU: base_cp = 'U'; diacritic = 3; break;
            default: break;
        }
        const std::uint8_t* glyph = engine::platform::get_glyph_5x7_cp(base_cp);
        for (int row = 0; row < 7; ++row) {
            const std::uint8_t bits = glyph[row];
            for (int col = 0; col < 5; ++col) {
                if ((bits & (0x10U >> col)) != 0U) {
                    const SDL_Rect px{cx + col * scale, y + row * scale, scale, scale};
                    SDL_RenderFillRect(r, &px);
                }
            }
        }
        if (diacritic == 1) {
            const SDL_Rect d0{cx + 2 * scale, y - 2 * scale, scale, scale};
            const SDL_Rect d1{cx + 3 * scale, y - 3 * scale, scale, scale};
            SDL_RenderFillRect(r, &d0);
            SDL_RenderFillRect(r, &d1);
        } else if (diacritic == 2) {
            const SDL_Rect d0{cx + 1 * scale, y - 2 * scale, scale, scale};
            const SDL_Rect d1{cx + 2 * scale, y - 3 * scale, scale, scale};
            const SDL_Rect d2{cx + 3 * scale, y - 2 * scale, scale, scale};
            SDL_RenderFillRect(r, &d0);
            SDL_RenderFillRect(r, &d1);
            SDL_RenderFillRect(r, &d2);
        } else if (diacritic == 3) {
            const SDL_Rect d0{cx + 1 * scale, y - 2 * scale, scale, scale};
            const SDL_Rect d1{cx + 3 * scale, y - 2 * scale, scale, scale};
            SDL_RenderFillRect(r, &d0);
            SDL_RenderFillRect(r, &d1);
        }
        cx += adv;
    }
}

void draw_wrapped_text(
    SDL_Renderer* r,
    int x,
    int y,
    int max_w,
    int max_lines,
    int line_h,
    const char* text,
    Color c) noexcept {
    if (text == nullptr || max_w < 12 || max_lines <= 0) return;
    const int max_chars = std::max(1, max_w / 6);
    std::string s(text);
    std::size_t pos = 0U;
    int line = 0;

    while (pos < s.size() && line < max_lines) {
        while (pos < s.size() && s[pos] == ' ') ++pos;
        if (pos >= s.size()) break;

        std::size_t cur = pos;
        std::size_t last_space = std::string::npos;
        int glyphs = 0;
        while (cur < s.size() && glyphs < max_chars) {
            if (s[cur] == '\n') {
                last_space = cur;
                break;
            }
            if (s[cur] == ' ') last_space = cur;
            const unsigned char uc = static_cast<unsigned char>(s[cur]);
            if ((uc & 0xC0U) != 0x80U) ++glyphs;
            ++cur;
        }
        std::size_t end = cur;
        if (cur < s.size() && s[cur] != ' ' && s[cur] != '\n' && last_space != std::string::npos && last_space > pos) {
            end = last_space;
        }
        const std::string chunk = s.substr(pos, end - pos);
        draw_txt(r, x, y + line * line_h, chunk.c_str(), c, 1, max_w);
        pos = (end < s.size() && s[end] == '\n') ? (end + 1U) : end;
        ++line;
    }
}

void draw_btn(
    SDL_Renderer* r,
    UiRect rect,
    const char* label,
    bool active,
    Color fg = kInkDark,
    bool crimson_accent = false) noexcept {
    fill_rect(r, rect.x, rect.y, rect.w, rect.h,
              active ? (crimson_accent ? kCrimson : kBtnActive) : kBtnIdle);
    draw_rect(r, rect.x, rect.y, rect.w, rect.h,
              active ? kRuleDark : kRuleMid);
    const int tw = engine::platform::utf8_glyph_count(label) * 6 - 1;
    draw_txt(r,
             rect.x + std::max(2, (rect.w - tw) / 2),
             rect.y + std::max(2, (rect.h - 7) / 2),
             label,
             active ? kBtnActiveText : fg,
             1,
             rect.w - 4);
}

Color category_color(AlertCategory cat) noexcept {
    switch (cat) {
        case AlertCategory::Economy:      return kForestInk;
        case AlertCategory::Politics:     return kBrassInk;
        case AlertCategory::Diplomacy:    return kNavyInk;
        case AlertCategory::Military:     return kCrimson;
        case AlertCategory::Intelligence: return kPlumInk;
        default:                          return kInkSepia;
    }
}

Color severity_color(AlertSeverity sev) noexcept {
    switch (sev) {
        case AlertSeverity::Critical: return kCrimson;
        case AlertSeverity::Urgent:   return Color{154, 62, 18, 255};
        case AlertSeverity::Warning:  return kBrassInk;
        case AlertSeverity::Info:
        default:                      return kInkSepia;
    }
}

// Geometría de cabecera (mastil estilo prensa 1908)
constexpr int kMastY = kTopY;
constexpr int kMastH = 54;
constexpr int kNavY = kMastY + kMastH + 2; // 78
constexpr int kNavH = 22;
constexpr int kBodyY = kNavY + kNavH + 4; // 104

// Botones de navegación (fila y = 81)
constexpr UiRect kBtnEdPrev      { 10, kNavY + 3, 52, 16};
constexpr UiRect kBtnEdNext      { 66, kNavY + 3, 52, 16};
constexpr UiRect kBtnEdLatest    {122, kNavY + 3, 44, 16};

constexpr UiRect kBtnTabPaper    {520, kNavY + 3, 86, 16};
constexpr UiRect kBtnTabAlerts   {610, kNavY + 3, 108, 16};
constexpr UiRect kBtnTabArchive  {722, kNavY + 3, 74, 16};
constexpr UiRect kBtnClose       {884, kNavY + 3, 66, 16};

// Pestaña PERIÓDICO (2 columnas)
constexpr int kLeftColX = 10;
constexpr int kLeftColW = 588;
constexpr int kRightColX = 608;
constexpr int kRightColW = 342;

constexpr UiRect kBtnPaperPrev   {kLeftColX + kLeftColW - 60, kBodyY + 148, 26, 14};
constexpr UiRect kBtnPaperNext   {kLeftColX + kLeftColW - 30, kBodyY + 148, 26, 14};
constexpr UiRect kBtnFocusMap    {kRightColX + kRightColW - 94, kBodyY + 374, 86, 18};
constexpr int kSecondaryRows = 4;
constexpr int kSecondaryStartY = kBodyY + 168;
constexpr int kSecondaryRowH = 54;

// Pestaña ALERTAS
constexpr UiRect kBtnFiltAll     { 10, kBodyY + 4, 52, 16};
constexpr UiRect kBtnFiltEco     { 66, kBodyY + 4, 80, 16};
constexpr UiRect kBtnFiltPol     {150, kBodyY + 4, 80, 16};
constexpr UiRect kBtnFiltDip     {234, kBodyY + 4, 82, 16};
constexpr UiRect kBtnFiltMil     {320, kBodyY + 4, 80, 16};
constexpr UiRect kBtnFiltInt     {404, kBodyY + 4, 86, 16};
constexpr UiRect kBtnUnreadOnly  {496, kBodyY + 4, 84, 16};
constexpr UiRect kBtnMarkRead    {584, kBodyY + 4, 96, 16};
constexpr UiRect kBtnCustomize   {686, kBodyY + 4, 178, 16};
constexpr UiRect kBtnAlertPrev   {872, kBodyY + 4, 36, 16};
constexpr UiRect kBtnAlertNext   {912, kBodyY + 4, 36, 16};

// Subvista de personalización de notificaciones (dentro de Pestaña ALERTAS)
constexpr UiRect kBtnTierInfo    {112, kBodyY + 52, 122, 20};
constexpr UiRect kBtnTierImp     {238, kBodyY + 52, 108, 20};
constexpr UiRect kBtnTierCrit    {350, kBodyY + 52, 108, 20};
constexpr UiRect kBtnPreAll      {540, kBodyY + 52,  68, 20};
constexpr UiRect kBtnPreMil      {612, kBodyY + 52, 114, 20};
constexpr UiRect kBtnPreEco      {730, kBodyY + 52, 114, 20};
constexpr UiRect kBtnPreCrit     {848, kBodyY + 52,  94, 20};

constexpr UiRect kBtnChHeadlines { 18, kBodyY + 80, 250, 22};
constexpr UiRect kBtnChSound     {274, kBodyY + 80, 198, 22};
constexpr UiRect kBtnChPulse     {478, kBodyY + 80, 202, 22};
constexpr UiRect kBtnChCenter    {686, kBodyY + 80, 256, 22};

struct NotifCategoryCardDef {
    AlertCategory category;
    int x;
    int y;
    int w;
    int h;
    const char* title;
    std::size_t topic_count;
    NewsTopic topics[5];
};

constexpr NotifCategoryCardDef kNotifCards[5] = {
    {
        AlertCategory::Military, 10, kBodyY + 118, 464, 144,
        "EJÉRCITO Y GUERRA", 5U,
        {NewsTopic::Battle, NewsTopic::Conquest, NewsTopic::TerritorialLoss,
         NewsTopic::ArmyDestroyed, NewsTopic::BorderThreat}
    },
    {
        AlertCategory::Politics, 10, kBodyY + 268, 464, 122,
        "POLÍTICA E HISTORIA", 4U,
        {NewsTopic::CapitalFall, NewsTopic::Revolt, NewsTopic::HistoricalEvent,
         NewsTopic::RankingUpdate, NewsTopic::HistoricalEvent}
    },
    {
        AlertCategory::Diplomacy, 486, kBodyY + 118, 464, 98,
        "DIPLOMACIA Y TRATADOS", 3U,
        {NewsTopic::WarDeclaration, NewsTopic::Treaty, NewsTopic::DiplomaticMove,
         NewsTopic::WarDeclaration, NewsTopic::WarDeclaration}
    },
    {
        AlertCategory::Economy, 486, kBodyY + 222, 464, 98,
        "ECONOMÍA Y COMERCIO", 3U,
        {NewsTopic::EconomicCrisis, NewsTopic::MajorConstruction, NewsTopic::TradeDisruption,
         NewsTopic::EconomicCrisis, NewsTopic::EconomicCrisis}
    },
    {
        AlertCategory::Intelligence, 486, kBodyY + 326, 464, 64,
        "INTELIGENCIA Y ESPIONAJE", 1U,
        {NewsTopic::EspionageDiscovered, NewsTopic::EspionageDiscovered, NewsTopic::EspionageDiscovered,
         NewsTopic::EspionageDiscovered, NewsTopic::EspionageDiscovered}
    }
};

inline UiRect notif_card_toggle_rect(const NotifCategoryCardDef& card) noexcept {
    return UiRect{card.x + card.w - 118, card.y + 3, 112, 16};
}

inline UiRect notif_card_topic_rect(const NotifCategoryCardDef& card, std::size_t idx) noexcept {
    return UiRect{card.x + 8, card.y + 24 + static_cast<int>(idx) * 23, card.w - 16, 21};
}

constexpr int kAlertListX = 10;
constexpr int kAlertListW = 600;
constexpr int kAlertDetailX = 620;
constexpr int kAlertDetailW = 330;
constexpr int kAlertRows = 12;
constexpr int kAlertRowH = 29;
constexpr int kAlertStartY = kBodyY + 40;
constexpr UiRect kBtnAlertFocusMap {kAlertDetailX + kAlertDetailW - 94, kBodyY + 374, 86, 18};

// Pestaña ARCHIVO
constexpr UiRect kBtnArchPrev    {872, kBodyY + 4, 36, 16};
constexpr UiRect kBtnArchNext    {912, kBodyY + 4, 36, 16};
constexpr int kArchRows = 14;
constexpr int kArchRowH = 23;
constexpr int kArchStartY = kBodyY + 44;

const char* month_name_es(int m) noexcept {
    static constexpr const char* kMonths[12] = {
        "ENERO", "FEBRERO", "MARZO", "ABRIL", "MAYO", "JUNIO",
        "JULIO", "AGOSTO", "SEPTIEMBRE", "OCTUBRE", "NOVIEMBRE", "DICIEMBRE"
    };
    return (m >= 1 && m <= 12) ? kMonths[m - 1] : "MES";
}

const NewspaperEdition* resolve_active_edition(
    const NewspaperUiState& ui,
    const newspaper::NewspaperSystem& np) noexcept {
    if (ui.current_edition != 0U) {
        if (const auto* ed = np.find_edition(ui.current_edition)) return ed;
    }
    return np.latest_edition();
}

const NewsArticle* resolve_selected_article(
    const NewspaperUiState& ui,
    const newspaper::NewspaperSystem& np,
    const NewspaperEdition* active_ed) noexcept {
    if (ui.selected_article_id != 0U) {
        if (const auto* a = np.find_article(ui.selected_article_id)) return a;
    }
    if (active_ed != nullptr && active_ed->lead_article_id != 0U) {
        if (const auto* a = np.find_article(active_ed->lead_article_id)) return a;
    }
    const auto& all = np.all_articles();
    return all.empty() ? nullptr : &all.back();
}

} // namespace

void handle_newspaper_ui_click(
    NewspaperUiState& ui,
    NewspaperUiContext& ctx,
    int lx,
    int ly) noexcept {
    if (ctx.newspaper == nullptr) return;
    auto& np = *ctx.newspaper;

    if (in_rect(lx, ly, kBtnClose)) {
        if (ctx.close_requested != nullptr) *ctx.close_requested = true;
        return;
    }

    if (in_rect(lx, ly, kBtnTabPaper)) {
        ui.tab = NewspaperTab::Broadsheet;
        return;
    }
    if (in_rect(lx, ly, kBtnTabAlerts)) {
        ui.tab = NewspaperTab::Alerts;
        ui.alerts_page = 0;
        return;
    }
    if (in_rect(lx, ly, kBtnTabArchive)) {
        ui.tab = NewspaperTab::Archive;
        ui.archive_page = 0;
        return;
    }

    // Navegación entre ediciones anteriores
    const auto* active_ed = resolve_active_edition(ui, np);
    if (in_rect(lx, ly, kBtnEdLatest)) {
        ui.current_edition = 0U;
        ui.broadsheet_page = 0;
        ui.selected_article_id = 0U;
        return;
    }
    if (active_ed != nullptr && in_rect(lx, ly, kBtnEdPrev)) {
        const auto& eds = np.all_editions();
        for (std::size_t i = 0U; i < eds.size(); ++i) {
            if (eds[i].edition_number == active_ed->edition_number) {
                if (i > 0U) {
                    ui.current_edition = eds[i - 1U].edition_number;
                    ui.broadsheet_page = 0;
                    ui.selected_article_id = eds[i - 1U].lead_article_id;
                }
                break;
            }
        }
        return;
    }
    if (active_ed != nullptr && in_rect(lx, ly, kBtnEdNext)) {
        const auto& eds = np.all_editions();
        for (std::size_t i = 0U; i < eds.size(); ++i) {
            if (eds[i].edition_number == active_ed->edition_number) {
                if (i + 1U < eds.size()) {
                    ui.current_edition = eds[i + 1U].edition_number;
                    ui.broadsheet_page = 0;
                    ui.selected_article_id = eds[i + 1U].lead_article_id;
                }
                break;
            }
        }
        return;
    }

    if (ui.tab == NewspaperTab::Broadsheet) {
        if (active_ed == nullptr) return;
        const auto list = np.articles_in_edition(active_ed->edition_number);
        const int sec_total = (list.size() > 1U) ? static_cast<int>(list.size() - 1U) : 0;
        const int max_page = (sec_total > 0) ? ((sec_total - 1) / kSecondaryRows) : 0;

        if (in_rect(lx, ly, kBtnPaperPrev) && ui.broadsheet_page > 0) {
            --ui.broadsheet_page;
            return;
        }
        if (in_rect(lx, ly, kBtnPaperNext) && ui.broadsheet_page < max_page) {
            ++ui.broadsheet_page;
            return;
        }

        // Clic en titular principal
        if (!list.empty() && lx >= kLeftColX && lx < kLeftColX + kLeftColW &&
            ly >= kBodyY && ly < kBodyY + 144) {
            ui.selected_article_id = list[0]->article_id;
            np.mark_article_read(list[0]->article_id);
            return;
        }

        // Clic en noticias secundarias
        if (lx >= kLeftColX && lx < kLeftColX + kLeftColW &&
            ly >= kSecondaryStartY && ly < kSecondaryStartY + kSecondaryRows * kSecondaryRowH) {
            const int row = (ly - kSecondaryStartY) / kSecondaryRowH;
            const std::size_t idx = 1U + static_cast<std::size_t>(ui.broadsheet_page * kSecondaryRows + row);
            if (idx < list.size()) {
                ui.selected_article_id = list[idx]->article_id;
                np.mark_article_read(list[idx]->article_id);
            }
            return;
        }

        // Botón VER EN MAPA
        if (in_rect(lx, ly, kBtnFocusMap)) {
            const NewsArticle* sel = resolve_selected_article(ui, np, active_ed);
            if (sel != nullptr && sel->province_id != world::kNoProvince &&
                ctx.focus_province_out != nullptr) {
                *ctx.focus_province_out = sel->province_id;
                if (ctx.close_requested != nullptr) *ctx.close_requested = true;
            }
            return;
        }
        return;
    }

    if (ui.tab == NewspaperTab::Alerts) {
        if (in_rect(lx, ly, kBtnCustomize)) {
            ui.show_notif_filter_panel = !ui.show_notif_filter_panel;
            ui.alerts_page = 0;
            return;
        }
        if (in_rect(lx, ly, kBtnFiltAll)) { ui.filter_by_category = false; ui.show_notif_filter_panel = false; ui.alerts_page = 0; return; }
        if (in_rect(lx, ly, kBtnFiltEco)) { ui.filter_by_category = true; ui.alert_filter = AlertCategory::Economy; ui.show_notif_filter_panel = false; ui.alerts_page = 0; return; }
        if (in_rect(lx, ly, kBtnFiltPol)) { ui.filter_by_category = true; ui.alert_filter = AlertCategory::Politics; ui.show_notif_filter_panel = false; ui.alerts_page = 0; return; }
        if (in_rect(lx, ly, kBtnFiltDip)) { ui.filter_by_category = true; ui.alert_filter = AlertCategory::Diplomacy; ui.show_notif_filter_panel = false; ui.alerts_page = 0; return; }
        if (in_rect(lx, ly, kBtnFiltMil)) { ui.filter_by_category = true; ui.alert_filter = AlertCategory::Military; ui.show_notif_filter_panel = false; ui.alerts_page = 0; return; }
        if (in_rect(lx, ly, kBtnFiltInt)) { ui.filter_by_category = true; ui.alert_filter = AlertCategory::Intelligence; ui.show_notif_filter_panel = false; ui.alerts_page = 0; return; }
        if (in_rect(lx, ly, kBtnUnreadOnly)) { ui.unread_only = !ui.unread_only; ui.show_notif_filter_panel = false; ui.alerts_page = 0; return; }
        if (in_rect(lx, ly, kBtnMarkRead)) {
            np.mark_filtered_read(ui.filter_by_category, ui.alert_filter);
            return;
        }

        if (ui.show_notif_filter_panel) {
            auto& prefs = np.mutable_notification_preferences();
            auto mark_prefs_dirty = [&]() noexcept {
                if (ctx.prefs_changed_out != nullptr) *ctx.prefs_changed_out = true;
            };
            if (in_rect(lx, ly, kBtnTierInfo)) { prefs.min_tier = AlertTier::Informative; mark_prefs_dirty(); return; }
            if (in_rect(lx, ly, kBtnTierImp))  { prefs.min_tier = AlertTier::Important;   mark_prefs_dirty(); return; }
            if (in_rect(lx, ly, kBtnTierCrit)) { prefs.min_tier = AlertTier::Critical;    mark_prefs_dirty(); return; }

            if (in_rect(lx, ly, kBtnPreAll))  { prefs.apply_preset(NotificationPreset::All);               mark_prefs_dirty(); return; }
            if (in_rect(lx, ly, kBtnPreMil))  { prefs.apply_preset(NotificationPreset::MilitaryAndCrises); mark_prefs_dirty(); return; }
            if (in_rect(lx, ly, kBtnPreEco))  { prefs.apply_preset(NotificationPreset::EconomyAndTrade);   mark_prefs_dirty(); return; }
            if (in_rect(lx, ly, kBtnPreCrit)) { prefs.apply_preset(NotificationPreset::CriticalOnly);      mark_prefs_dirty(); return; }

            if (in_rect(lx, ly, kBtnChHeadlines)) { prefs.notify_world_headlines = !prefs.notify_world_headlines; mark_prefs_dirty(); return; }
            if (in_rect(lx, ly, kBtnChSound))     { prefs.play_sound = !prefs.play_sound;                         mark_prefs_dirty(); return; }
            if (in_rect(lx, ly, kBtnChPulse))     { prefs.show_province_pulse = !prefs.show_province_pulse;       mark_prefs_dirty(); return; }
            if (in_rect(lx, ly, kBtnChCenter))    { prefs.apply_filter_to_center = !prefs.apply_filter_to_center; mark_prefs_dirty(); return; }

            for (const auto& card : kNotifCards) {
                if (in_rect(lx, ly, notif_card_toggle_rect(card))) {
                    const bool all_on = prefs.is_category_all_enabled(card.category);
                    prefs.set_category_enabled(card.category, !all_on);
                    mark_prefs_dirty();
                    return;
                }
                for (std::size_t t = 0U; t < card.topic_count; ++t) {
                    if (in_rect(lx, ly, notif_card_topic_rect(card, t))) {
                        prefs.toggle_topic(card.topics[t]);
                        mark_prefs_dirty();
                        return;
                    }
                }
            }
            return;
        }

        const auto alerts = np.query_alerts_filtered(ui.filter_by_category, ui.alert_filter, ui.unread_only, true);
        const int max_page = alerts.empty() ? 0 : static_cast<int>((alerts.size() - 1U) / kAlertRows);
        if (in_rect(lx, ly, kBtnAlertPrev) && ui.alerts_page > 0) { --ui.alerts_page; return; }
        if (in_rect(lx, ly, kBtnAlertNext) && ui.alerts_page < max_page) { ++ui.alerts_page; return; }

        if (lx >= kAlertListX && lx < kAlertListX + kAlertListW &&
            ly >= kAlertStartY && ly < kAlertStartY + kAlertRows * kAlertRowH) {
            const int row = (ly - kAlertStartY) / kAlertRowH;
            const std::size_t idx = static_cast<std::size_t>(ui.alerts_page * kAlertRows + row);
            if (idx < alerts.size()) {
                ui.selected_article_id = alerts[idx]->article_id;
                np.mark_article_read(alerts[idx]->article_id);
            }
            return;
        }

        if (in_rect(lx, ly, kBtnAlertFocusMap)) {
            const NewsArticle* sel = resolve_selected_article(ui, np, active_ed);
            if (sel != nullptr && sel->province_id != world::kNoProvince &&
                ctx.focus_province_out != nullptr) {
                *ctx.focus_province_out = sel->province_id;
                if (ctx.close_requested != nullptr) *ctx.close_requested = true;
            }
            return;
        }
        return;
    }

    if (ui.tab == NewspaperTab::Archive) {
        const auto& eds = np.all_editions();
        const int max_page = eds.empty() ? 0 : static_cast<int>((eds.size() - 1U) / kArchRows);
        if (in_rect(lx, ly, kBtnArchPrev) && ui.archive_page > 0) { --ui.archive_page; return; }
        if (in_rect(lx, ly, kBtnArchNext) && ui.archive_page < max_page) { ++ui.archive_page; return; }

        if (lx >= 10 && lx < 950 && ly >= kArchStartY && ly < kArchStartY + kArchRows * kArchRowH) {
            const int row = (ly - kArchStartY) / kArchRowH;
            const int rev_idx = ui.archive_page * kArchRows + row;
            if (rev_idx >= 0 && static_cast<std::size_t>(rev_idx) < eds.size()) {
                const auto& ed = eds[eds.size() - 1U - static_cast<std::size_t>(rev_idx)];
                ui.current_edition = ed.edition_number;
                ui.selected_article_id = ed.lead_article_id;
                ui.broadsheet_page = 0;
                ui.tab = NewspaperTab::Broadsheet;
            }
            return;
        }
    }
}

void handle_newspaper_ui_wheel(NewspaperUiState& ui, int wheel_y) noexcept {
    if (wheel_y == 0) return;
    const int delta = (wheel_y > 0) ? -1 : 1;
    if (ui.tab == NewspaperTab::Broadsheet) {
        ui.broadsheet_page = std::max(0, ui.broadsheet_page + delta);
    } else if (ui.tab == NewspaperTab::Alerts) {
        ui.alerts_page = std::max(0, ui.alerts_page + delta);
    } else {
        ui.archive_page = std::max(0, ui.archive_page + delta);
    }
}

void render_newspaper_ui(
    SDL_Renderer* r,
    const NewspaperUiState& ui,
    const NewspaperUiContext& ctx,
    int ox,
    int oy,
    int mouse_lx,
    int mouse_ly) noexcept {
    if (r == nullptr || ctx.newspaper == nullptr) return;
    const auto& np = *ctx.newspaper;

    // Fondo general papel prensa envejecido
    fill_rect(r, ox, oy + kTopY, kScreenW, kScreenH, kPaperBase);

    // 1. Cabecera / Mastil estilo prensa europea de 1908
    fill_rect(r, ox + 6, oy + kMastY + 3, kScreenW - 12, kMastH - 5, kPaperBright);
    draw_double_border(r, ox + 6, oy + kMastY + 3, kScreenW - 12, kMastH - 5, kRuleDark, kRuleMid);

    const NewspaperEdition* active_ed = resolve_active_edition(ui, np);
    const char* mast_title = "EL DIARIO EUROPEO";
    const int mast_w = engine::platform::utf8_glyph_count(mast_title) * 12 - 2;
    draw_txt(r, ox + (kScreenW - mast_w) / 2, oy + kMastY + 12, mast_title, kInkDark, 2);

    // Línea inferior del mastil
    set_c(r, kRuleDark);
    SDL_RenderDrawLine(r, ox + 16, oy + kMastY + 32, ox + kScreenW - 16, oy + kMastY + 32);
    const char* motto = "CRÓNICA DIARIA DE POLÍTICA, GUERRA, DIPLOMACIA, ECONOMÍA E INTELIGENCIA";
    const int motto_w = engine::platform::utf8_glyph_count(motto) * 6 - 1;
    draw_txt(r, ox + (kScreenW - motto_w) / 2, oy + kMastY + 37, motto, kInkSepia, 1);

    // Datos de edición izquierda / derecha del mastil
    if (active_ed != nullptr) {
        char ed_buf[48];
        std::snprintf(ed_buf, sizeof(ed_buf), "EDICIÓN N.º %u", static_cast<unsigned int>(active_ed->edition_number));
        draw_txt(r, ox + 18, oy + kMastY + 10, ed_buf, kCrimson, 1);
        char dt_buf[48];
        std::snprintf(dt_buf, sizeof(dt_buf), "%d DE %s DE %04d",
                      active_ed->date.day, month_name_es(active_ed->date.month), active_ed->date.year);
        draw_txt(r, ox + 18, oy + kMastY + 21, dt_buf, kInkDark, 1);
    }
    draw_txt(r, ox + kScreenW - 160, oy + kMastY + 10, "PRECIO: 5 CÉNTIMOS", kInkSepia, 1);
    char sum_buf[48];
    std::snprintf(sum_buf, sizeof(sum_buf), "ARCHIVO: %zu/%zu NOT.",
                  np.article_count(), np.config().max_archived_articles);
    draw_txt(r, ox + kScreenW - 160, oy + kMastY + 21, sum_buf, kInkMuted, 1);

    // 2. Barra de navegación y pestañas
    fill_rect(r, ox + 6, oy + kNavY, kScreenW - 12, kNavH, kPaperAlt);
    draw_rect(r, ox + 6, oy + kNavY, kScreenW - 12, kNavH, kRuleDark);

    auto shift_r = [&](UiRect rc) { return UiRect{rc.x + ox, rc.y + oy, rc.w, rc.h}; };
    draw_btn(r, shift_r(kBtnEdPrev), "< ANT", false);
    draw_btn(r, shift_r(kBtnEdNext), "SIG >", false);
    draw_btn(r, shift_r(kBtnEdLatest), "HOY", ui.current_edition == 0U);

    if (active_ed != nullptr) {
        char nav_info[64];
        std::snprintf(nav_info, sizeof(nav_info), "N.º %u/%zu  |  %u despachos",
                      static_cast<unsigned int>(active_ed->edition_number),
                      np.edition_count(),
                      static_cast<unsigned int>(active_ed->total_articles_published));
        draw_txt(r, ox + 178, oy + kNavY + 7, nav_info, kInkSepia, 1, 330);
    }

    const std::size_t unread = np.filtered_unread_alert_count();
    char alerts_lbl[32];
    std::snprintf(alerts_lbl, sizeof(alerts_lbl), "ALERTAS (%zu)", unread);
    draw_btn(r, shift_r(kBtnTabPaper), "PERIÓDICO", ui.tab == NewspaperTab::Broadsheet);
    draw_btn(r, shift_r(kBtnTabAlerts), alerts_lbl, ui.tab == NewspaperTab::Alerts,
             unread > 0U ? kCrimson : kInkDark, unread > 0U && ui.tab == NewspaperTab::Alerts);
    draw_btn(r, shift_r(kBtnTabArchive), "ARCHIVO", ui.tab == NewspaperTab::Archive);
    draw_btn(r, shift_r(kBtnClose), "CERRAR", false, kCrimson);

    if (ctx.tooltips != nullptr && mouse_lx >= 0 && mouse_ly >= 0) {
        const int ax = ox + mouse_lx;
        const int ay = oy + mouse_ly;
        if (in_rect(mouse_lx, mouse_ly, kBtnEdPrev)) {
            ctx.tooltips->set_hover_simple(ax, ay, "EDICIÓN ANTERIOR", "Consulta el número previo del diario histórico.", nullptr, nullptr, nullptr, TooltipCardKind::Info);
        } else if (in_rect(mouse_lx, mouse_ly, kBtnEdNext)) {
            ctx.tooltips->set_hover_simple(ax, ay, "EDICIÓN SIGUIENTE", "Avanza al siguiente número registrado.", nullptr, nullptr, nullptr, TooltipCardKind::Info);
        } else if (in_rect(mouse_lx, mouse_ly, kBtnEdLatest)) {
            ctx.tooltips->set_hover_simple(ax, ay, "EDICIÓN ACTUAL", "Regresa inmediatamente a los despachos de hoy.", nullptr, nullptr, nullptr, TooltipCardKind::Info);
        } else if (in_rect(mouse_lx, mouse_ly, kBtnTabPaper)) {
            ctx.tooltips->set_hover_simple(ax, ay, "PERIÓDICO", "Primera plana y despachos verificados por el motor en esta jornada.", nullptr, nullptr, nullptr, TooltipCardKind::Info);
        } else if (in_rect(mouse_lx, mouse_ly, kBtnTabAlerts)) {
            ctx.tooltips->set_hover_simple(ax, ay, "CENTRO DE ALERTAS", "Filtra avisos críticos de economía, política, diplomacia, ejército e inteligencia.", nullptr, nullptr, nullptr, TooltipCardKind::Info);
        } else if (in_rect(mouse_lx, mouse_ly, kBtnTabArchive)) {
            ctx.tooltips->set_hover_simple(ax, ay, "ARCHIVO HISTÓRICO", "Índice de todas las ediciones anteriores conservadas.", nullptr, nullptr, nullptr, TooltipCardKind::Info);
        }
    }

    const NewsArticle* selected = resolve_selected_article(ui, np, active_ed);

    // 3. Contenido según pestaña
    if (ui.tab == NewspaperTab::Broadsheet) {
        const std::vector<const NewsArticle*> list =
            (active_ed != nullptr) ? np.articles_in_edition(active_ed->edition_number)
                                   : std::vector<const NewsArticle*>{};

        // --- Columna izquierda: Primera plana ---
        fill_rect(r, ox + kLeftColX, oy + kBodyY, kLeftColW, 142, kPaperBright);
        draw_double_border(r, ox + kLeftColX, oy + kBodyY, kLeftColW, 142, kRuleDark, kCrimson);

        if (list.empty()) {
            draw_txt(r, ox + kLeftColX + 18, oy + kBodyY + 34, "EDICIÓN TRANQUILA EN EUROPA", kInkDark, 2);
            draw_wrapped_text(
                r, ox + kLeftColX + 18, oy + kBodyY + 64, kLeftColW - 36, 4, 12,
                "No se han registrado declaraciones de guerra, batallas, tratados, crisis económicas, revueltas ni sucesos históricos verificados por el motor durante esta jornada. Avance el tiempo de simulación para recibir los despachos de la prensa.",
                kInkSepia);
        } else {
            const NewsArticle* lead = list[0];
            // Etiqueta de sección
            fill_rect(r, ox + kLeftColX + 10, oy + kBodyY + 9, 108, 13, category_color(lead->category));
            draw_txt(r, ox + kLeftColX + 15, oy + kBodyY + 12,
                     engine::newspaper::news_topic_es(lead->topic), kPaperBright, 1, 98);

            char meta_line[128];
            std::snprintf(meta_line, sizeof(meta_line), "%02d/%02d/%04d  |  %s  |  REF: %s",
                          lead->date.day, lead->date.month, lead->date.year,
                          engine::newspaper::alert_severity_es(lead->severity),
                          lead->event_ref.code);
            draw_txt(r, ox + kLeftColX + 126, oy + kBodyY + 12, meta_line, kInkMuted, 1, kLeftColW - 140);

            draw_wrapped_text(r, ox + kLeftColX + 12, oy + kBodyY + 29, kLeftColW - 24, 2, 13,
                              lead->headline, kInkDark);
            set_c(r, kRuleMid);
            SDL_RenderDrawLine(r, ox + kLeftColX + 12, oy + kBodyY + 56, ox + kLeftColX + kLeftColW - 12, oy + kBodyY + 56);

            draw_wrapped_text(r, ox + kLeftColX + 12, oy + kBodyY + 63, kLeftColW - 24, 4, 12,
                              lead->body, kInkSepia);

            char part_line[160];
            std::snprintf(part_line, sizeof(part_line), "Participantes: %s%s%s",
                          lead->participants_label,
                          lead->province_label[0] != '\0' ? "  |  Plaza: " : "",
                          lead->province_label);
            draw_txt(r, ox + kLeftColX + 12, oy + kBodyY + 122, part_line, kNavyInk, 1, kLeftColW - 24);
        }

        // --- Columna izquierda inferior: Otros despachos ---
        draw_txt(r, ox + kLeftColX + 2, oy + kBodyY + 152, "DESPACHOS DE LA JORNADA", kInkDark, 1);
        set_c(r, kRuleDark);
        SDL_RenderDrawLine(r, ox + kLeftColX, oy + kBodyY + 163, ox + kLeftColX + kLeftColW - 68, oy + kBodyY + 163);
        draw_btn(r, shift_r(kBtnPaperPrev), "<", false);
        draw_btn(r, shift_r(kBtnPaperNext), ">", false);

        const std::size_t sec_start = 1U + static_cast<std::size_t>(ui.broadsheet_page * kSecondaryRows);
        for (int row = 0; row < kSecondaryRows; ++row) {
            const int ry = oy + kSecondaryStartY + row * kSecondaryRowH;
            const std::size_t idx = sec_start + static_cast<std::size_t>(row);
            if (idx >= list.size()) {
                fill_rect(r, ox + kLeftColX, ry, kLeftColW, kSecondaryRowH - 4, kPaperAlt);
                draw_rect(r, ox + kLeftColX, ry, kLeftColW, kSecondaryRowH - 4, kRuleMid);
                if (row == 0 && list.size() <= 1U) {
                    draw_txt(r, ox + kLeftColX + 10, ry + 20, "Sin despachos secundarios adicionales en esta edición.", kInkMuted, 1);
                }
                continue;
            }
            const NewsArticle* a = list[idx];
            const bool is_sel = (selected != nullptr && selected->article_id == a->article_id);
            fill_rect(r, ox + kLeftColX, ry, kLeftColW, kSecondaryRowH - 4,
                      is_sel ? kPaperRowSel : kPaperBright);
            draw_rect(r, ox + kLeftColX, ry, kLeftColW, kSecondaryRowH - 4,
                      is_sel ? kRuleDark : kRuleMid);
            // Franja lateral por categoría
            fill_rect(r, ox + kLeftColX + 1, ry + 1, 5, kSecondaryRowH - 6, category_color(a->category));

            char tag[72];
            std::snprintf(tag, sizeof(tag), "%s · %s%s",
                          engine::newspaper::news_topic_es(a->topic),
                          engine::newspaper::alert_category_short_es(a->category),
                          a->read ? "" : "  [NUEVA]");
            draw_txt(r, ox + kLeftColX + 12, ry + 5, tag,
                     a->read ? kInkMuted : kCrimson, 1, kLeftColW - 20);
            draw_txt(r, ox + kLeftColX + 12, ry + 17, a->headline, kInkDark, 1, kLeftColW - 20);
            draw_wrapped_text(r, ox + kLeftColX + 12, ry + 29, kLeftColW - 20, 2, 10, a->body, kInkSepia);
        }

        // --- Columna derecha: Clasificación + Detalle seleccionado ---
        fill_rect(r, ox + kRightColX, oy + kBodyY, kRightColW, 134, kPaperBright);
        draw_rect(r, ox + kRightColX, oy + kBodyY, kRightColW, 134, kRuleDark);
        fill_rect(r, ox + kRightColX, oy + kBodyY, kRightColW, 16, kRuleDark);
        draw_txt(r, ox + kRightColX + 8, oy + kBodyY + 5, "CLASIFICACIÓN DE POTENCIAS", kPaperBright, 1);

        if (ctx.victory != nullptr && !ctx.victory->national_ranking().empty()) {
            const auto& nr = ctx.victory->national_ranking();
            draw_txt(r, ox + kRightColX + 8, oy + kBodyY + 22, "POS  NACIÓN                PV    POD", kInkMuted, 1);
            set_c(r, kRuleMid);
            SDL_RenderDrawLine(r, ox + kRightColX + 6, oy + kBodyY + 32, ox + kRightColX + kRightColW - 6, oy + kBodyY + 32);
            const std::size_t show = std::min<std::size_t>(nr.size(), 5U);
            for (std::size_t i = 0U; i < show; ++i) {
                const auto& e = nr[i];
                const char* nname = (ctx.world != nullptr && e.nation_id < ctx.world->nations.size())
                    ? ctx.world->nations[e.nation_id].name.c_str()
                    : "Nación";
                char row_txt[96];
                std::snprintf(row_txt, sizeof(row_txt), "#%-2d %-18.18s %4d  %4d",
                              static_cast<int>(e.rank), nname,
                              static_cast<int>(e.victory_points),
                              static_cast<int>(e.power_index));
                draw_txt(r, ox + kRightColX + 8, oy + kBodyY + 38 + static_cast<int>(i) * 16,
                         row_txt, (i == 0U) ? kCrimson : kInkDark, 1, kRightColW - 16);
            }
        } else {
            draw_txt(r, ox + kRightColX + 10, oy + kBodyY + 46, "Clasificación pendiente de ciclo.", kInkMuted, 1);
        }

        // Resumen rápido por categoría de alertas
        fill_rect(r, ox + kRightColX, oy + kBodyY + 142, kRightColW, 66, kPaperAlt);
        draw_rect(r, ox + kRightColX, oy + kBodyY + 142, kRightColW, 66, kRuleDark);
        draw_txt(r, ox + kRightColX + 8, oy + kBodyY + 148, "ALERTAS SIN LEER POR SECCIÓN", kInkDark, 1);
        set_c(r, kRuleMid);
        SDL_RenderDrawLine(r, ox + kRightColX + 6, oy + kBodyY + 158, ox + kRightColX + kRightColW - 6, oy + kBodyY + 158);
        static constexpr AlertCategory kCats[5] = {
            AlertCategory::Economy, AlertCategory::Politics, AlertCategory::Diplomacy,
            AlertCategory::Military, AlertCategory::Intelligence
        };
        for (int ci = 0; ci < 5; ++ci) {
            const int cx = ox + kRightColX + 8 + (ci % 3) * 110;
            const int cy = oy + kBodyY + 165 + (ci / 3) * 18;
            char cb[32];
            std::snprintf(cb, sizeof(cb), "%s: %zu",
                          engine::newspaper::alert_category_short_es(kCats[ci]),
                          np.filtered_unread_count_for_category(kCats[ci]));
            draw_txt(r, cx, cy, cb, category_color(kCats[ci]), 1);
        }

        // Ficha de detalle del artículo seleccionado
        fill_rect(r, ox + kRightColX, oy + kBodyY + 216, kRightColW, 184, kPaperBright);
        draw_double_border(r, ox + kRightColX, oy + kBodyY + 216, kRightColW, 184, kRuleDark, kRuleMid);
        draw_txt(r, ox + kRightColX + 10, oy + kBodyY + 225, "FICHA DEL DESPACHO", kInkDark, 1);
        set_c(r, kRuleMid);
        SDL_RenderDrawLine(r, ox + kRightColX + 8, oy + kBodyY + 236, ox + kRightColX + kRightColW - 8, oy + kBodyY + 236);
        if (selected != nullptr) {
            draw_wrapped_text(r, ox + kRightColX + 10, oy + kBodyY + 242, kRightColW - 20, 2, 11, selected->headline, kCrimson);
            draw_wrapped_text(r, ox + kRightColX + 10, oy + kBodyY + 268, kRightColW - 20, 6, 11, selected->body, kInkSepia);
            char ref_b[80];
            std::snprintf(ref_b, sizeof(ref_b), "Edición N.º %u  |  %02d/%02d/%04d",
                          static_cast<unsigned int>(selected->edition_number),
                          selected->date.day, selected->date.month, selected->date.year);
            draw_txt(r, ox + kRightColX + 10, oy + kBodyY + 344, ref_b, kInkMuted, 1, kRightColW - 20);
            char p_b[96];
            std::snprintf(p_b, sizeof(p_b), "Naciones: %s", selected->participants_label);
            draw_txt(r, ox + kRightColX + 10, oy + kBodyY + 357, p_b, kNavyInk, 1, kRightColW - 20);
            if (selected->province_id != world::kNoProvince) {
                draw_txt(r, ox + kRightColX + 10, oy + kBodyY + 379, selected->province_label, kInkDark, 1, kRightColW - 110);
                draw_btn(r, shift_r(kBtnFocusMap), "VER EN MAPA", false, kNavyInk);
            }
        } else {
            draw_txt(r, ox + kRightColX + 10, oy + kBodyY + 260, "Seleccione un despacho para ver detalles.", kInkMuted, 1);
        }
    } else if (ui.tab == NewspaperTab::Alerts) {
        // --- Filtros del Centro de Alertas ---
        const auto& nprefs = np.notification_preferences();
        draw_btn(r, shift_r(kBtnFiltAll), "TODAS", !ui.show_notif_filter_panel && !ui.filter_by_category);
        auto cat_lbl = [&](AlertCategory c, const char* name, char* out, std::size_t sz) {
            std::snprintf(out, sz, "%s(%zu)", name, np.filtered_unread_count_for_category(c));
        };
        char b_eco[24], b_pol[24], b_dip[24], b_mil[24], b_int[24];
        cat_lbl(AlertCategory::Economy, "ECON", b_eco, sizeof(b_eco));
        cat_lbl(AlertCategory::Politics, "POL", b_pol, sizeof(b_pol));
        cat_lbl(AlertCategory::Diplomacy, "DIP", b_dip, sizeof(b_dip));
        cat_lbl(AlertCategory::Military, "EJÉR", b_mil, sizeof(b_mil));
        cat_lbl(AlertCategory::Intelligence, "INTEL", b_int, sizeof(b_int));

        draw_btn(r, shift_r(kBtnFiltEco), b_eco, !ui.show_notif_filter_panel && ui.filter_by_category && ui.alert_filter == AlertCategory::Economy, kForestInk);
        draw_btn(r, shift_r(kBtnFiltPol), b_pol, !ui.show_notif_filter_panel && ui.filter_by_category && ui.alert_filter == AlertCategory::Politics, kBrassInk);
        draw_btn(r, shift_r(kBtnFiltDip), b_dip, !ui.show_notif_filter_panel && ui.filter_by_category && ui.alert_filter == AlertCategory::Diplomacy, kNavyInk);
        draw_btn(r, shift_r(kBtnFiltMil), b_mil, !ui.show_notif_filter_panel && ui.filter_by_category && ui.alert_filter == AlertCategory::Military, kCrimson);
        draw_btn(r, shift_r(kBtnFiltInt), b_int, !ui.show_notif_filter_panel && ui.filter_by_category && ui.alert_filter == AlertCategory::Intelligence, kPlumInk);
        draw_btn(r, shift_r(kBtnUnreadOnly), ui.unread_only ? "NO LEÍDAS" : "VER TODAS", !ui.show_notif_filter_panel && ui.unread_only);
        draw_btn(r, shift_r(kBtnMarkRead), "MARCAR LEÍDAS", false, kForestInk);

        char cust_lbl[40];
        if (ui.show_notif_filter_panel) {
            std::snprintf(cust_lbl, sizeof(cust_lbl), "VOLVER A ALERTAS (%zu/16)", nprefs.enabled_topic_count());
        } else {
            std::snprintf(cust_lbl, sizeof(cust_lbl), "PERSONALIZAR (%zu/16)", nprefs.enabled_topic_count());
        }
        draw_btn(r, shift_r(kBtnCustomize), cust_lbl, ui.show_notif_filter_panel,
                 nprefs.is_default_all() ? kNavyInk : kCrimson, ui.show_notif_filter_panel);

        draw_btn(r, shift_r(kBtnAlertPrev), "<", false);
        draw_btn(r, shift_r(kBtnAlertNext), ">", false);

        if (ctx.tooltips != nullptr && mouse_lx >= 0 && mouse_ly >= 0) {
            const int ax = ox + mouse_lx;
            const int ay = oy + mouse_ly;
            if (in_rect(mouse_lx, mouse_ly, kBtnCustomize)) {
                ctx.tooltips->set_hover_simple(ax, ay, "PERSONALIZAR NOTIFICACIONES",
                    "Elija exactamente qué tipos de informes, nivel mínimo, sonido y avisos emergentes desea recibir.",
                    nullptr, nullptr, nullptr, TooltipCardKind::Action);
            } else if (in_rect(mouse_lx, mouse_ly, kBtnUnreadOnly)) {
                ctx.tooltips->set_hover_simple(ax, ay, "FILTRO: NO LEÍDAS", "Alterna entre mostrar solo alertas pendientes o todo el historial.", nullptr, nullptr, nullptr, TooltipCardKind::Info);
            } else if (in_rect(mouse_lx, mouse_ly, kBtnMarkRead)) {
                ctx.tooltips->set_hover_simple(ax, ay, "MARCAR LEÍDAS", "Marca como leídas las alertas visibles de la selección actual.", nullptr, nullptr, nullptr, TooltipCardKind::Action);
            } else if (in_rect(mouse_lx, mouse_ly, kBtnFiltEco)) {
                ctx.tooltips->set_hover_simple(ax, ay, "ALERTAS ECONÓMICAS", "Avisos de escasez, quiebra, racionamiento y obras.", nullptr, nullptr, nullptr, TooltipCardKind::Info);
            } else if (in_rect(mouse_lx, mouse_ly, kBtnFiltMil)) {
                ctx.tooltips->set_hover_simple(ax, ay, "ALERTAS MILITARES", "Avisos de batallas, movilizaciones y capturas.", nullptr, nullptr, nullptr, TooltipCardKind::Info);
            } else if (in_rect(mouse_lx, mouse_ly, kBtnFiltInt)) {
                ctx.tooltips->set_hover_simple(ax, ay, "ALERTAS DE INTELIGENCIA", "Informes de espionaje, sabotajes y cables interceptados.", nullptr, nullptr, nullptr, TooltipCardKind::Info);
            }
        }

        if (ui.show_notif_filter_panel) {
            // Cabecera de personalización
            fill_rect(r, ox + 10, oy + kBodyY + 25, 940, 18, kRuleDark);
            draw_txt(r, ox + 18, oy + kBodyY + 30,
                     "PERSONALIZACIÓN DE NOTIFICACIONES E INFORMES — ELIJA DE QUÉ DESEA RECIBIR AVISOS",
                     kPaperBright, 1, 680);
            char stat_top[64];
            std::snprintf(stat_top, sizeof(stat_top), "ACTIVOS: %zu/16  |  MÍN: %s",
                          nprefs.enabled_topic_count(),
                          engine::newspaper::alert_tier_es(nprefs.min_tier));
            draw_txt(r, ox + 716, oy + kBodyY + 30, stat_top, kPaperRowSel, 1, 224);

            // Panel superior de nivel mínimo, perfiles y canales
            fill_rect(r, ox + 10, oy + kBodyY + 46, 940, 66, kPaperBright);
            draw_rect(r, ox + 10, oy + kBodyY + 46, 940, 66, kRuleDark);

            draw_txt(r, ox + 18, oy + kBodyY + 58, "NIVEL MÍNIMO:", kInkDark, 1);
            draw_btn(r, shift_r(kBtnTierInfo), "INFORMATIVA+", nprefs.min_tier == AlertTier::Informative, kInkDark);
            draw_btn(r, shift_r(kBtnTierImp),  "IMPORTANTES+", nprefs.min_tier == AlertTier::Important,   kBrassInk);
            draw_btn(r, shift_r(kBtnTierCrit), "SOLO CRÍTICAS", nprefs.min_tier == AlertTier::Critical,   kCrimson, true);

            draw_txt(r, ox + 476, oy + kBodyY + 58, "PERFILES:", kInkDark, 1);
            const bool pre_all = nprefs.is_default_all();
            draw_btn(r, shift_r(kBtnPreAll),  "TODO",          pre_all, kForestInk);
            draw_btn(r, shift_r(kBtnPreMil),  "GUERRA/CRISIS", false, kCrimson);
            draw_btn(r, shift_r(kBtnPreEco),  "ECON./COMERC.", false, kForestInk);
            draw_btn(r, shift_r(kBtnPreCrit), "CRÍTICAS",      false, kNavyInk);

            auto draw_channel_toggle = [&](UiRect rc, const char* txt, bool enabled) {
                const bool hov = in_rect(mouse_lx, mouse_ly, rc);
                const UiRect sr = shift_r(rc);
                fill_rect(r, sr.x, sr.y, sr.w, sr.h,
                          enabled ? kPaperRowSel : (hov ? kBtnIdle : kPaperAlt));
                draw_rect(r, sr.x, sr.y, sr.w, sr.h, enabled ? kRuleDark : kRuleMid);
                fill_rect(r, sr.x + 6, sr.y + 5, 12, 12, enabled ? kForestInk : kPaperBright);
                draw_rect(r, sr.x + 6, sr.y + 5, 12, 12, kRuleDark);
                if (enabled) draw_txt(r, sr.x + 9, sr.y + 8, "X", kPaperBright, 1);
                draw_txt(r, sr.x + 24, sr.y + 7, txt, enabled ? kInkDark : kInkMuted, 1, sr.w - 28);
            };
            draw_channel_toggle(kBtnChHeadlines, "Titulares de prensa mundial",    nprefs.notify_world_headlines);
            draw_channel_toggle(kBtnChSound,     "Aviso sonoro de alertas",        nprefs.play_sound);
            draw_channel_toggle(kBtnChPulse,     "Pulso visual en mapa",           nprefs.show_province_pulse);
            draw_channel_toggle(kBtnChCenter,    "Filtrar también lista y campana", nprefs.apply_filter_to_center);

            // 5 tarjetas por categoría y 16 tipos específicos de informe
            for (const auto& card : kNotifCards) {
                fill_rect(r, ox + card.x, oy + card.y, card.w, card.h, kPaperBright);
                draw_rect(r, ox + card.x, oy + card.y, card.w, card.h, kRuleDark);
                fill_rect(r, ox + card.x, oy + card.y, card.w, 21, category_color(card.category));
                draw_txt(r, ox + card.x + 10, oy + card.y + 7, card.title, kPaperBright, 1, card.w - 136);

                const bool all_on = nprefs.is_category_all_enabled(card.category);
                const UiRect tg_btn = shift_r(notif_card_toggle_rect(card));
                draw_btn(r, tg_btn, all_on ? "DESACTIVAR" : "ACTIVAR TODAS", false,
                         all_on ? kCrimson : kForestInk);

                for (std::size_t t = 0U; t < card.topic_count; ++t) {
                    const NewsTopic topic = card.topics[t];
                    const UiRect tr_local = notif_card_topic_rect(card, t);
                    const UiRect tr = shift_r(tr_local);
                    const bool enabled = nprefs.is_topic_enabled(topic);
                    const bool hov = in_rect(mouse_lx, mouse_ly, tr_local);

                    fill_rect(r, tr.x, tr.y, tr.w, tr.h,
                              enabled ? (hov ? kPaperRowSel : kPaperAlt) : (hov ? kBtnIdle : kPaperBase));
                    draw_rect(r, tr.x, tr.y, tr.w, tr.h, enabled ? kRuleMid : kPaperAlt);
                    fill_rect(r, tr.x + 1, tr.y + 1, 4, tr.h - 2,
                              enabled ? category_color(card.category) : kInkMuted);

                    // Casilla [X]
                    fill_rect(r, tr.x + 10, tr.y + 4, 13, 13, enabled ? kForestInk : kPaperBright);
                    draw_rect(r, tr.x + 10, tr.y + 4, 13, 13, kRuleDark);
                    if (enabled) {
                        draw_txt(r, tr.x + 14, tr.y + 7, "X", kPaperBright, 1);
                    }

                    draw_txt(r, tr.x + 30, tr.y + 7,
                             engine::newspaper::news_topic_report_label_es(topic),
                             enabled ? kInkDark : kInkMuted, 1, tr.w - 132);
                    draw_txt(r, tr.x + tr.w - 98, tr.y + 7,
                             engine::newspaper::news_topic_es(topic),
                             enabled ? category_color(card.category) : kInkMuted, 1, 92);
                }
            }

            if (ctx.tooltips != nullptr && mouse_lx >= 0 && mouse_ly >= 0) {
                const int ax = ox + mouse_lx;
                const int ay = oy + mouse_ly;
                if (in_rect(mouse_lx, mouse_ly, kBtnChHeadlines)) {
                    ctx.tooltips->set_hover_simple(ax, ay, "TITULARES MUNDIALES",
                        "Muestra avisos emergentes cuando estalla un acontecimiento internacional de gran calado en El Diario Europeo.",
                        nullptr, nullptr, nullptr, TooltipCardKind::Info);
                } else if (in_rect(mouse_lx, mouse_ly, kBtnChCenter)) {
                    ctx.tooltips->set_hover_simple(ax, ay, "FILTRO EN LISTA Y CAMPANA",
                        "Si está activo, el contador de la campana y la lista de alertas ocultan los temas desactivados sin borrar el archivo.",
                        nullptr, nullptr, nullptr, TooltipCardKind::Info);
                } else if (in_rect(mouse_lx, mouse_ly, kBtnTierCrit)) {
                    ctx.tooltips->set_hover_simple(ax, ay, "UMBRAL: SOLO CRÍTICAS",
                        "Silencia avisos informativos e importantes; solo notifica guerras, pérdidas territoriales, crisis graves y emergencias.",
                        nullptr, nullptr, nullptr, TooltipCardKind::Info);
                }
            }
            return;
        }

        const auto alerts = np.query_alerts_filtered(ui.filter_by_category, ui.alert_filter, ui.unread_only, true);
        fill_rect(r, ox + kAlertListX, oy + kBodyY + 25, kAlertListW, 14, kRuleDark);
        draw_txt(r, ox + kAlertListX + 6, oy + kBodyY + 29, "EST   SEC    FECHA       TITULAR                                      REF", kPaperBright, 1);

        const std::size_t start_i = static_cast<std::size_t>(ui.alerts_page * kAlertRows);
        for (int row = 0; row < kAlertRows; ++row) {
            const int ry = oy + kAlertStartY + row * kAlertRowH;
            const std::size_t idx = start_i + static_cast<std::size_t>(row);
            if (idx >= alerts.size()) {
                fill_rect(r, ox + kAlertListX, ry, kAlertListW, kAlertRowH - 2, (row % 2 == 0) ? kPaperBright : kPaperAlt);
                if (row == 0 && alerts.empty()) {
                    draw_txt(r, ox + kAlertListX + 14, ry + 10, "No hay alertas que coincidan con el filtro seleccionado.", kInkMuted, 1);
                }
                continue;
            }
            const NewsArticle* a = alerts[idx];
            const bool is_sel = (selected != nullptr && selected->article_id == a->article_id);
            fill_rect(r, ox + kAlertListX, ry, kAlertListW, kAlertRowH - 2,
                      is_sel ? kPaperRowSel : ((row % 2 == 0) ? kPaperBright : kPaperAlt));
            draw_rect(r, ox + kAlertListX, ry, kAlertListW, kAlertRowH - 2,
                      is_sel ? kRuleDark : kRuleMid);
            fill_rect(r, ox + kAlertListX + 1, ry + 1, 4, kAlertRowH - 4, category_color(a->category));

            char st_s[16];
            std::snprintf(st_s, sizeof(st_s), "%s", a->read ? "LEÍD" : "NUEV");
            draw_txt(r, ox + kAlertListX + 9, ry + 6, st_s, a->read ? kInkMuted : kCrimson, 1);
            draw_txt(r, ox + kAlertListX + 42, ry + 6, engine::newspaper::alert_category_short_es(a->category),
                     category_color(a->category), 1);
            char dt_s[16];
            std::snprintf(dt_s, sizeof(dt_s), "%02d/%02d/%02d", a->date.day, a->date.month, a->date.year % 100);
            draw_txt(r, ox + kAlertListX + 82, ry + 6, dt_s, kInkSepia, 1);
            draw_txt(r, ox + kAlertListX + 138, ry + 6, a->display_alert_headline(), kInkDark, 1, 376);
            if (a->group_count > 1U) {
                char gb[16];
                std::snprintf(gb, sizeof(gb), "x%u", static_cast<unsigned int>(a->group_count));
                draw_txt(r, ox + kAlertListX + 528, ry + 6, gb, kCrimson, 1, 64);
            } else {
                draw_txt(r, ox + kAlertListX + 520, ry + 6,
                         engine::newspaper::alert_tier_short_es(a->tier),
                         severity_color(a->severity), 1, 74);
            }

            char sub_s[136];
            std::snprintf(sub_s, sizeof(sub_s), "%s | %s",
                          engine::newspaper::alert_tier_es(a->tier),
                          a->participants_label);
            draw_txt(r, ox + kAlertListX + 138, ry + 17, sub_s, severity_color(a->severity), 1, 450);
        }

        // Panel derecho de detalle de alerta
        fill_rect(r, ox + kAlertDetailX, oy + kBodyY + 25, kAlertDetailW, 375, kPaperBright);
        draw_double_border(r, ox + kAlertDetailX, oy + kBodyY + 25, kAlertDetailW, 375, kRuleDark, kRuleMid);
        draw_txt(r, ox + kAlertDetailX + 10, oy + kBodyY + 36, "DETALLE DE ALERTA", kInkDark, 1);
        set_c(r, kRuleMid);
        SDL_RenderDrawLine(r, ox + kAlertDetailX + 8, oy + kBodyY + 48, ox + kAlertDetailX + kAlertDetailW - 8, oy + kBodyY + 48);
        if (selected != nullptr) {
            fill_rect(r, ox + kAlertDetailX + 10, oy + kBodyY + 56, kAlertDetailW - 20, 18,
                      selected->severity == AlertSeverity::Critical ? kCrimsonBg : kPaperAlt);
            char badge[88];
            std::snprintf(badge, sizeof(badge), "%s · %s · %s",
                          engine::newspaper::alert_category_es(selected->category),
                          engine::newspaper::news_topic_es(selected->topic),
                          engine::newspaper::alert_tier_es(selected->tier));
            draw_txt(r, ox + kAlertDetailX + 14, oy + kBodyY + 62, badge,
                     severity_color(selected->severity), 1, kAlertDetailW - 28);

            draw_wrapped_text(r, ox + kAlertDetailX + 10, oy + kBodyY + 84, kAlertDetailW - 20, 3, 12,
                              selected->display_alert_headline(), kInkDark);
            set_c(r, kRuleMid);
            SDL_RenderDrawLine(r, ox + kAlertDetailX + 10, oy + kBodyY + 124, ox + kAlertDetailX + kAlertDetailW - 10, oy + kBodyY + 124);
            draw_wrapped_text(r, ox + kAlertDetailX + 10, oy + kBodyY + 132, kAlertDetailW - 20, 10, 12,
                              selected->display_alert_body(), kInkSepia);

            char dt2[64];
            std::snprintf(dt2, sizeof(dt2), "Fecha: %02d/%02d/%04d %02d:%02d",
                          selected->date.day, selected->date.month, selected->date.year,
                          selected->date.hour, selected->date.minute);
            draw_txt(r, ox + kAlertDetailX + 10, oy + kBodyY + 294, dt2, kInkDark, 1);
            char part2[112];
            std::snprintf(part2, sizeof(part2), "Naciones: %s", selected->participants_label);
            draw_wrapped_text(r, ox + kAlertDetailX + 10, oy + kBodyY + 308, kAlertDetailW - 20, 2, 11, part2, kNavyInk);
            if (selected->alert_action_hint[0] != '\0') {
                char hint2[128];
                std::snprintf(hint2, sizeof(hint2), "Acción: %s", selected->alert_action_hint);
                draw_txt(r, ox + kAlertDetailX + 10, oy + kBodyY + 334, hint2, kForestInk, 1, kAlertDetailW - 20);
            } else if (selected->group_count > 1U) {
                char grp2[64];
                std::snprintf(grp2, sizeof(grp2), "Eventos agrupados: %u", static_cast<unsigned int>(selected->group_count));
                draw_txt(r, ox + kAlertDetailX + 10, oy + kBodyY + 334, grp2, kCrimson, 1, kAlertDetailW - 20);
            }
            if (selected->province_id != world::kNoProvince) {
                char pl[64];
                std::snprintf(pl, sizeof(pl), "Plaza: %s", selected->province_label);
                draw_txt(r, ox + kAlertDetailX + 10, oy + kBodyY + 379, pl, kInkDark, 1, kAlertDetailW - 110);
                draw_btn(r, shift_r(kBtnAlertFocusMap), "VER EN MAPA", false, kNavyInk);
            }
        }
    } else {
        // --- Pestaña ARCHIVO: Ediciones anteriores ---
        draw_txt(r, ox + 12, oy + kBodyY + 8, "ARCHIVO HISTÓRICO DE EDICIONES (HAGA CLIC PARA LEER UN NÚMERO ANTERIOR)", kInkDark, 1);
        draw_btn(r, shift_r(kBtnArchPrev), "<", false);
        draw_btn(r, shift_r(kBtnArchNext), ">", false);

        fill_rect(r, ox + 10, oy + kBodyY + 26, 940, 16, kRuleDark);
        draw_txt(r, ox + 18, oy + kBodyY + 31, "EDICIÓN   FECHA        NOT.   TITULAR DE PRIMERA PLANA", kPaperBright, 1);

        const auto& eds = np.all_editions();
        const int start_rev = ui.archive_page * kArchRows;
        for (int row = 0; row < kArchRows; ++row) {
            const int ry = oy + kArchStartY + row * kArchRowH;
            const int rev_idx = start_rev + row;
            if (rev_idx < 0 || static_cast<std::size_t>(rev_idx) >= eds.size()) {
                fill_rect(r, ox + 10, ry, 940, kArchRowH - 2, (row % 2 == 0) ? kPaperBright : kPaperAlt);
                continue;
            }
            const auto& ed = eds[eds.size() - 1U - static_cast<std::size_t>(rev_idx)];
            const bool is_cur = (active_ed != nullptr && active_ed->edition_number == ed.edition_number);
            fill_rect(r, ox + 10, ry, 940, kArchRowH - 2,
                      is_cur ? kPaperRowSel : ((row % 2 == 0) ? kPaperBright : kPaperAlt));
            draw_rect(r, ox + 10, ry, 940, kArchRowH - 2, is_cur ? kRuleDark : kRuleMid);

            char ebuf[16];
            std::snprintf(ebuf, sizeof(ebuf), "N.º %-4u", static_cast<unsigned int>(ed.edition_number));
            draw_txt(r, ox + 18, ry + 7, ebuf, kCrimson, 1);

            char dbuf[20];
            std::snprintf(dbuf, sizeof(dbuf), "%02d/%02d/%04d", ed.date.day, ed.date.month, ed.date.year);
            draw_txt(r, ox + 78, ry + 7, dbuf, kInkSepia, 1);

            char cbuf[16];
            std::snprintf(cbuf, sizeof(cbuf), "%u/%zu",
                          static_cast<unsigned int>(ed.total_articles_published),
                          ed.article_ids.size());
            draw_txt(r, ox + 156, ry + 7, cbuf, kNavyInk, 1);

            draw_txt(r, ox + 206, ry + 7, ed.lead_headline, kInkDark, 1, 730);
        }

        // Pie de diagnóstico del archivo compacto
        const auto& diag = np.diagnostics();
        char stats[180];
        std::snprintf(
            stats, sizeof(stats),
            "ARCHIVO COMPACTO — Noticias generadas: %llu  |  En archivo: %zu/%zu  |  Ediciones: %zu/%zu  |  Duplicados bloqueados: %llu  |  Compactadas: %llu",
            static_cast<unsigned long long>(diag.articles_generated),
            np.article_count(), np.config().max_archived_articles,
            np.edition_count(), np.config().max_archived_editions,
            static_cast<unsigned long long>(diag.duplicates_blocked),
            static_cast<unsigned long long>(diag.articles_compacted));
        fill_rect(r, ox + 10, oy + kBodyY + 372, 940, 22, kPaperAlt);
        draw_rect(r, ox + 10, oy + kBodyY + 372, 940, 22, kRuleDark);
        draw_txt(r, ox + 18, oy + kBodyY + 379, stats, kInkSepia, 1, 924);
    }
}

} // namespace engine::runtime
