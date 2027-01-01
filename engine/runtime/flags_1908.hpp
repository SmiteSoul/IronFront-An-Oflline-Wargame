#ifndef ENGINE_RUNTIME_FLAGS_1908_HPP
#define ENGINE_RUNTIME_FLAGS_1908_HPP

#include <SDL.h>

#include <algorithm>
#include <cstdint>

namespace engine::runtime {

struct FactionInfo1908 {
    const char* capital;
    const char* status_es;
    const char* difficulty_es;
    const char* summary_es;
    bool is_major;
};

inline FactionInfo1908 get_faction_info_1908(std::uint32_t idx) noexcept {
    static constexpr FactionInfo1908 kInfo[30] = {
        {"Berlín", "Imperio federal", "MEDIA",
         "Potencia industrial central: Ruhr, Silesia y Lorena aportan carbón y hierro masivos. Riesgo de guerra en dos frentes.", true},
        {"Viena / Budapest", "Imperio dual", "DIFÍCIL",
         "Monarquía multinacional extensa con grano húngaro, acero bohemio y petróleo de Galicia. Fronteras sensibles en los Balcanes.", true},
        {"San Petersburgo", "Imperio", "MEDIA",
         "Enorme masa humana, grano de Ucrania y el petróleo de Bakú. Requiere tiempo para industrializar ferrocarriles.", true},
        {"Constantinopla", "Imperio", "DIFÍCIL",
         "Conserva Rumelia, Anatolia y Levante en 1908. Potencial petrolero en Mesopotamia, pero fronteras extensas y frágiles.", true},
        {"París", "República", "FÁCIL",
         "Economía equilibrada con hierro de Lorena, carbón del norte y gran peso colonial en el norte de África.", true},
        {"Londres", "Monarquía", "FÁCIL",
         "Dominio naval absoluto y gigantesco output de carbón e hierro en Gran Bretaña. Controla Irlanda, Egipto, Chipre y Malta.", true},
        {"Roma", "Monarquía", "MEDIA",
         "Norte industrial en Piamonte-Lombardía y fértil valle del Po. Excelente posición central en el Mediterráneo.", true},
        {"Madrid", "Monarquía", "MEDIA",
         "Rico en hierro vizcaíno, carbón asturiano y cereal castellano. Ideal para crecer con calma antes de 1914.", false},
        {"Lisboa", "Monarquía", "DIFÍCIL",
         "Reino atlántico en vísperas de grandes cambios internos. Economía costera apoyada en madera y pesca.", false},
        {"Bruselas", "Monarquía", "DIFÍCIL",
         "Pequeña pero potentísima en carbón y acero valón. Posición delicada entre Francia y el Imperio alemán.", false},
        {"Ámsterdam", "Monarquía", "MEDIA",
         "Centro comercial y marítimo de primer nivel. Buena economía fiscal y acceso directo al Mar del Norte.", false},
        {"Luxemburgo", "Gran Ducado", "MUY DIFÍCIL",
         "Enclave siderúrgico clave encajado entre Alemania, Francia y Bélgica.", false},
        {"Berna", "Confederación", "MEDIA",
         "Defensa alpina excepcional y banca estable. Neutralidad tradicional en el corazón de Europa.", false},
        {"Copenhague", "Monarquía", "DIFÍCIL",
         "Controla la entrada al mar Báltico. Agricultura sólida y economía marítima.", false},
        {"Christiania", "Monarquía", "MEDIA",
         "Independiente desde 1905. Economía costera pesquera y forestal protegida por el relieve nórdico.", false},
        {"Estocolmo", "Monarquía", "FÁCIL",
         "Gigante exportador de hierro de alta ley en Kiruna y bosques infinitos en Norrland.", false},
        {"Helsinki", "Gran Ducado autónomo", "DIFÍCIL",
         "Autónomo dentro del Imperio ruso. Abundante madera y frontera estratégica en el Báltico.", false},
        {"Belgrado", "Monarquía", "DIFÍCIL",
         "Fronteras previas a las guerras balcánicas. Fuerte espíritu defensivo frente a Austria-Hungría y los otomanos.", false},
        {"Bucarest", "Monarquía", "MEDIA",
         "Joya energética balcánica: los campos petrolíferos de Ploiești y el grano de Valaquia.", false},
        {"Cetiña", "Principado", "MUY DIFÍCIL",
         "Pequeño principado montañoso adriático en la frontera otomana.", false},
        {"Atenas", "Monarquía", "DIFÍCIL",
         "Potencia marítima del Egeo con fronteras previas a 1912. Gran importancia de rutas navales.", false},
        {"Sofía", "Principado autónomo", "MEDIA",
         "Tributario otomano en enero de 1908, al borde de su plena independencia. Buen equilibrio agrícola.", false},
        {"Sarajevo", "Territorio ocupado", "DIFÍCIL",
         "Bajo ocupación austrohúngara desde 1878. Madera y hierro en terreno montañoso difícil.", false},
        {"Argel", "Colonia francesa", "MEDIA",
         "Base mediterránea con grano fértil e hierro en Orán bajo administración francesa.", false},
        {"Túnez", "Protectorado", "DIFÍCIL",
         "Puente estratégico entre el Mediterráneo occidental y oriental.", false},
        {"Fez", "Sultanato", "DIFÍCIL",
         "Independiente en enero de 1908, antes de los protectorados de 1912. Territorio montañoso.", false},
        {"El Cairo", "Territorio ocupado", "MEDIA",
         "Granero del Nilo y llave del comercio entre el Mediterráneo y el Índico bajo ocupación británica.", false},
        {"Nicosia", "Territorio adm.", "MUY DIFÍCIL",
         "Isla estratégica en el Levante con mineral metálico y base naval.", false},
        {"La Canea", "Estado autónomo", "MUY DIFÍCIL",
         "Estado autónomo desde 1898 bajo soberanía nominal otomana.", false},
        {"La Valeta", "Colonia británica", "MUY DIFÍCIL",
         "Fortaleza naval clave en el centro del Mediterráneo.", false},
    };
    return (idx < 30U) ? kInfo[idx] : FactionInfo1908{"—", "Independiente", "MEDIA", "Entidad histórica de 1908.", false};
}

namespace flag_detail {

inline void fill_rect(SDL_Renderer* r, int x, int y, int w, int h, Uint8 cr, Uint8 cg, Uint8 cb) noexcept {
    SDL_SetRenderDrawColor(r, cr, cg, cb, 255);
    const SDL_Rect rc{x, y, w, h};
    SDL_RenderFillRect(r, &rc);
}

inline void draw_h_tri(SDL_Renderer* r, int x, int y, int w, int h,
                       Uint8 r1, Uint8 g1, Uint8 b1,
                       Uint8 r2, Uint8 g2, Uint8 b2,
                       Uint8 r3, Uint8 g3, Uint8 b3) noexcept {
    const int h1 = h / 3;
    const int h2 = h / 3;
    const int h3 = h - h1 - h2;
    fill_rect(r, x, y, w, h1, r1, g1, b1);
    fill_rect(r, x, y + h1, w, h2, r2, g2, b2);
    fill_rect(r, x, y + h1 + h2, w, h3, r3, g3, b3);
}

inline void draw_v_tri(SDL_Renderer* r, int x, int y, int w, int h,
                       Uint8 r1, Uint8 g1, Uint8 b1,
                       Uint8 r2, Uint8 g2, Uint8 b2,
                       Uint8 r3, Uint8 g3, Uint8 b3) noexcept {
    const int w1 = w / 3;
    const int w2 = w / 3;
    const int w3 = w - w1 - w2;
    fill_rect(r, x, y, w1, h, r1, g1, b1);
    fill_rect(r, x + w1, y, w2, h, r2, g2, b2);
    fill_rect(r, x + w1 + w2, y, w3, h, r3, g3, b3);
}

inline void draw_nordic_cross(SDL_Renderer* r, int x, int y, int w, int h,
                              Uint8 br, Uint8 bg, Uint8 bb,
                              Uint8 cr, Uint8 cg, Uint8 cb,
                              bool fimbriated = false,
                              Uint8 fr = 240, Uint8 fg = 240, Uint8 fb = 240) noexcept {
    fill_rect(r, x, y, w, h, br, bg, bb);
    const int cx = x + (w * 34) / 100;
    const int cy = y + h / 2;
    const int cw = std::max(2, h / 5);
    if (fimbriated) {
        fill_rect(r, x, cy - cw, w, cw * 2, fr, fg, fb);
        fill_rect(r, cx - cw, y, cw * 2, h, fr, fg, fb);
    }
    const int ih = std::max(2, cw);
    fill_rect(r, x, cy - ih / 2, w, ih, cr, cg, cb);
    fill_rect(r, cx - ih / 2, y, ih, h, cr, cg, cb);
}

inline void draw_union_jack(SDL_Renderer* r, int x, int y, int w, int h) noexcept {
    fill_rect(r, x, y, w, h, 18, 42, 114);
    // Diagonal white & red saltire
    SDL_SetRenderDrawColor(r, 238, 238, 238, 255);
    for (int d = -1; d <= 1; ++d) {
        SDL_RenderDrawLine(r, x, y + d, x + w - 1, y + h - 1 + d);
        SDL_RenderDrawLine(r, x, y + h - 1 + d, x + w - 1, y + d);
    }
    SDL_SetRenderDrawColor(r, 198, 26, 40, 255);
    SDL_RenderDrawLine(r, x, y, x + w - 1, y + h - 1);
    SDL_RenderDrawLine(r, x, y + h - 1, x + w - 1, y);
    // Central white & red cross
    const int wy = std::max(4, h / 3);
    const int wx = std::max(4, w / 5);
    fill_rect(r, x, y + (h - wy) / 2, w, wy, 240, 240, 240);
    fill_rect(r, x + (w - wx) / 2, y, wx, h, 240, 240, 240);
    const int ry = std::max(2, h / 5);
    const int rx = std::max(2, w / 8);
    fill_rect(r, x, y + (h - ry) / 2, w, ry, 200, 24, 38);
    fill_rect(r, x + (w - rx) / 2, y, rx, h, 200, 24, 38);
}

inline void draw_crescent_star(SDL_Renderer* r, int cx, int cy, int rad,
                               Uint8 fr, Uint8 fg, Uint8 fb,
                               Uint8 br, Uint8 bg, Uint8 bb) noexcept {
    // Crisp pixel-art crescent + star
    for (int dy = -rad; dy <= rad; ++dy) {
        for (int dx = -rad; dx <= rad; ++dx) {
            if (dx * dx + dy * dy <= rad * rad) {
                const int ox = dx - std::max(1, rad / 3);
                if (ox * ox + dy * dy > (rad - 1) * (rad - 1)) {
                    SDL_SetRenderDrawColor(r, fr, fg, fb, 255);
                    SDL_RenderDrawPoint(r, cx + dx, cy + dy);
                } else {
                    SDL_SetRenderDrawColor(r, br, bg, bb, 255);
                    SDL_RenderDrawPoint(r, cx + dx, cy + dy);
                }
            }
        }
    }
    const int sx = cx + rad + std::max(1, rad / 3);
    fill_rect(r, sx - 1, cy - 1, 3, 3, fr, fg, fb);
}

} // namespace flag_detail

/// Gancho opcional para redirigir draw_flag_1908 al escenario activo (p. ej. 1920).
using FlagOverrideFn = void (*)(SDL_Renderer*, int, int, int, int, std::uint32_t) noexcept;

inline FlagOverrideFn& active_flag_override() noexcept {
    static FlagOverrideFn fn = nullptr;
    return fn;
}

/// Renderiza banderas históricas auténticas de 1908 mediante primitivas SDL2 nítidas.
inline void draw_flag_1908_raw(SDL_Renderer* r, int x, int y, int w, int h, std::uint32_t nation_idx) noexcept {
    if (r == nullptr || w <= 2 || h <= 2) return;
    using namespace flag_detail;

    switch (nation_idx) {
        case 0: // Imperio alemán (negro / blanco / rojo)
            draw_h_tri(r, x, y, w, h, 22, 22, 24, 240, 240, 238, 198, 28, 34);
            break;
        case 1: { // Imperio austrohúngaro (pabellón dual rojo-blanco-rojo / rojo-blanco-verde)
            const int h1 = h / 3;
            const int h2 = h / 3;
            const int h3 = h - h1 - h2;
            const int hw = w / 2;
            fill_rect(r, x, y, w, h1, 198, 34, 34);
            fill_rect(r, x, y + h1, w, h2, 240, 238, 232);
            fill_rect(r, x, y + h1 + h2, hw, h3, 198, 34, 34);
            fill_rect(r, x + hw, y + h1 + h2, w - hw, h3, 46, 134, 68);
            // Escudo izquierdo (Austria) y derecho (Hungría)
            const int sw = std::max(4, w / 6);
            const int sh = std::max(6, (h * 44) / 100);
            const int sy = y + (h - sh) / 2;
            fill_rect(r, x + w / 4 - sw / 2, sy, sw, sh, 200, 34, 34);
            fill_rect(r, x + w / 4 - sw / 2, sy + sh / 3, sw, std::max(2, sh / 3), 242, 242, 236);
            fill_rect(r, x + (w * 3) / 4 - sw / 2, sy, sw, sh, 198, 34, 34);
            fill_rect(r, x + (w * 3) / 4 - sw / 2, sy + sh / 3, sw, std::max(2, sh / 3), 242, 242, 236);
            fill_rect(r, x + (w * 3) / 4 - sw / 2, sy + (sh * 2) / 3, sw, sh - (sh * 2) / 3, 46, 134, 68);
            break;
        }
        case 2: // Imperio ruso (blanco / azul / rojo)
            draw_h_tri(r, x, y, w, h, 242, 242, 240, 28, 72, 168, 204, 34, 38);
            break;
        case 3: // Imperio otomano (carmesí con media luna y estrella)
            fill_rect(r, x, y, w, h, 196, 22, 32);
            draw_crescent_star(r, x + (w * 42) / 100, y + h / 2, std::max(3, h / 4), 246, 244, 240, 196, 22, 32);
            break;
        case 4: // República francesa
            draw_v_tri(r, x, y, w, h, 24, 58, 146, 242, 242, 240, 204, 34, 42);
            break;
        case 5: // Reino Unido
            draw_union_jack(r, x, y, w, h);
            break;
        case 6: { // Reino de Italia (tricolor con escudo de Saboya)
            draw_v_tri(r, x, y, w, h, 34, 136, 68, 242, 242, 240, 204, 38, 44);
            const int sw = std::max(4, w / 6);
            const int sh = std::max(5, h / 3);
            const int sx = x + (w - sw) / 2;
            const int sy = y + (h - sh) / 2;
            fill_rect(r, sx, sy, sw, sh, 202, 32, 38);
            fill_rect(r, sx, sy + sh / 2, sw, 1, 244, 244, 240);
            fill_rect(r, sx + sw / 2, sy, 1, sh, 244, 244, 240);
            break;
        }
        case 7: { // Reino de España (rojigualda 1:2:1 con escudo)
            const int b = std::max(2, h / 4);
            fill_rect(r, x, y, w, b, 196, 26, 36);
            fill_rect(r, x, y + b, w, h - 2 * b, 238, 196, 34);
            fill_rect(r, x, y + h - b, w, b, 196, 26, 36);
            const int ew = std::max(3, w / 9);
            const int eh = std::max(4, h / 3);
            fill_rect(r, x + w / 4 - ew / 2, y + (h - eh) / 2, ew, eh, 190, 42, 42);
            fill_rect(r, x + w / 4 - ew / 2 + 1, y + (h - eh) / 2 + 1, std::max(1, ew - 2), std::max(1, eh - 2), 232, 186, 56);
            break;
        }
        case 8: { // Reino de Portugal (BANDERA MONÁRQUICA DE 1908: azul y blanco!)
            const int hw = w / 2;
            fill_rect(r, x, y, hw, h, 24, 72, 166);
            fill_rect(r, x + hw, y, w - hw, h, 244, 244, 242);
            const int ew = std::max(5, w / 4);
            const int eh = std::max(6, (h * 45) / 100);
            fill_rect(r, x + hw - ew / 2, y + (h - eh) / 2, ew, eh, 214, 174, 48);
            fill_rect(r, x + hw - ew / 2 + 1, y + (h - eh) / 2 + 1, std::max(2, ew - 2), std::max(2, eh - 2), 192, 32, 38);
            break;
        }
        case 9: // Bélgica
            draw_v_tri(r, x, y, w, h, 24, 24, 26, 240, 204, 46, 204, 34, 42);
            break;
        case 10: // Países Bajos
            draw_h_tri(r, x, y, w, h, 194, 34, 42, 244, 244, 240, 32, 74, 152);
            break;
        case 11: // Luxemburgo
            draw_h_tri(r, x, y, w, h, 206, 40, 46, 244, 244, 240, 62, 164, 218);
            break;
        case 12: { // Suiza
            fill_rect(r, x, y, w, h, 204, 28, 34);
            const int th = std::max(2, h / 4);
            const int arm = std::max(6, (h * 62) / 100);
            fill_rect(r, x + (w - arm) / 2, y + (h - th) / 2, arm, th, 246, 246, 244);
            fill_rect(r, x + (w - th) / 2, y + (h - arm) / 2, th, arm, 246, 246, 244);
            break;
        }
        case 13: // Dinamarca
            draw_nordic_cross(r, x, y, w, h, 198, 28, 38, 246, 246, 244);
            break;
        case 14: // Noruega
            draw_nordic_cross(r, x, y, w, h, 192, 26, 42, 20, 48, 122, true, 246, 246, 244);
            break;
        case 15: // Suecia
            draw_nordic_cross(r, x, y, w, h, 24, 96, 174, 244, 204, 38);
            break;
        case 16: { // Gran Ducado de Finlandia (autónomo dentro de Rusia en 1908)
            draw_h_tri(r, x, y, w, h, 242, 242, 240, 28, 72, 168, 204, 34, 38);
            const int cw = std::max(6, w / 3);
            const int ch = std::max(5, h / 2);
            fill_rect(r, x, y, cw, ch, 196, 26, 36);
            fill_rect(r, x + cw / 3, y + ch / 4, std::max(2, cw / 3), std::max(2, ch / 2), 232, 188, 52);
            break;
        }
        case 17: // Reino de Serbia (rojo / azul / blanco)
            draw_h_tri(r, x, y, w, h, 198, 36, 42, 32, 68, 148, 244, 244, 240);
            fill_rect(r, x + w / 4, y + h / 3, std::max(3, w / 8), std::max(4, h / 3), 232, 192, 64);
            break;
        case 18: // Reino de Rumanía
            draw_v_tri(r, x, y, w, h, 26, 56, 146, 242, 206, 46, 204, 36, 42);
            break;
        case 19: // Principado de Montenegro
            draw_h_tri(r, x, y, w, h, 198, 36, 42, 64, 134, 202, 244, 244, 240);
            fill_rect(r, x + w / 2 - 2, y + h / 2 - 2, 4, 4, 224, 184, 54);
            break;
        case 20: { // Reino de Grecia (azul con cruz blanca)
            fill_rect(r, x, y, w, h, 24, 88, 174);
            const int t = std::max(2, h / 5);
            fill_rect(r, x, y + (h - t) / 2, w, t, 246, 246, 244);
            fill_rect(r, x + (w - t) / 2, y, t, h, 246, 246, 244);
            break;
        }
        case 21: // Principado de Bulgaria
            draw_h_tri(r, x, y, w, h, 244, 244, 242, 34, 138, 92, 208, 38, 44);
            break;
        case 22: // Bosnia y Herzegovina (1878-1908: oro y rojo)
            fill_rect(r, x, y, w, h / 2, 232, 190, 44);
            fill_rect(r, x, y + h / 2, w, h - h / 2, 198, 32, 38);
            break;
        case 23: // Argelia francesa
            draw_v_tri(r, x, y, w, h, 24, 58, 146, 242, 242, 240, 204, 34, 42);
            fill_rect(r, x + w / 2 - 2, y + h / 2 - 2, 4, 4, 198, 36, 42);
            break;
        case 24: { // Protectorado de Túnez
            fill_rect(r, x, y, w, h, 204, 24, 34);
            const int dw = std::max(5, h / 2);
            fill_rect(r, x + (w - dw) / 2 + 2, y + (h - dw) / 2, dw, dw, 246, 246, 244);
            draw_crescent_star(r, x + w / 2 + 1, y + h / 2, std::max(2, dw / 3), 204, 24, 34, 246, 246, 244);
            draw_v_tri(r, x, y, std::max(6, w / 3), std::max(5, (h * 45) / 100), 24, 58, 146, 242, 242, 240, 204, 34, 42);
            break;
        }
        case 25: // Sultanato de Marruecos (1908: carmesí alauita liso con borde fino dorado; pentagrama desde 1915)
            fill_rect(r, x, y, w, h, 168, 22, 32);
            SDL_SetRenderDrawColor(r, 212, 174, 72, 255);
            {
                const SDL_Rect inner{x + 2, y + 2, std::max(1, w - 4), std::max(1, h - 4)};
                SDL_RenderDrawRect(r, &inner);
            }
            break;
        case 26: { // Jedivato de Egipto (3 medias lunas y estrellas blancas)
            fill_rect(r, x, y, w, h, 192, 24, 34);
            const int cr = std::max(2, h / 6);
            draw_crescent_star(r, x + (w * 32) / 100, y + (h * 30) / 100, cr, 246, 244, 240, 192, 24, 34);
            draw_crescent_star(r, x + (w * 32) / 100, y + (h * 70) / 100, cr, 246, 244, 240, 192, 24, 34);
            draw_crescent_star(r, x + (w * 64) / 100, y + h / 2, cr, 246, 244, 240, 192, 24, 34);
            break;
        }
        case 27: // Chipre (adm. británica)
            fill_rect(r, x, y, w, h, 20, 48, 122);
            draw_union_jack(r, x, y, w / 2, h / 2);
            fill_rect(r, x + (w * 72) / 100 - 3, y + h / 2 - 3, 6, 6, 242, 238, 224);
            fill_rect(r, x + (w * 72) / 100 - 1, y + h / 2 - 1, 3, 3, 192, 112, 42);
            break;
        case 28: { // Estado de Creta (1898-1913: cruz blanca, cantón rojo con estrella blanca)
            fill_rect(r, x, y, w, h, 24, 88, 174);
            const int t = std::max(2, h / 5);
            fill_rect(r, x, y + (h - t) / 2, w, t, 246, 246, 244);
            fill_rect(r, x + (w - t) / 2, y, t, h, 246, 246, 244);
            fill_rect(r, x, y, (w - t) / 2, (h - t) / 2, 198, 28, 36);
            fill_rect(r, x + (w - t) / 4 - 1, y + (h - t) / 4 - 1, 3, 3, 246, 246, 244);
            break;
        }
        case 29: // Malta (colonia británica)
            fill_rect(r, x, y, w / 2, h, 244, 244, 240);
            fill_rect(r, x + w / 2, y, w - w / 2, h, 198, 28, 36);
            draw_union_jack(r, x, y, std::max(6, w / 3), std::max(4, h / 3));
            break;
        default:
            fill_rect(r, x, y, w, h, 96, 108, 116);
            break;
    }

    // Marco sutil oscuro para alto contraste en menús
    SDL_SetRenderDrawColor(r, 20, 22, 24, 255);
    const SDL_Rect border{x, y, w, h};
    SDL_RenderDrawRect(r, &border);
}

inline void draw_flag_1908(SDL_Renderer* r, int x, int y, int w, int h, std::uint32_t nation_idx) noexcept {
    if (FlagOverrideFn fn = active_flag_override(); fn != nullptr) {
        fn(r, x, y, w, h, nation_idx);
        return;
    }
    draw_flag_1908_raw(r, x, y, w, h, nation_idx);
}

} // namespace engine::runtime

#endif // ENGINE_RUNTIME_FLAGS_1908_HPP
