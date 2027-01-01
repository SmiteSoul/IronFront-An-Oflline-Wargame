#ifndef ENGINE_RUNTIME_FLAGS_1920_HPP
#define ENGINE_RUNTIME_FLAGS_1920_HPP

#include <SDL.h>

#include <algorithm>
#include <cstdint>

#include "engine/politics/scenario_1920.hpp"
#include "engine/runtime/flags_1908.hpp"
#include "engine/world/world_types.hpp"

namespace engine::runtime {

/// Información de facción unificada para 1908 y 1920 (Mundo en Llamas).
inline FactionInfo1908 get_faction_info_for_scenario(
    const world::WorldMap& world,
    std::uint32_t idx,
    bool is_1920) noexcept {
    if (!is_1920) {
        return get_faction_info_1908(idx);
    }
    if (idx < world.nations.size()) {
        if (const auto* def = politics::find_1920_def_by_name(world.nations[idx].name)) {
            return FactionInfo1908{
                def->capital_es,
                def->status_es,
                def->difficulty_es,
                def->summary_es,
                def->is_major
            };
        }
    }
    return FactionInfo1908{"—", "República", "MEDIA", "Entidad independiente de 1920.", false};
}

/// Dibuja la bandera de 1920 a partir del `def_id` (0..54) en `kNations1920`.
/// Incluye banderas tematizadas para antiguas colonias y protectorados (ej. República de Túnez).
inline void draw_flag_1920_by_def(SDL_Renderer* r, int x, int y, int w, int h, std::uint32_t def_id) noexcept {
    if (r == nullptr || w <= 2 || h <= 2) return;
    using namespace flag_detail;

    auto draw_cross = [&](Uint8 cr, Uint8 cg, Uint8 cb) noexcept {
        const int th = std::max(2, h / 5);
        const int arm = std::max(5, (h * 58) / 100);
        fill_rect(r, x + (w - arm) / 2, y + (h - th) / 2, arm, th, cr, cg, cb);
        fill_rect(r, x + (w - th) / 2, y + (h - arm) / 2, th, arm, cr, cg, cb);
    };

    switch (def_id) {
        case 0: // República de Weimar (negro / rojo / oro)
            draw_h_tri(r, x, y, w, h, 24, 24, 26, 204, 34, 42, 238, 194, 44);
            break;
        case 1: // República Soviética de Baviera (rojo consejista con rombo bávaro)
            fill_rect(r, x, y, w, h, 186, 24, 30);
            fill_rect(r, x, y, w, std::max(2, h / 4), 242, 242, 240);
            fill_rect(r, x + w / 2 - std::max(2, w / 8), y + h / 2 - std::max(2, h / 6),
                      std::max(4, w / 4), std::max(4, h / 3), 58, 146, 208);
            break;
        case 2: // Territorio del Sarre (azul / blanco / negro)
            draw_h_tri(r, x, y, w, h, 26, 62, 146, 242, 242, 240, 22, 22, 24);
            break;
        case 3: // Ciudad Libre de Danzig (rojo con dos cruces blancas y corona)
            fill_rect(r, x, y, w, h, 192, 26, 36);
            fill_rect(r, x + w / 4, y + h / 2 - 1, std::max(2, w / 8), 2, 246, 244, 238);
            fill_rect(r, x + w / 4 + std::max(1, w / 16) - 1, y + h / 2 - 3, 2, 6, 246, 244, 238);
            fill_rect(r, x + w / 4, y + h / 6, std::max(3, w / 7), std::max(2, h / 6), 236, 194, 52);
            break;
        case 4: // República de Austria (rojo / blanco / rojo)
            draw_h_tri(r, x, y, w, h, 198, 32, 38, 244, 244, 240, 198, 32, 38);
            break;
        case 5: // Checoslovaquia (blanco / rojo con cuña azul)
            fill_rect(r, x, y, w, h / 2, 244, 244, 240);
            fill_rect(r, x, y + h / 2, w, h - h / 2, 204, 34, 42);
            for (int dy = 0; dy < h; ++dy) {
                const int tri_w = ((h / 2) - std::abs(dy - h / 2)) * w / std::max(1, h);
                if (tri_w > 0) fill_rect(r, x, y + dy, tri_w, 1, 24, 62, 138);
            }
            break;
        case 6: // Reino de Hungría (rojo / blanco / verde)
            draw_h_tri(r, x, y, w, h, 198, 34, 40, 244, 244, 240, 52, 134, 70);
            break;
        case 7: // Segunda República Polaca (blanco / rojo)
            fill_rect(r, x, y, w, h / 2, 244, 244, 242);
            fill_rect(r, x, y + h / 2, w, h - h / 2, 206, 34, 48);
            break;
        case 8: // Rusia Soviética RSFSR (rojo carmesí con estrella/emblema dorado)
            fill_rect(r, x, y, w, h, 184, 24, 28);
            fill_rect(r, x + 2, y + 2, std::max(4, w / 3), std::max(3, h / 3), 236, 192, 54);
            fill_rect(r, x + 3, y + 3, std::max(2, w / 3 - 2), std::max(1, h / 3 - 2), 184, 24, 28);
            break;
        case 9: // Ingria del Norte (amarillo con cruz azul bordeada de rojo)
            draw_nordic_cross(r, x, y, w, h, 236, 198, 52, 34, 88, 168, true, 198, 34, 40);
            break;
        case 10: // Estonia (azul / negro / blanco)
            draw_h_tri(r, x, y, w, h, 38, 114, 198, 22, 22, 26, 244, 244, 242);
            break;
        case 11: // Lituania (amarillo / verde / rojo)
            draw_h_tri(r, x, y, w, h, 240, 194, 46, 38, 126, 72, 194, 40, 44);
            break;
        case 12: // Bielorrusia (blanco / rojo / blanco)
            draw_h_tri(r, x, y, w, h, 244, 244, 242, 204, 38, 44, 244, 244, 242);
            break;
        case 13: // Ucrania (azul / amarillo)
            fill_rect(r, x, y, w, h / 2, 28, 96, 184);
            fill_rect(r, x, y + h / 2, w, h - h / 2, 242, 206, 46);
            break;
        case 14: // Majnovia (negro con emblema crema)
            fill_rect(r, x, y, w, h, 22, 22, 26);
            draw_cross(236, 230, 212);
            break;
        case 15: // Crimea (azul celeste con tamga dorada)
            fill_rect(r, x, y, w, h, 56, 146, 204);
            fill_rect(r, x + 2, y + 2, std::max(4, w / 5), std::max(4, h / 3), 238, 196, 52);
            break;
        case 16: // Kubán y Don (azul / frambuesa / verde)
            draw_h_tri(r, x, y, w, h, 34, 88, 168, 176, 42, 92, 48, 134, 68);
            break;
        case 17: // Georgia (carmesí con cantón negro-blanco)
            fill_rect(r, x, y, w, h, 146, 28, 42);
            fill_rect(r, x, y, w / 3, h / 4, 24, 24, 26);
            fill_rect(r, x, y + h / 4, w / 3, h / 4, 244, 244, 240);
            break;
        case 18: // Finlandia (blanco con cruz nórdica azul)
            draw_nordic_cross(r, x, y, w, h, 244, 244, 242, 28, 76, 152);
            break;
        case 19: // Imperio Otomano
            fill_rect(r, x, y, w, h, 192, 22, 32);
            draw_crescent_star(r, x + (w * 42) / 100, y + h / 2, std::max(3, h / 4), 246, 244, 240, 192, 22, 32);
            break;
        case 20: // Gran Asamblea Nacional (Ankara)
            fill_rect(r, x, y, w, h, 184, 30, 34);
            draw_crescent_star(r, x + (w * 40) / 100, y + h / 2, std::max(3, h / 4), 242, 206, 78, 184, 30, 34);
            break;
        case 21: // Francia
            draw_v_tri(r, x, y, w, h, 24, 58, 146, 242, 242, 240, 204, 34, 42);
            break;
        case 22: // Reino Unido
            draw_union_jack(r, x, y, w, h);
            break;
        case 23: // República de Irlanda (verde / blanco / naranja)
            draw_v_tri(r, x, y, w, h, 30, 144, 72, 244, 244, 242, 236, 134, 42);
            break;
        case 24: // Reino de Italia
            draw_v_tri(r, x, y, w, h, 34, 136, 68, 242, 242, 240, 204, 38, 44);
            break;
        case 25: // Estado Libre de Fiume (azul marino / oro / burdeos)
            draw_h_tri(r, x, y, w, h, 24, 36, 86, 224, 184, 54, 142, 28, 42);
            break;
        case 26: { // España
            const int b = std::max(2, h / 4);
            fill_rect(r, x, y, w, b, 196, 26, 36);
            fill_rect(r, x, y + b, w, h - 2 * b, 238, 196, 34);
            fill_rect(r, x, y + h - b, w, b, 196, 26, 36);
            break;
        }
        case 27: // República Portuguesa (verde / rojo con escudo dorado)
            fill_rect(r, x, y, (w * 40) / 100, h, 28, 118, 56);
            fill_rect(r, x + (w * 40) / 100, y, w - (w * 40) / 100, h, 204, 32, 38);
            fill_rect(r, x + (w * 40) / 100 - std::max(2, h / 6), y + h / 2 - std::max(2, h / 6),
                      std::max(4, h / 3), std::max(4, h / 3), 236, 196, 52);
            break;
        case 28: // Bélgica
            draw_v_tri(r, x, y, w, h, 24, 24, 26, 240, 204, 46, 204, 34, 42);
            break;
        case 29: // Países Bajos
            draw_h_tri(r, x, y, w, h, 194, 34, 42, 244, 244, 240, 32, 74, 152);
            break;
        case 30: // Luxemburgo
            draw_h_tri(r, x, y, w, h, 206, 40, 46, 244, 244, 240, 62, 164, 218);
            break;
        case 31: // Suiza
            fill_rect(r, x, y, w, h, 204, 28, 34);
            draw_cross(246, 246, 244);
            break;
        case 32: // Dinamarca
            draw_nordic_cross(r, x, y, w, h, 198, 28, 38, 246, 246, 244);
            break;
        case 33: // Noruega
            draw_nordic_cross(r, x, y, w, h, 192, 26, 42, 20, 48, 122, true, 246, 246, 244);
            break;
        case 34: // Suecia
            draw_nordic_cross(r, x, y, w, h, 24, 96, 174, 244, 204, 38);
            break;
        case 35: // Reino de Yugoslavia (SCS: azul / blanco / rojo)
            draw_h_tri(r, x, y, w, h, 26, 62, 148, 244, 244, 240, 198, 34, 42);
            break;
        case 36: // Rumanía
            draw_v_tri(r, x, y, w, h, 26, 56, 146, 242, 206, 46, 204, 36, 42);
            break;
        case 37: // Grecia
            fill_rect(r, x, y, w, h, 24, 88, 174);
            fill_rect(r, x, y + (h - std::max(2, h / 5)) / 2, w, std::max(2, h / 5), 246, 246, 244);
            fill_rect(r, x + (w - std::max(2, h / 5)) / 2, y, std::max(2, h / 5), h, 246, 246, 244);
            break;
        case 38: // Bulgaria
            draw_h_tri(r, x, y, w, h, 244, 244, 242, 34, 138, 92, 208, 38, 44);
            break;
        case 39: // Albania (rojo con águila negra)
            fill_rect(r, x, y, w, h, 186, 28, 34);
            fill_rect(r, x + w / 2 - std::max(2, w / 8), y + h / 2 - std::max(2, h / 5),
                      std::max(4, w / 4), std::max(4, (h * 2) / 5), 24, 24, 26);
            break;
        // --- ANTIGUAS COLONIAS Y PROTECTORADOS INDEPENDIENTES CON BANDERAS TEMATIZADAS ---
        case 40: // República de Argelia (tricolor invertida rojo-verde-azul + estrella blanca)
            draw_v_tri(r, x, y, w, h, 198, 36, 42, 36, 134, 68, 28, 66, 148);
            fill_rect(r, x + w / 2 - 2, y + h / 2 - 2, 4, 4, 246, 246, 242);
            break;
        case 41: { // República de Túnez (tricolor francesa invertida rojo-blanco-azul + cruz blanca en escudo rojo)
            draw_v_tri(r, x, y, w, h, 204, 34, 42, 244, 244, 240, 24, 58, 146);
            const int sw = std::max(5, std::min(w / 3 - 2, (h * 52) / 100));
            const int sh = std::max(5, (h * 52) / 100);
            const int sx = x + (w - sw) / 2;
            const int sy = y + (h - sh) / 2;
            fill_rect(r, sx, sy, sw, sh, 204, 34, 42);
            const int cw = std::max(1, sw / 4);
            const int ch_arm = std::max(1, sh / 4);
            const int pad = std::max(1, std::min(sw, sh) / 6);
            fill_rect(r, sx + pad, y + (h - ch_arm) / 2, std::max(1, sw - 2 * pad), ch_arm, 246, 246, 244);
            fill_rect(r, x + (w - cw) / 2, sy + pad, cw, std::max(1, sh - 2 * pad), 246, 246, 244);
            break;
        }
        case 42: // Sultanato de Marruecos (carmesí con sello verde y borde dorado)
            fill_rect(r, x, y, w, h, 168, 24, 34);
            fill_rect(r, x + 2, y + 2, std::max(1, w - 4), 1, 224, 186, 62);
            fill_rect(r, x + 2, y + h - 3, std::max(1, w - 4), 1, 224, 186, 62);
            draw_cross(38, 136, 68);
            break;
        case 43: // Reino de Egipto (verde con media luna y 3 estrellas blancas)
            fill_rect(r, x, y, w, h, 26, 122, 62);
            draw_crescent_star(r, x + (w * 42) / 100, y + h / 2, std::max(3, h / 4), 246, 246, 242, 26, 122, 62);
            break;
        case 44: // República de Chipre (colores británicos invertidos: blanco + cruz azul + franja cobriza)
            fill_rect(r, x, y, w, h, 244, 242, 236);
            draw_cross(28, 76, 164);
            fill_rect(r, x + 2, y + h - std::max(2, h / 5), std::max(2, w - 4), std::max(2, h / 6), 192, 112, 42);
            break;
        case 45: // Estado Libre de Malta (rojo-blanco invertido con cruz dorada)
            fill_rect(r, x, y, w / 2, h, 198, 28, 36);
            fill_rect(r, x + w / 2, y, w - w / 2, h, 244, 244, 240);
            draw_cross(228, 188, 52);
            break;
        case 46: // República Tripolitana (celeste con franja/emblema verde y blanco)
            fill_rect(r, x, y, w, h, 42, 146, 198);
            fill_rect(r, x + w / 2 - std::max(2, w / 10), y + h / 4, std::max(4, w / 5), h / 2, 34, 134, 62);
            fill_rect(r, x + w / 2 - 1, y + h / 2 - 1, 2, 2, 246, 246, 242);
            break;
        case 47: // Emirato de Cirenaica (negro sanusí con media luna y estrella blanca)
            fill_rect(r, x, y, w, h, 22, 24, 28);
            draw_crescent_star(r, x + (w * 42) / 100, y + h / 2, std::max(3, h / 4), 246, 246, 242, 22, 24, 28);
            break;
        case 48: // Reino Árabe de Siria (negro / blanco / verde + triángulo rojo)
            draw_h_tri(r, x, y, w, h, 24, 24, 26, 244, 244, 240, 34, 128, 62);
            fill_rect(r, x, y, std::max(4, w / 3), h, 198, 32, 38);
            fill_rect(r, x + std::max(2, w / 8), y + h / 2 - 1, 3, 3, 246, 246, 242);
            break;
        case 49: // Estado de Irak (negro / blanco / verde + banda roja)
            draw_h_tri(r, x, y, w, h, 24, 24, 26, 244, 244, 240, 34, 128, 62);
            fill_rect(r, x, y, std::max(3, w / 4), h, 188, 32, 38);
            break;
        case 50: // República de Palestina (negro / blanco / verde + chevron rojo)
            draw_h_tri(r, x, y, w, h, 24, 24, 26, 244, 244, 240, 34, 128, 62);
            for (int dy = 0; dy < h; ++dy) {
                const int tri_w = ((h / 2) - std::abs(dy - h / 2)) * w / std::max(1, h);
                if (tri_w > 0) fill_rect(r, x, y + dy, tri_w, 1, 198, 32, 38);
            }
            break;
        case 51: // República del Sinaí (arena dorada / azul mar Rojo / carmesí)
            draw_h_tri(r, x, y, w, h, 224, 192, 92, 34, 106, 178, 176, 46, 44);
            fill_rect(r, x + w / 2 - 1, y + h / 2 - 1, 3, 3, 246, 246, 242);
            break;
        case 52: // Reino del Hiyaz (negro / verde / blanco + triángulo carmesí)
            draw_h_tri(r, x, y, w, h, 24, 24, 26, 34, 128, 62, 244, 244, 240);
            for (int dy = 0; dy < h; ++dy) {
                const int tri_w = ((h / 2) - std::abs(dy - h / 2)) * w / std::max(1, h);
                if (tri_w > 0) fill_rect(r, x, y + dy, tri_w, 1, 176, 24, 34);
            }
            break;
        case 53: // Territorio de Memel (blanco / negro con franja dorada)
            fill_rect(r, x, y, w, h / 2, 242, 240, 234);
            fill_rect(r, x, y + h / 2, w, h - h / 2, 28, 28, 32);
            fill_rect(r, x, y, std::max(4, w / 4), h, 218, 182, 56);
            break;
        case 54: // Estado Libre de Tracia (terracota con cruz dorada)
            fill_rect(r, x, y, w, h, 168, 68, 42);
            draw_cross(238, 198, 56);
            break;
        default:
            fill_rect(r, x, y, w, h, 96, 108, 116);
            break;
    }

    SDL_SetRenderDrawColor(r, 20, 22, 24, 255);
    const SDL_Rect border{x, y, w, h};
    SDL_RenderDrawRect(r, &border);
}

/// Dibuja la bandera correcta para cualquier nación del escenario activo (1908 o 1920).
inline void draw_flag_for_scenario(
    SDL_Renderer* r,
    int x,
    int y,
    int w,
    int h,
    const world::WorldMap& world,
    std::uint32_t nation_idx,
    bool is_1920) noexcept {
    if (!is_1920) {
        draw_flag_1908_raw(r, x, y, w, h, nation_idx);
        return;
    }
    std::uint32_t def_id = nation_idx;
    if (nation_idx < world.nations.size()) {
        if (const auto* def = politics::find_1920_def_by_name(world.nations[nation_idx].name)) {
            def_id = def->id;
        }
    }
    draw_flag_1920_by_def(r, x, y, w, h, def_id);
}

inline const world::WorldMap*& active_flag_world_1920() noexcept {
    static const world::WorldMap* ptr = nullptr;
    return ptr;
}

inline void draw_flag_override_1920_cb(
    SDL_Renderer* r,
    int x,
    int y,
    int w,
    int h,
    std::uint32_t nation_idx) noexcept {
    const world::WorldMap* world = active_flag_world_1920();
    if (world == nullptr) {
        draw_flag_1908_raw(r, x, y, w, h, nation_idx);
        return;
    }
    draw_flag_for_scenario(r, x, y, w, h, *world, nation_idx, true);
}

/// Sincroniza el gancho global de banderas para que todos los paneles (mercado, diplomacia,
/// coaliciones, combate, economía, inteligencia, generales, etc.) muestren las banderas de 1920.
inline void sync_global_flag_override(const world::WorldMap* world, bool is_1920) noexcept {
    if (is_1920 && world != nullptr) {
        active_flag_world_1920() = world;
        active_flag_override() = &draw_flag_override_1920_cb;
    } else {
        active_flag_world_1920() = nullptr;
        active_flag_override() = nullptr;
    }
}

} // namespace engine::runtime

#endif // ENGINE_RUNTIME_FLAGS_1920_HPP
