#ifndef ENGINE_RUNTIME_HUD_THEME_HPP
#define ENGINE_RUNTIME_HUD_THEME_HPP

#include <SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "engine/economy/economy_types.hpp"
#include "engine/graphics/types.hpp"
#include "engine/platform/bitmap_font.hpp"

namespace engine::runtime::hud {

using engine::graphics::Color;

// Identidad visual de IRON FRONT (1908-1914): acero pizarra-petróleo, latón envejecido y papel pergamino.
// Diseñado para alto contraste, opacidad limpia y coste cero de texturas en GPU antiguas (64 MB VRAM).
constexpr int kLogicalW = 960;
constexpr int kLogicalH = 540;
constexpr int kTopBarH = 34;

constexpr Color kBgDeep      { 14,  21,  26, 255};
constexpr Color kBgPanel     { 21,  30,  36, 250};
constexpr Color kBgSub       { 28,  39,  46, 255};
constexpr Color kBgRowAlt    { 24,  34,  40, 255};
constexpr Color kBgBtn       { 34,  46,  54, 255};
constexpr Color kBgBtnHover  { 46,  62,  70, 255};
constexpr Color kBgBtnActive { 56,  84,  68, 255};
constexpr Color kBgBtnWarn   {102,  42,  38, 255};

constexpr Color kBorder      { 64,  82,  86, 255};
constexpr Color kBorderLight { 96, 118, 120, 255};
constexpr Color kBrass       {218, 184,  98, 255};
constexpr Color kBrassDim    {146, 122,  66, 255};

constexpr Color kCream       {232, 226, 208, 255};
constexpr Color kMuted       {148, 164, 168, 255};
constexpr Color kGood        {116, 212, 130, 255};
constexpr Color kBad         {236,  98,  84, 255};
constexpr Color kWarn        {242, 192,  86, 255};
constexpr Color kCyan        {108, 206, 228, 255};
constexpr Color kInk         { 12,  16,  18, 255};

enum class NavIcon : std::uint8_t {
    Newspaper = 0,
    Diplomacy = 1,
    Economy = 2,
    Market = 3,
    Coalitions = 4,
    Intelligence = 5,
    Provinces = 6,
    Help = 7,
    Generals = 8
};

enum class ActionIcon : std::uint8_t {
    Play = 0,
    Pause = 1,
    Filters = 2,
    Bell = 3,
    Close = 4,
    Gear = 5,
    Build = 6,
    Recruit = 7,
    Center = 8,
    Move = 9,
    Attack = 10,
    Retreat = 11,
    Split = 12,
    Merge = 13,
    Info = 14,
    Morale = 15,
    ZoomIn = 16,
    ZoomOut = 17
};

inline void set_col(SDL_Renderer* r, Color c) noexcept {
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
}

inline void fill_rc(SDL_Renderer* r, int x, int y, int w, int h, Color c) noexcept {
    if (w <= 0 || h <= 0) return;
    set_col(r, c);
    const SDL_Rect rc{x, y, w, h};
    SDL_RenderFillRect(r, &rc);
}

inline void draw_rc(SDL_Renderer* r, int x, int y, int w, int h, Color c) noexcept {
    if (w <= 0 || h <= 0) return;
    set_col(r, c);
    const SDL_Rect rc{x, y, w, h};
    SDL_RenderDrawRect(r, &rc);
}

inline void draw_text(
    SDL_Renderer* r,
    int x,
    int y,
    const char* text,
    Color c,
    int max_w = 0,
    int scale = 1) noexcept {
    if (r == nullptr || text == nullptr || scale < 1) return;
    set_col(r, c);
    const char* p = text;
    int cx = x;
    const int step = 6 * scale;
    const int gw = 5 * scale;
    while (*p != '\0') {
        const std::uint32_t cp = engine::platform::next_utf8_codepoint(p);
        if (cp == '\n') break;
        if (max_w > 0 && (cx + gw - x) > max_w) break;
        const std::uint8_t* glyph = engine::platform::get_glyph_5x7_cp(cp);
        if (glyph != nullptr) {
            for (int row = 0; row < 7; ++row) {
                const std::uint8_t bits = glyph[row];
                for (int col = 0; col < 5; ++col) {
                    if ((bits & (0x10U >> col)) != 0U) {
                        if (scale == 1) {
                            SDL_RenderDrawPoint(r, cx + col, y + row);
                        } else {
                            const SDL_Rect px{cx + col * scale, y + row * scale, scale, scale};
                            SDL_RenderFillRect(r, &px);
                        }
                    }
                }
            }
        }
        cx += step;
    }
}

inline void draw_wrapped(
    SDL_Renderer* r,
    int x,
    int y,
    int max_w,
    int line_h,
    const char* text,
    Color c,
    int max_lines = 12) noexcept {
    if (r == nullptr || text == nullptr || max_w < 12) return;
    const int max_chars = std::max(4, max_w / 6);
    const char* p = text;
    int line = 0;
    char buf[160];
    while (*p != '\0' && line < max_lines) {
        while (*p == ' ') ++p;
        if (*p == '\0') break;
        int len = 0;
        int last_space = -1;
        const char* scan = p;
        while (*scan != '\0' && *scan != '\n' && len < max_chars) {
            const char* prev = scan;
            const std::uint32_t cp = engine::platform::next_utf8_codepoint(scan);
            if (cp == ' ') last_space = static_cast<int>(prev - p);
            ++len;
        }
        std::size_t byte_len = static_cast<std::size_t>(scan - p);
        if (*scan != '\0' && *scan != '\n' && last_space > 0) {
            byte_len = static_cast<std::size_t>(last_space);
        }
        byte_len = std::min(byte_len, sizeof(buf) - 1U);
        std::memcpy(buf, p, byte_len);
        buf[byte_len] = '\0';
        draw_text(r, x, y + line * line_h, buf, c, max_w);
        p += byte_len;
        if (*p == '\n') ++p;
        ++line;
    }
}

inline void draw_panel(SDL_Renderer* r, int x, int y, int w, int h, bool gold_border = false) noexcept {
    fill_rc(r, x, y, w, h, kBgPanel);
    draw_rc(r, x, y, w, h, gold_border ? kBrassDim : kBorder);
    // Sutil bisel superior de latón/luz para jerarquía de juego de estrategia
    set_col(r, gold_border ? kBrass : kBorderLight);
    SDL_RenderDrawLine(r, x + 1, y + 1, x + w - 2, y + 1);
}

inline void draw_button_box(
    SDL_Renderer* r,
    int x,
    int y,
    int w,
    int h,
    const char* label,
    bool active,
    bool hovered,
    Color fg,
    bool warn_style = false) noexcept {
    const Color bg = warn_style ? kBgBtnWarn : (active ? kBgBtnActive : (hovered ? kBgBtnHover : kBgBtn));
    const Color bd = active ? kBrass : (hovered ? kBorderLight : kBorder);
    fill_rc(r, x, y, w, h, bg);
    draw_rc(r, x, y, w, h, bd);
    if (label != nullptr && label[0] != '\0') {
        const int tw = engine::platform::utf8_glyph_count(label) * 6 - 1;
        draw_text(r, x + std::max(2, (w - tw) / 2), y + std::max(2, (h - 7) / 2), label, fg, w - 4);
    }
}

inline void draw_bar(
    SDL_Renderer* r,
    int x,
    int y,
    int w,
    int h,
    int pct,
    Color fill_col) noexcept {
    fill_rc(r, x, y, w, h, Color{12, 16, 20, 255});
    draw_rc(r, x, y, w, h, kBorder);
    const int clamped = std::clamp(pct, 0, 100);
    const int fw = ((w - 2) * clamped) / 100;
    if (fw > 0) {
        fill_rc(r, x + 1, y + 1, fw, std::max(1, h - 2), fill_col);
    }
}

inline void draw_badge(SDL_Renderer* r, int x, int y, int count, Color bg) noexcept {
    if (count <= 0) return;
    char buf[12];
    if (count > 99) std::snprintf(buf, sizeof(buf), "99+");
    else std::snprintf(buf, sizeof(buf), "%d", count);
    const int w = std::max(11, static_cast<int>(std::strlen(buf)) * 6 + 3);
    fill_rc(r, x, y, w, 10, bg);
    draw_rc(r, x, y, w, 10, kInk);
    draw_text(r, x + 2, y + 2, buf, kCream, w - 2);
}

inline void draw_circle_button(
    SDL_Renderer* r,
    int cx,
    int cy,
    int radius,
    bool active,
    bool hovered) noexcept {
    const Color bg = active ? Color{44, 68, 60, 255} : (hovered ? Color{36, 52, 60, 255} : Color{20, 29, 35, 245});
    const Color bd = active ? kBrass : (hovered ? kBorderLight : kBorder);
    for (int dy = -radius; dy <= radius; ++dy) {
        for (int dx = -radius; dx <= radius; ++dx) {
            const int d2 = dx * dx + dy * dy;
            if (d2 <= radius * radius) {
                const bool edge = d2 >= (radius - 1) * (radius - 1);
                set_col(r, edge ? bd : bg);
                SDL_RenderDrawPoint(r, cx + dx, cy + dy);
            }
        }
    }
}

// Iconos pixel-art 10x10 para los 8 recursos reales del motor.
inline void draw_resource_icon(
    SDL_Renderer* r,
    int x,
    int y,
    engine::economy::ResourceId res) noexcept {
    switch (res) {
        case engine::economy::ResourceId::Grain:
            // Espiga de trigo dorada
            fill_rc(r, x + 4, y + 1, 2, 8, Color{234, 198, 92, 255});
            fill_rc(r, x + 2, y + 2, 2, 2, Color{246, 218, 122, 255});
            fill_rc(r, x + 6, y + 2, 2, 2, Color{214, 174, 68, 255});
            fill_rc(r, x + 2, y + 5, 2, 2, Color{214, 174, 68, 255});
            fill_rc(r, x + 6, y + 5, 2, 2, Color{246, 218, 122, 255});
            fill_rc(r, x + 4, y + 8, 2, 2, Color{168, 134, 48, 255});
            break;
        case engine::economy::ResourceId::Fish:
            // Pez plateado-azulado
            fill_rc(r, x + 2, y + 3, 5, 4, Color{138, 198, 224, 255});
            fill_rc(r, x + 1, y + 4, 7, 2, Color{176, 222, 240, 255});
            fill_rc(r, x + 8, y + 3, 2, 4, Color{112, 166, 194, 255});
            fill_rc(r, x + 2, y + 4, 1, 1, Color{22, 34, 44, 255});
            break;
        case engine::economy::ResourceId::Wood:
            // Troncos apilados
            fill_rc(r, x + 1, y + 5, 8, 4, Color{154, 102, 58, 255});
            fill_rc(r, x + 2, y + 2, 6, 3, Color{176, 122, 72, 255});
            fill_rc(r, x + 7, y + 6, 2, 2, Color{212, 172, 120, 255});
            fill_rc(r, x + 6, y + 3, 2, 1, Color{212, 172, 120, 255});
            break;
        case engine::economy::ResourceId::Iron:
            // Lingote de hierro/acero
            fill_rc(r, x + 2, y + 3, 6, 2, Color{186, 200, 212, 255});
            fill_rc(r, x + 1, y + 5, 8, 3, Color{118, 134, 148, 255});
            fill_rc(r, x + 2, y + 5, 6, 1, Color{158, 174, 188, 255});
            break;
        case engine::economy::ResourceId::Coal:
            // Bloque de carbón mineral
            fill_rc(r, x + 2, y + 2, 6, 6, Color{58, 62, 68, 255});
            fill_rc(r, x + 1, y + 4, 8, 4, Color{38, 42, 48, 255});
            fill_rc(r, x + 3, y + 3, 2, 2, Color{102, 110, 118, 255});
            break;
        case engine::economy::ResourceId::Oil:
            // Barril industrial de petróleo
            fill_rc(r, x + 2, y + 1, 6, 8, Color{176, 108, 64, 255});
            fill_rc(r, x + 2, y + 3, 6, 1, Color{68, 48, 36, 255});
            fill_rc(r, x + 2, y + 6, 6, 1, Color{68, 48, 36, 255});
            fill_rc(r, x + 3, y + 2, 2, 6, Color{210, 138, 86, 255});
            break;
        case engine::economy::ResourceId::Gas:
            // Cilindro / llama de gas
            fill_rc(r, x + 3, y + 3, 4, 6, Color{208, 76, 68, 255});
            fill_rc(r, x + 4, y + 1, 2, 2, Color{246, 212, 108, 255});
            fill_rc(r, x + 3, y + 5, 4, 1, Color{244, 168, 128, 255});
            break;
        case engine::economy::ResourceId::Money:
            // Moneda imperial dorada
            fill_rc(r, x + 2, y + 1, 6, 8, Color{224, 188, 82, 255});
            fill_rc(r, x + 1, y + 2, 8, 6, Color{204, 164, 62, 255});
            fill_rc(r, x + 3, y + 2, 4, 6, Color{244, 212, 112, 255});
            fill_rc(r, x + 4, y + 3, 2, 4, Color{154, 118, 38, 255});
            break;
        default:
            fill_rc(r, x + 2, y + 2, 6, 6, kBrass);
            break;
    }
}

// Iconos 12x12 para el menú lateral principal (sin abreviaturas técnicas).
inline void draw_nav_icon(SDL_Renderer* r, int x, int y, NavIcon icon, Color fg) noexcept {
    switch (icon) {
        case NavIcon::Newspaper:
            fill_rc(r, x + 1, y + 1, 10, 10, fg);
            fill_rc(r, x + 2, y + 2, 8, 2, kInk);
            fill_rc(r, x + 2, y + 5, 4, 4, kInk);
            fill_rc(r, x + 7, y + 5, 3, 1, kInk);
            fill_rc(r, x + 7, y + 7, 3, 1, kInk);
            fill_rc(r, x + 7, y + 9, 3, 1, kInk);
            break;
        case NavIcon::Diplomacy:
            // Pergamino / tratado con sello
            fill_rc(r, x + 2, y + 1, 8, 10, fg);
            fill_rc(r, x + 3, y + 3, 6, 1, kInk);
            fill_rc(r, x + 3, y + 5, 6, 1, kInk);
            fill_rc(r, x + 6, y + 7, 3, 3, kBad);
            break;
        case NavIcon::Economy:
            // Barras de producción económica
            fill_rc(r, x + 1, y + 6, 2, 5, fg);
            fill_rc(r, x + 5, y + 3, 2, 8, fg);
            fill_rc(r, x + 9, y + 1, 2, 10, kBrass);
            fill_rc(r, x + 1, y + 10, 10, 1, fg);
            break;
        case NavIcon::Market:
            // Balanza comercial
            fill_rc(r, x + 5, y + 1, 2, 9, fg);
            fill_rc(r, x + 1, y + 3, 10, 1, fg);
            fill_rc(r, x + 1, y + 4, 3, 3, kBrass);
            fill_rc(r, x + 8, y + 4, 3, 3, kBrass);
            fill_rc(r, x + 3, y + 10, 6, 1, fg);
            break;
        case NavIcon::Coalitions:
            // Escudo / emblema de coalición
            fill_rc(r, x + 2, y + 1, 8, 6, fg);
            fill_rc(r, x + 3, y + 7, 6, 2, fg);
            fill_rc(r, x + 4, y + 9, 4, 2, fg);
            fill_rc(r, x + 5, y + 2, 2, 6, kInk);
            fill_rc(r, x + 3, y + 4, 6, 2, kInk);
            break;
        case NavIcon::Intelligence:
            // Sombrero de espía / silueta
            fill_rc(r, x + 3, y + 2, 6, 4, fg);
            fill_rc(r, x + 1, y + 6, 10, 1, fg);
            fill_rc(r, x + 3, y + 8, 2, 2, fg);
            fill_rc(r, x + 7, y + 8, 2, 2, fg);
            fill_rc(r, x + 3, y + 5, 6, 1, kInk);
            break;
        case NavIcon::Provinces:
            // Fortaleza / almenas territoriales
            fill_rc(r, x + 1, y + 2, 2, 2, fg);
            fill_rc(r, x + 5, y + 2, 2, 2, fg);
            fill_rc(r, x + 9, y + 2, 2, 2, fg);
            fill_rc(r, x + 1, y + 4, 10, 7, fg);
            fill_rc(r, x + 5, y + 7, 2, 4, kInk);
            break;
        case NavIcon::Help:
            // Interrogación legible
            fill_rc(r, x + 3, y + 1, 6, 2, fg);
            fill_rc(r, x + 7, y + 3, 2, 2, fg);
            fill_rc(r, x + 5, y + 5, 2, 2, fg);
            fill_rc(r, x + 5, y + 9, 2, 2, kBrass);
            break;
        case NavIcon::Generals:
            // Gorra militar de oficial con estrella de mando
            fill_rc(r, x + 2, y + 2, 8, 3, fg);
            fill_rc(r, x + 1, y + 5, 10, 2, kBrass);
            fill_rc(r, x + 5, y + 3, 2, 1, kBrass);
            fill_rc(r, x + 3, y + 7, 6, 4, fg);
            fill_rc(r, x + 4, y + 8, 4, 2, kInk);
            break;
    }
}

inline void draw_action_icon(SDL_Renderer* r, int x, int y, ActionIcon icon, Color fg) noexcept {
    switch (icon) {
        case ActionIcon::Play:
            for (int i = 0; i < 4; ++i) {
                fill_rc(r, x + 2 + i * 2, y + 1 + i, 2, 8 - i * 2, fg);
            }
            break;
        case ActionIcon::Pause:
            fill_rc(r, x + 2, y + 1, 2, 8, fg);
            fill_rc(r, x + 6, y + 1, 2, 8, fg);
            break;
        case ActionIcon::Filters:
            fill_rc(r, x + 1, y + 2, 8, 1, fg);
            fill_rc(r, x + 2, y + 5, 6, 1, fg);
            fill_rc(r, x + 3, y + 8, 4, 1, fg);
            break;
        case ActionIcon::Bell:
            fill_rc(r, x + 3, y + 1, 4, 2, fg);
            fill_rc(r, x + 2, y + 3, 6, 4, fg);
            fill_rc(r, x + 1, y + 7, 8, 1, fg);
            fill_rc(r, x + 4, y + 8, 2, 2, fg);
            break;
        case ActionIcon::Close:
            set_col(r, fg);
            SDL_RenderDrawLine(r, x + 2, y + 2, x + 8, y + 8);
            SDL_RenderDrawLine(r, x + 8, y + 2, x + 2, y + 8);
            break;
        case ActionIcon::Gear:
            fill_rc(r, x + 3, y + 2, 4, 6, fg);
            fill_rc(r, x + 2, y + 3, 6, 4, fg);
            fill_rc(r, x + 4, y + 4, 2, 2, kInk);
            break;
        case ActionIcon::Build:
            fill_rc(r, x + 2, y + 2, 6, 2, fg);
            fill_rc(r, x + 4, y + 4, 2, 5, fg);
            break;
        case ActionIcon::Recruit:
            fill_rc(r, x + 2, y + 2, 6, 4, fg);
            fill_rc(r, x + 1, y + 6, 8, 2, fg);
            fill_rc(r, x + 3, y + 8, 4, 1, fg);
            break;
        case ActionIcon::Center:
            draw_rc(r, x + 2, y + 2, 6, 6, fg);
            fill_rc(r, x + 4, y + 4, 2, 2, fg);
            break;
        case ActionIcon::Move:
            fill_rc(r, x + 1, y + 4, 6, 2, fg);
            fill_rc(r, x + 6, y + 2, 2, 6, fg);
            fill_rc(r, x + 8, y + 4, 1, 2, fg);
            break;
        case ActionIcon::Attack:
            set_col(r, fg);
            SDL_RenderDrawLine(r, x + 2, y + 8, x + 8, y + 2);
            SDL_RenderDrawLine(r, x + 2, y + 2, x + 8, y + 8);
            break;
        case ActionIcon::Retreat:
            fill_rc(r, x + 2, y + 1, 1, 8, fg);
            fill_rc(r, x + 3, y + 2, 5, 4, fg);
            break;
        case ActionIcon::Split:
            fill_rc(r, x + 1, y + 4, 3, 2, fg);
            fill_rc(r, x + 6, y + 1, 3, 3, fg);
            fill_rc(r, x + 6, y + 6, 3, 3, fg);
            break;
        case ActionIcon::Merge:
            fill_rc(r, x + 1, y + 1, 3, 3, fg);
            fill_rc(r, x + 1, y + 6, 3, 3, fg);
            fill_rc(r, x + 6, y + 4, 3, 2, fg);
            break;
        case ActionIcon::Info:
            fill_rc(r, x + 4, y + 2, 2, 1, fg);
            fill_rc(r, x + 4, y + 4, 2, 5, fg);
            break;
        case ActionIcon::Morale:
            fill_rc(r, x + 2, y + 2, 6, 5, fg);
            fill_rc(r, x + 3, y + 7, 4, 2, fg);
            break;
        case ActionIcon::ZoomIn:
            fill_rc(r, x + 4, y + 2, 2, 6, fg);
            fill_rc(r, x + 2, y + 4, 6, 2, fg);
            break;
        case ActionIcon::ZoomOut:
            fill_rc(r, x + 2, y + 4, 6, 2, fg);
            break;
    }
}

// Tooltip opaco y legible con borde de latón, estilo Paradox (desgloses estilo Victoria 3, conceptos EUV y anidación CK3).
inline void draw_tooltip(
    SDL_Renderer* r,
    int ox,
    int oy,
    int anchor_x,
    int anchor_y,
    const char* title,
    const char* line1 = nullptr,
    const char* line2 = nullptr,
    const char* line3 = nullptr,
    const char* line4 = nullptr,
    const char* line5 = nullptr,
    const char* line6 = nullptr) noexcept {
    if (r == nullptr || title == nullptr || title[0] == '\0') return;
    int max_len = engine::platform::utf8_glyph_count(title);
    int lines = 1;
    auto count_ln = [&](const char* s) {
        if (s != nullptr && s[0] != '\0') {
            max_len = std::max(max_len, engine::platform::utf8_glyph_count(s));
            ++lines;
        }
    };
    count_ln(line1);
    count_ln(line2);
    count_ln(line3);
    count_ln(line4);
    count_ln(line5);
    count_ln(line6);

    const int w = std::min(360, std::max(120, max_len * 6 + 18));
    const int h = 12 + lines * 11;
    int x = anchor_x + 12;
    int y = anchor_y + 12;
    if (x + w > ox + kLogicalW - 4) x = anchor_x - w - 6;
    if (y + h > oy + kLogicalH - 4) y = anchor_y - h - 6;
    x = std::max(ox + 4, x);
    y = std::max(oy + 4, y);

    fill_rc(r, x, y, w, h, Color{12, 18, 22, 252});
    draw_rc(r, x, y, w, h, kBrass);

    int cy = y + 6;
    draw_text(r, x + 7, cy, title, kBrass, w - 14);
    cy += 12;
    if (line1 != nullptr && line1[0] != '\0') {
        draw_text(r, x + 7, cy, line1, kCream, w - 14);
        cy += 11;
    }
    if (line2 != nullptr && line2[0] != '\0') {
        draw_text(r, x + 7, cy, line2, kMuted, w - 14);
        cy += 11;
    }
    if (line3 != nullptr && line3[0] != '\0') {
        draw_text(r, x + 7, cy, line3, kGood, w - 14);
        cy += 11;
    }
    if (line4 != nullptr && line4[0] != '\0') {
        draw_text(r, x + 7, cy, line4, kCream, w - 14);
        cy += 11;
    }
    if (line5 != nullptr && line5[0] != '\0') {
        draw_text(r, x + 7, cy, line5, kMuted, w - 14);
        cy += 11;
    }
    if (line6 != nullptr && line6[0] != '\0') {
        draw_text(r, x + 7, cy, line6, kBrass, w - 14);
    }
}

} // namespace engine::runtime::hud

#endif // ENGINE_RUNTIME_HUD_THEME_HPP
