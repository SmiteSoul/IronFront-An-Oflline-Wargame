#ifndef ENGINE_MILITARY_UNIT_SPRITES_16BIT_HPP
#define ENGINE_MILITARY_UNIT_SPRITES_16BIT_HPP

#include <algorithm>
#include <array>
#include <cstdint>

#if !defined(ENGINE_UNIT_SPRITES_NO_SDL)
#include <SDL2/SDL.h>
#endif

#include "engine/graphics/types.hpp"
#include "engine/military/military_types.hpp"

namespace engine::military {

/// Resolución nativa (en píxeles lógicos) de cada sprite 16-bits procedural.
constexpr int kUnitSprite16Size = 24;

/// Aplica un multiplicador entero de luminosidad a un color RGB con saturación segura.
inline graphics::Color shade_color(graphics::Color c, int mul_pct, int add = 0) noexcept {
    const auto clamp_u8 = [](int v) noexcept -> std::uint8_t {
        if (v < 0) return 0U;
        if (v > 255) return 255U;
        return static_cast<std::uint8_t>(v);
    };
    const int r = (static_cast<int>(c.r) * mul_pct) / 100 + add;
    const int g = (static_cast<int>(c.g) * mul_pct) / 100 + add;
    const int b = (static_cast<int>(c.b) * mul_pct) / 100 + add;
    return graphics::Color{clamp_u8(r), clamp_u8(g), clamp_u8(b), 255U};
}

/// Resuelve un código de paleta 16-bits a un color RGBA aplicando tinte nacional.
/// '.' devuelve alpha=0 (transparente).
inline graphics::Color resolve_unit_sprite_pixel(char key, graphics::Color nation_color) noexcept {
    switch (key) {
        case '.': return graphics::Color{0U, 0U, 0U, 0U};
        case 'K': return graphics::Color{17U, 19U, 25U, 255U};      // Contorno tinta oscura
        case 'N': return shade_color(nation_color, 100, 0);       // Color base nacional
        case 'n': return shade_color(nation_color, 58, 0);        // Sombra nacional
        case 'L': return shade_color(nation_color, 128, 18);      // Brillo nacional
        case 'W': return graphics::Color{236U, 232U, 218U, 255U}; // Especular / blanco cálido
        case 'S': return graphics::Color{142U, 152U, 162U, 255U}; // Acero medio
        case 's': return graphics::Color{82U, 91U, 102U, 255U};   // Acero oscuro
        case 'w': return graphics::Color{189U, 198U, 206U, 255U}; // Acero brillante
        case 'B': return graphics::Color{212U, 164U, 66U, 255U};  // Latón medio
        case 'b': return graphics::Color{142U, 106U, 38U, 255U};  // Latón oscuro
        case 'D': return graphics::Color{78U, 52U, 34U, 255U};    // Madera / cuero oscuro
        case 'd': return graphics::Color{139U, 94U, 56U, 255U};   // Madera clara / culata
        case 'F': return graphics::Color{226U, 180U, 142U, 255U}; // Piel base
        case 'f': return graphics::Color{180U, 132U, 96U, 255U};  // Piel sombra
        case 'H': return graphics::Color{154U, 90U, 50U, 255U};   // Caballo castaño
        case 'h': return graphics::Color{82U, 46U, 26U, 255U};    // Crin / casco / sombra
        case 'C': return graphics::Color{62U, 112U, 146U, 255U};  // Agua de mar media
        case 'c': return graphics::Color{168U, 216U, 238U, 255U}; // Espuma / estela
        case 'R': return graphics::Color{200U, 56U, 52U, 255U};   // Acento carmesí
        case 'r': return graphics::Color{126U, 32U, 30U, 255U};   // Carmesí oscuro
        case 'G': return graphics::Color{43U, 48U, 56U, 255U};    // Caucho / carbón / vidrio
        case 'g': return graphics::Color{106U, 116U, 126U, 255U}; // Gris humo
        case 'V': return graphics::Color{221U, 211U, 182U, 255U}; // Lona / superestructura crema
        case 'v': return graphics::Color{166U, 156U, 128U, 255U}; // Sombra crema
        case 'Y': return graphics::Color{242U, 216U, 107U, 255U}; // Destello cálido / hélice
        case 'M': return graphics::Color{94U, 100U, 68U, 255U};   // Oliva / tierra
        case 'm': return graphics::Color{59U, 64U, 40U, 255U};    // Sombra oliva
        case 'O': return graphics::Color{28U, 34U, 40U, 255U};    // Sombra base / agua honda
        default:  return graphics::Color{0U, 0U, 0U, 0U};
    }
}

using UnitSprite16Rows = std::array<const char*, kUnitSprite16Size>;

/// Devuelve la matriz 24x24 en código ASCII indexado para cada tipo de unidad (11/11).
inline const UnitSprite16Rows& unit_sprite_16bit_rows(UnitType type) noexcept {
    // 0: Infantería (casco con púa de 1914, guerrera nacional, correaje, fusil + bayoneta)
    static constexpr UnitSprite16Rows kInfantry = {{
        "........................",
        ".........KK.............",
        "........KBYK............",
        "........KBBK............",
        "......KKLLLLKK..........",
        ".....KLNNNNNNnK.........",
        "....KBBBBBBBBBBK........",
        ".....KFFKFFWFfK.........",
        ".....KFFFDDFFfK.........",
        "......KFFFFFFK..........",
        "....KKLLNDNNNKK.....K...",
        "...KLNNNNBNNNNLK...KWK..",
        "...KLNNNDNDNNNLK..KSWK..",
        "...KNnNNDBNNNnNK.KSsK...",
        "...KFFKDDdDdddK.KSsK....",
        "...KKKdddddddDDKSsK.....",
        ".....KdKKnnDDnnKDK......",
        ".....KK.KnNKKNnKK.......",
        "........KnNK.KnNK.......",
        "........KnNK.KnNK.......",
        ".......KDDDK.KDDDK......",
        "......KDDDDK.KDDDDK.....",
        ".....OOOKKKOOOKKKOOO....",
        "........................"
    }};

    // 1: Caballería (lancero con banderín carmesí sobre corcel castaño al galope)
    static constexpr UnitSprite16Rows kCavalry = {{
        "..................KKK...",
        ".................KRrRK..",
        ".................KRRRK..",
        "................KBRRKK..",
        "...............KBYK.....",
        "........KK....KSK.......",
        ".......KLNK..KSK..KKK...",
        ".......KFFK.KSK.KKhHHK..",
        "......KLNNKKsK.KhHHHHK..",
        "......KNBNNsK.KHHHHhWK..",
        "...KK.KnnNKsK.KHHHHKK...",
        "..KhHK.KBBBsKKHHHHhK....",
        ".KhHKKKKLLLLLLHHHHK.....",
        ".KhKHHHHHHHHHKKHHhK.....",
        ".KhKHHhNNNBBBHHhKK......",
        "..KKKHHnNBBBnHHK........",
        "....KHHKKhhKKHHK........",
        "...KHHK.KHHK.KHHK.......",
        "..KHHK...KK...KHHK......",
        ".KhHK....KHK...KhHK.....",
        ".KhhK...KhhK...KhhK.....",
        ".KKK....KKKK....KKK.....",
        "..OOOOOOOMMOOOOOOO......",
        "........................"
    }};

    // 2: Artillería (cañón de campaña 1914, escudo blindado nacional, rueda con radios y cureña)
    static constexpr UnitSprite16Rows kArtillery = {{
        "........................",
        "........................",
        "........................",
        "........................",
        "........................",
        "........................",
        "....................KK..",
        "..................KKwGK.",
        "................KKwSwsK.",
        "..............KKwBBBssK.",
        "...........KKKwSSSssKK..",
        "..........KLNKsSSKK.....",
        "..........KNNNKsK.......",
        ".........KNnNKSKK.......",
        ".........KNnKDDSSDDK....",
        ".......KKnNKDsdBBdsDK...",
        ".....KKdDKKKDSBBBBSDK...",
        "...KKdDDdKK.KDsdBBdsDK..",
        "..KDDsDDK....KDDSSDDK...",
        "..KGGKKK.....KKDDDDKK...",
        "...KKK........KKKKKK....",
        ".OOMMOOOOOOOOOMMMMOOO...",
        "........................",
        "........................"
    }};

    // 3: Vehículo blindado (coche blindado remachado 1914 perfil lateral con torreta y ruedas redondas)
    static constexpr UnitSprite16Rows kArmoredCar = {{
        "........................",
        "........................",
        "........................",
        "........................",
        "........................",
        "........KKKKKK..........",
        ".......KLLNNNLK.........",
        "......KLLNKKNNNK.KKKKK..",
        "......KNNNGGNNNKKSwwwGK.",
        ".....KKNNNNNNNNKKssGGsK.",
        "...KKLLLLNNNNNNLLKKKKK..",
        "..KLNNNNNNNNNNNNNNKKK...",
        "..KNNKGGKBBBBBBBBBNLYK..",
        "..KnNKKKKLLLLNNNNNNSSwK.",
        ".KnnNNNNNNNNNNNNNNNSSsK.",
        ".KKKKKKKKnnnnnnnKKKKKKK.",
        "..KKGssGKKsssssKKGssGK..",
        "..KGswsGGKMMMMKKKGswsGK.",
        "..KGGBGGK..KK...KGGBGGK.",
        "..KKswsKK.......KKswsKK.",
        "...KKKKK.........KKKKK..",
        "..OOOOMOOOOOOOOOOOMMOO..",
        "........................",
        "........................"
    }};

    // 4: Tanque (perfil lateral clásico 16-bits con torreta alta, cañón largo y orugas planas)
    static constexpr UnitSprite16Rows kTank = {{
        "........................",
        "........................",
        "........................",
        "........................",
        "........................",
        "........................",
        ".......KKKKKKKK.........",
        "......KLLLLNNNNK........",
        ".....KLNNKKNNNNNK.KKKKK.",
        ".....KNNNGGNNNNNKKwwwGK.",
        ".....KnnNNNNNNNNKssBBsK.",
        "...KKLLLLLLLLLLLLKKKKK..",
        "..KLNNNNNNNNNNNNNNNLK...",
        ".KLNNNNNNBBBBBBNNNNNLK..",
        ".KNNnnnnnnnnnnnnnnnnNK..",
        ".KKKKKKKKKKKKKKKKKKKKK..",
        ".KGGsSGGsSGGsSGGsSGGGK..",
        ".KGsBGsGBGsGBGsGBGsBGK..",
        "..KGGsSGGsSGGsSGGsGGK...",
        "...KMMMMMMMMMMMMMMMK....",
        "....KKKKKKKKKKKKKKK.....",
        "..OOOOMMMMMMMMMMMMOOOO..",
        "........................",
        "........................"
    }};

    // 5: Transporte (buque de tropas con chimenea nacional, grúa, botes salvavidas y carga)
    static constexpr UnitSprite16Rows kTransport = {{
        "........................",
        "........K...............",
        "........K..KKK..........",
        "........K.KgggK.........",
        ".......KK.KGGGK.........",
        "......KVK.KLLLK.........",
        ".....KVVKKKNNNK...K.....",
        "....KVVVVKKBBBK...K.....",
        "....KVVGGKKVVVK..KK.....",
        "....KvvvvKKdDDK.KdK.....",
        "..KKKVVVVKKDDdKKKdKKK...",
        ".KwwsSSSSSSSSSSVVSSswK..",
        ".KssSSsSsSsSsSsSsSSssK..",
        "..KssNNNNNNNNNNNNNssK...",
        "..KssnnnnnnnnnnnnnssK...",
        "..KKGGGGGGGGGGGGGGGKK...",
        ".ccKOOOOOOOOOOOOOOOKcc..",
        "cWCCcWCCCCWWCCCCWWCCcWc.",
        "CCcCCCCCCCCcCCCCCCCCcCC.",
        ".OCCCCCCCCCCCCCCCCCCCO..",
        "..OOOOOOOOOOOOOOOOOOO...",
        "........................",
        "........................",
        "........................"
    }};

    // 6: Submarino (U-boat con torre de mando, doble periscopio, cañón de cubierta y estela)
    static constexpr UnitSprite16Rows kSubmarine = {{
        "........................",
        "........................",
        "...........K............",
        "...........K..K.........",
        "..........KK.K..........",
        ".........KRRKK..........",
        ".........KrK.K..........",
        "..........KK.KK.........",
        ".........KLLNNK.........",
        ".........KNNNNK.........",
        ".........KnBBnK.KKK.....",
        "........KSSwwSSKwwsK....",
        ".....KKKSSSSSSSKssKK....",
        "...KKwSSSSSSSSSSSSSSKK..",
        "..KwSSsSSNNNNNNSSsSSswK.",
        ".KsSSssSsGGGGGGsSssSSsK.",
        "ccKGGGGGGGGGGGGGGGGGGKcc",
        "cWWcWCCCCCCCCCCCCWWcWWc.",
        "CCcCCCcCCCCCCCCcCCCcCCC.",
        ".OCCCCOCCCCCCCCOCCCCCO..",
        "..OOOOOOOOOOOOOOOOOOO...",
        "........................",
        "........................",
        "........................"
    }};

    // 7: Crucero (dos chimeneas con bandas nacionales, torres proa/popa y puente crema)
    static constexpr UnitSprite16Rows kCruiser = {{
        "........................",
        ".....K........K.........",
        ".....K.KK..KK.K.........",
        "....KBRKGgKGgK..........",
        "....K.KGGKKGGK..........",
        "....K.KLLKKLLK..........",
        "....K.KNNKKNNK..K.......",
        "...KVKKBBKKBBK..K.......",
        "...KVVVVVVVVVK..K.......",
        "..KVVGGVVVVvVK.KKK..KK..",
        ".KKvvvvSSSSSSKKwSsKKsK..",
        "KwwSSSsSSSSSSSSSSSswGK..",
        "KsSSNNNNNNNNNNNNNNNSsK..",
        ".KssnnnnBBBBBBBBnnnssK..",
        ".KGGGGGGGGGGGGGGGGGGGK..",
        ".ccKOOOOOOOOOOOOOOOKcc..",
        "cWWcWCCCCWWWCCCCWWcWWWc.",
        "CCcCCCcCCCCCCCCcCCCcCCC.",
        ".OCCCCCCCCCCCCCCCCCCCO..",
        "..OOOOOOOOOOOOOOOOOOO...",
        "........................",
        "........................",
        "........................",
        "........................"
    }};

    // 8: Acorazado (dreadnought pesado: mástil trípode, 3 chimeneas, torres gemelas y blindaje)
    static constexpr UnitSprite16Rows kBattleship = {{
        "........................",
        "......K.................",
        ".....KBRK.KK.KK.KK......",
        ".....K.K.KgGKGGKgGK.....",
        "....KKSK.KGGKGGKGGK.....",
        "....KVSs.KLLKLLKLLK..K..",
        "...KKVVKKKNNKNNKNNK..K..",
        "...KVVVVKKBBKBBKBBK..K..",
        "..KKVGVVKKVVVVVVVVK.KK..",
        ".KwwsSSSSSSSSSSSSsSSswK.",
        "KsSSKKwSSKBBBBBKSSwKKsSK",
        "KssGGSSSsSSSSSSSsSSGGssK",
        "KsSSNNNNNNNNNNNNNNNNSSsK",
        ".KssnnnnBBBBBBBBnnnnssK.",
        ".KGGGGGGGGGGGGGGGGGGGGK.",
        "ccKOOOOOOOOOOOOOOOOOOKcc",
        "cWWWcWWCCCWWWWCCCWWcWWWc",
        "CCcCCCCcCCCCCCCCcCCCCcCC",
        ".OCCCCCCCCCCCCCCCCCCCCO.",
        "..OOOOOOOOOOOOOOOOOOOO..",
        "........................",
        "........................",
        "........................",
        "........................"
    }};

    // 9: Caza (biplano WWI 3/4 en picado, alas crema, escarapela carmesí, fuselaje nacional)
    static constexpr UnitSprite16Rows kFighter = {{
        "........................",
        "........................",
        "........................",
        "..........KKKKKK........",
        "........KKVVVVVVKK......",
        "......KKVVVRRRVVVVKK....",
        "....KKVVVVVRWRVVVVvVKK..",
        "...KvvvvvvvRRRVVVvvvK...",
        "....KKKKKDVVVVVDKKKK....",
        "..KK....KDLNNLDK....Y...",
        ".KRRK..KLLNNFFLLKK.KYK..",
        "KRRNK.KLNNNNNNNnNKKwWYK.",
        "KNNNNKLNNNNNNNNNNNSwwYK.",
        ".KnnKLLnnnnNNNNnnNSsYK..",
        "..KKvKKKKKNNNKKKKKSKYK..",
        "....KVVVVVVVVVVVVVK.Y...",
        ".....KvvvvvvvvvvvK......",
        "......KKKKKDKDKKKK......",
        "..........KGGK..........",
        "..........KGGK..........",
        "...........KK...........",
        "........................",
        "........................",
        "........................"
    }};

    // 10: Bombardero (biplano pesado bimotor 3/4 lateral con alas anchas y bombas colgando)
    static constexpr UnitSprite16Rows kBomber = {{
        "........................",
        "........................",
        "........KKKKKKKKKKK.....",
        ".....KKKVVVVVVVVVVVKK...",
        "...KKVVVVVRRRVVVVVVVVK..",
        "..KVVVVVVVRWRVVVVVVvvK..",
        "..KvvvvvvvvRRRVVVvvvK...",
        "...KKKKKDKKVVDKKDKDK....",
        "..KK...KDKLNNLKKSKYK....",
        ".KRRK.KDKLLNNFFLLswYK...",
        "KRRNK.KKLNNNNNNNnNSwYK..",
        "KNNNNKKNNNNNNNNNNNSSYK..",
        ".KnnKLLnnNNNNNNnnNSsYK..",
        "..KKKKKvvvvvvvvvKKKYK...",
        "...KKVVVVVVVVVVVVVKK....",
        "..KvvvvvvvvvvvvvvvvK....",
        "...KKKKKGGKKGGKKKKK.....",
        ".......KGBKKGBK.........",
        "........KK..KK..........",
        "........................",
        "........................",
        "........................",
        "........................",
        "........................"
    }};

    // 11: Cañón ferroviario (pieza de asedio pesado sobre vagón blindado, bogies y vía férrea)
    static constexpr UnitSprite16Rows kRailroadGun = {{
        "........................",
        ".....................KK.",
        "...................KKwGK",
        ".................KKwSwsK",
        "...............KKwSSSSsK",
        ".............KKwSSsSSKK.",
        "...........KKwSSsSSKK...",
        ".........KKwBBsSSKK.....",
        "........KLNNBBBKK.......",
        ".......KNNNNNssK........",
        "......KNNnNNNKSK........",
        ".....KKnKKnNKSsK........",
        ".....KSSSSSSSKssKK......",
        "....KSLNNNNNNSSssSKK....",
        "...KSSNNNNNNNNSSSSSSK...",
        "..KSSsSSBBBBBBSSSSssSK..",
        "..KKKKKKKKKKKKKKKKKKKK..",
        "...KKGssGKKssKKGssGKK...",
        "...KGsBsGK.KK.KGsBsGK...",
        "...KKGssGKK..KKGssGKK...",
        ".wwKKKKKKKKKKKKKKKKKKww.",
        ".OOOOOOOOOOOOOOOOOOOOOO.",
        "........................",
        "........................"
    }};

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
        case UnitType::ObservationBalloon: return kFighter;
        default:                           return kInfantry;
    }
}

#if !defined(ENGINE_UNIT_SPRITES_NO_SDL)
/// Dibuja un sprite 16-bits 24x24 tintado con el color de la nación en coordenadas lógicas.
inline void draw_unit_sprite_16bit(
    SDL_Renderer* r,
    UnitType type,
    int x,
    int y,
    graphics::Color nation_color,
    int scale = 1,
    bool flip_x = false) noexcept {
    if (r == nullptr || scale <= 0) return;
    const auto& rows = unit_sprite_16bit_rows(type);

    for (int ry = 0; ry < kUnitSprite16Size; ++ry) {
        const char* row = rows[static_cast<std::size_t>(ry)];
        for (int rx = 0; rx < kUnitSprite16Size; ++rx) {
            const int src_x = flip_x ? (kUnitSprite16Size - 1 - rx) : rx;
            const char key = row[src_x];
            if (key == '.') continue;
            const graphics::Color c = resolve_unit_sprite_pixel(key, nation_color);
            if (c.a == 0U) continue;
            SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
            const SDL_Rect px = {x + rx * scale, y + ry * scale, scale, scale};
            SDL_RenderFillRect(r, &px);
        }
    }
}

/// Dibuja una ficha táctica 16-bits con pedestal sutil, borde de selección y sprite 24x24.
inline void draw_unit_counter_16bit(
    SDL_Renderer* r,
    UnitType type,
    int x,
    int y,
    graphics::Color nation_color,
    bool is_selected,
    bool is_forced_march = false,
    int scale = 1) noexcept {
    if (r == nullptr || scale <= 0) return;
    const int sz = kUnitSprite16Size * scale;
    if (is_selected || is_forced_march) {
        const SDL_Rect outer = {x - 1, y - 1, sz + 2, sz + 2};
        const graphics::Color ring = is_selected
                                         ? graphics::Color{248U, 224U, 128U, 255U}
                                         : graphics::Color{246U, 172U, 64U, 255U};
        SDL_SetRenderDrawColor(r, ring.r, ring.g, ring.b, 255U);
        SDL_RenderDrawRect(r, &outer);
    }
    const SDL_Rect backdrop = {x, y + sz - 6 * scale, sz, 6 * scale};
    SDL_SetRenderDrawColor(r, 16U, 20U, 26U, 110U);
    SDL_RenderFillRect(r, &backdrop);
    draw_unit_sprite_16bit(r, type, x, y, nation_color, scale, false);
}
#endif // !ENGINE_UNIT_SPRITES_NO_SDL

} // namespace engine::military

#endif // ENGINE_MILITARY_UNIT_SPRITES_16BIT_HPP
