#ifndef ENGINE_MILITARY_MILITARY_RENDERER_HPP
#define ENGINE_MILITARY_MILITARY_RENDERER_HPP

#include <SDL2/SDL.h>

#include <cstdint>

#include "engine/graphics/types.hpp"
#include "engine/military/military_types.hpp"
#include "engine/military/unit_sprites_16bit.hpp"

namespace engine::military {

/// Glifos pixel art minimalistas 8x8 para las 11 categorías de unidades.
/// Diseñados con alto contraste y silueta reconocible estilo cartografía de 1914.
inline const std::uint8_t* unit_icon_8x8(UnitType type) noexcept {
    static constexpr std::uint8_t kInfantry[8] = {
        0b00011000,
        0b00011000,
        0b00000000,
        0b01111110,
        0b00111100,
        0b00100100,
        0b00100100,
        0b01100110
    };
    static constexpr std::uint8_t kCavalry[8] = {
        0b00000110,
        0b00011111,
        0b01111100,
        0b11111100,
        0b01001000,
        0b01001000,
        0b10000100,
        0b00000000
    };
    static constexpr std::uint8_t kArtillery[8] = {
        0b00000111,
        0b00001110,
        0b00011100,
        0b01111000,
        0b11011000,
        0b10101100,
        0b11100011,
        0b01000000
    };
    static constexpr std::uint8_t kArmoredCar[8] = {
        0b00011000,
        0b00111100,
        0b01111110,
        0b11111111,
        0b11111111,
        0b01000010,
        0b01000010,
        0b00000000
    };
    static constexpr std::uint8_t kTank[8] = {
        0b00011111,
        0b00111100,
        0b01111110,
        0b11111111,
        0b11111111,
        0b10101011,
        0b01111110,
        0b00000000
    };
    static constexpr std::uint8_t kTransport[8] = {
        0b00100000,
        0b00110000,
        0b00101000,
        0b11111111,
        0b01111110,
        0b00111100,
        0b00000000,
        0b01010101
    };
    static constexpr std::uint8_t kSubmarine[8] = {
        0b00001000,
        0b00011100,
        0b00011000,
        0b01111110,
        0b11111111,
        0b01111110,
        0b00000000,
        0b10101010
    };
    static constexpr std::uint8_t kCruiser[8] = {
        0b00010100,
        0b00111110,
        0b00111100,
        0b11111111,
        0b11111110,
        0b01111100,
        0b00000000,
        0b01010101
    };
    static constexpr std::uint8_t kBattleship[8] = {
        0b00110110,
        0b00111110,
        0b01111111,
        0b11111111,
        0b11111111,
        0b01111110,
        0b00000000,
        0b10101010
    };
    static constexpr std::uint8_t kFighter[8] = {
        0b00011000,
        0b00011000,
        0b11111111,
        0b01111110,
        0b00011000,
        0b00111100,
        0b00100100,
        0b00000000
    };
    static constexpr std::uint8_t kBomber[8] = {
        0b00011000,
        0b01111110,
        0b11111111,
        0b11111111,
        0b00111100,
        0b00011000,
        0b01111110,
        0b00011000
    };

    static constexpr std::uint8_t kRailroadGun[8] = {
        0b00000000,
        0b00000110,
        0b00111100,
        0b11111100,
        0b01111110,
        0b01111110,
        0b11111111,
        0b01010101
    };
    static constexpr std::uint8_t kBalloon[8] = {
        0b00111100,
        0b01111110,
        0b01111110,
        0b01111110,
        0b00111100,
        0b00011000,
        0b00010000,
        0b00111000
    };

    switch (type) {
        case UnitType::Infantry:           return kInfantry;
        case UnitType::Cavalry:            return kCavalry;
        case UnitType::Artillery:          return kArtillery;
        case UnitType::ArmoredCar:         return kArmoredCar;
        case UnitType::Tank:               return kTank;
        case UnitType::Transport:          return kTransport;
        case UnitType::Submarine:          return kSubmarine;
        case UnitType::Cruiser:            return kCruiser;
        case UnitType::Battleship:         return kBattleship;
        case UnitType::Fighter:            return kFighter;
        case UnitType::Bomber:             return kBomber;
        case UnitType::RailroadGun:        return kRailroadGun;
        case UnitType::ObservationBalloon: return kBalloon;
        default:                           return kInfantry;
    }
}

/// Dibuja un icono pixel art 8x8 en coordenadas lógicas (sin texturas extra).
inline void draw_unit_icon(
    SDL_Renderer* r,
    UnitType type,
    int x,
    int y,
    graphics::Color col,
    int scale = 1) noexcept {
    const std::uint8_t* rows = unit_icon_8x8(type);
    SDL_SetRenderDrawColor(r, col.r, col.g, col.b, col.a);
    for (int ry = 0; ry < 8; ++ry) {
        const std::uint8_t bits = rows[ry];
        for (int rx = 0; rx < 8; ++rx) {
            if ((bits & static_cast<std::uint8_t>(1U << (7 - rx))) != 0U) {
                const SDL_Rect px = {x + rx * scale, y + ry * scale, scale, scale};
                SDL_RenderFillRect(r, &px);
            }
        }
    }
}

/// Superpone un distintivo pixel art de cubierta cargada en flotas que transportan tropas.
inline void draw_loaded_transport_badge(
    SDL_Renderer* r,
    int px,
    int py,
    bool is_landing) noexcept {
    const SDL_Rect cargo_bar = {px + 1, py + 8, 9, 2};
    if (is_landing) {
        SDL_SetRenderDrawColor(r, 244, 178, 66, 255); // Ámbar pulsante lógico al desembarcar
    } else {
        SDL_SetRenderDrawColor(r, 118, 224, 128, 255); // Verde claro para carga embarcada
    }
    SDL_RenderFillRect(r, &cargo_bar);
}

/// Dibuja una línea punteada ortogonal/diagonal usando segmentos (muy rápido en GPUs antiguas / software).
inline void draw_dashed_line(
    SDL_Renderer* r,
    int x0,
    int y0,
    int x1,
    int y1,
    graphics::Color col,
    int dash = 3,
    int gap = 2) noexcept {
    const int dx = x1 - x0;
    const int dy = y1 - y0;
    const int adx = (dx < 0) ? -dx : dx;
    const int ady = (dy < 0) ? -dy : dy;
    const int steps = (adx > ady) ? adx : ady;
    if (steps <= 0) return;
    SDL_SetRenderDrawColor(r, col.r, col.g, col.b, col.a);
    const int d = (dash > 0) ? dash : 1;
    const int g = (gap >= 0) ? gap : 0;
    const int period = d + g;
    if (period <= d) {
        SDL_RenderDrawLine(r, x0, y0, x1, y1);
        return;
    }
    for (int i = 0; i <= steps; i += period) {
        const int end_i = (i + d - 1 < steps) ? (i + d - 1) : steps;
        const int sx = x0 + (dx * i) / steps;
        const int sy = y0 + (dy * i) / steps;
        const int ex = x0 + (dx * end_i) / steps;
        const int ey = y0 + (dy * end_i) / steps;
        SDL_RenderDrawLine(r, sx, sy, ex, ey);
    }
}

} // namespace engine::military

#endif // ENGINE_MILITARY_MILITARY_RENDERER_HPP
