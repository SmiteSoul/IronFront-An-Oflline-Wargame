#ifndef ENGINE_RUNTIME_MICRO_BADGE_ATLAS_HPP
#define ENGINE_RUNTIME_MICRO_BADGE_ATLAS_HPP

#include <SDL2/SDL.h>

#include <algorithm>
#include <cstdint>
#include <vector>

#include "engine/graphics/types.hpp"
#include "engine/military/military_renderer.hpp"
#include "engine/platform/bitmap_font.hpp"

namespace engine::runtime {

/// Micro-atlas estático en VRAM (< 40 KB totales) para eliminar decenas de miles de
/// SDL_RenderFillRect por fotograma en equipos antiguos (64 MB VRAM / Win7 32-bit / software):
/// - Iconos de unidad 8x8 (~3.6 KB)
/// - Banderas miniatura históricas 1908 de 10x7 para 30 naciones (~8.4 KB)
/// - Glifos bitmap 5x7 + diacríticos españoles (~25.6 KB)
class MicroBadgeAtlas {
public:
    static constexpr int kMiniFlagW = 10;
    static constexpr int kMiniFlagH = 7;
    static constexpr int kMaxFlagNations = 30;
    static constexpr int kUnitIconSize = 8;
    static constexpr int kUnitIconCount = 13;
    static constexpr int kGlyphCellW = 5;
    static constexpr int kGlyphCellH = 10; // 3 px superiores para tildes/virgulilla/diéresis + 7 px glifo
    static constexpr int kGlyphTopPad = 3;
    static constexpr int kGlyphCols = 16;
    static constexpr int kGlyphRows = 8;

    MicroBadgeAtlas() noexcept = default;
    ~MicroBadgeAtlas() noexcept { clear(); }

    MicroBadgeAtlas(const MicroBadgeAtlas&) = delete;
    MicroBadgeAtlas& operator=(const MicroBadgeAtlas&) = delete;

    bool initialize(SDL_Renderer* renderer) noexcept {
        clear();
        if (renderer == nullptr) return false;
        build_unit_icon_atlas(renderer);
        build_mini_flag_atlas(renderer);
        build_glyph_atlas(renderer);
        initialized_ = (unit_icons_tex_ != nullptr || mini_flags_tex_ != nullptr || glyph_tex_ != nullptr);
        return initialized_;
    }

    void clear() noexcept {
        if (unit_icons_tex_ != nullptr) { SDL_DestroyTexture(unit_icons_tex_); unit_icons_tex_ = nullptr; }
        if (mini_flags_tex_ != nullptr) { SDL_DestroyTexture(mini_flags_tex_); mini_flags_tex_ = nullptr; }
        if (glyph_tex_ != nullptr) { SDL_DestroyTexture(glyph_tex_); glyph_tex_ = nullptr; }
        initialized_ = false;
    }

    bool ready() const noexcept { return initialized_; }

    /// Dibuja icono de unidad 8x8 con 1 sola llamada SDL_RenderCopy (fallback a primitivas si no hay textura).
    void draw_unit_icon(
        SDL_Renderer* r,
        military::UnitType type,
        int x,
        int y,
        graphics::Color col,
        int scale = 1) const noexcept {
        if (r == nullptr || scale <= 0) return;
        const int idx = static_cast<int>(type);
        if (unit_icons_tex_ != nullptr && idx >= 0 && idx < kUnitIconCount) {
            SDL_SetTextureColorMod(unit_icons_tex_, col.r, col.g, col.b);
            SDL_SetTextureAlphaMod(unit_icons_tex_, col.a);
            const SDL_Rect src{idx * kUnitIconSize, 0, kUnitIconSize, kUnitIconSize};
            const SDL_Rect dst{x, y, kUnitIconSize * scale, kUnitIconSize * scale};
            SDL_RenderCopy(r, unit_icons_tex_, &src, &dst);
            return;
        }
        military::draw_unit_icon(r, type, x, y, col, scale);
    }

    /// Dibuja bandera histórica miniatura 10x7 en 1 sola llamada SDL_RenderCopy.
    void draw_mini_flag(
        SDL_Renderer* r,
        std::uint8_t nation_idx,
        int x,
        int y,
        bool dimmed = false) const noexcept {
        if (r == nullptr) return;
        if (mini_flags_tex_ != nullptr && nation_idx < kMaxFlagNations) {
            const Uint8 mod = dimmed ? 195U : 255U;
            SDL_SetTextureColorMod(mini_flags_tex_, mod, mod, mod);
            SDL_SetTextureAlphaMod(mini_flags_tex_, 255U);
            const SDL_Rect src{static_cast<int>(nation_idx) * kMiniFlagW, 0, kMiniFlagW, kMiniFlagH};
            const SDL_Rect dst{x, y, kMiniFlagW, kMiniFlagH};
            SDL_RenderCopy(r, mini_flags_tex_, &src, &dst);
            return;
        }
        SDL_SetRenderDrawColor(r, 96, 108, 116, 255);
        const SDL_Rect fallback{x, y, kMiniFlagW, kMiniFlagH};
        SDL_RenderFillRect(r, &fallback);
    }

    /// Dibuja un glifo 5x7 (incluyendo acentos/Ñ/diéresis) con 1 sola llamada SDL_RenderCopy.
    bool draw_glyph(
        SDL_Renderer* r,
        int cx,
        int cy,
        std::uint32_t cp,
        graphics::Color col,
        int scale = 1) const noexcept {
        if (glyph_tex_ == nullptr || r == nullptr || scale <= 0) return false;
        const int slot = codepoint_to_slot(cp);
        if (slot < 0) return false;
        const int gx = (slot % kGlyphCols) * kGlyphCellW;
        const int gy = (slot / kGlyphCols) * kGlyphCellH;
        SDL_SetTextureColorMod(glyph_tex_, col.r, col.g, col.b);
        SDL_SetTextureAlphaMod(glyph_tex_, col.a);
        const SDL_Rect src{gx, gy, kGlyphCellW, kGlyphCellH};
        const SDL_Rect dst{cx, cy - kGlyphTopPad * scale, kGlyphCellW * scale, kGlyphCellH * scale};
        SDL_RenderCopy(r, glyph_tex_, &src, &dst);
        return true;
    }

    // --- Acceso para el renderizado por lotes (UnitRenderBatch): una sola textura
    // por familia (iconos/banderas/glifos) dibujada con SDL_RenderGeometry. ---
    SDL_Texture* unit_icon_texture() const noexcept { return unit_icons_tex_; }
    SDL_Texture* mini_flag_texture() const noexcept { return mini_flags_tex_; }
    SDL_Texture* glyph_texture() const noexcept { return glyph_tex_; }

    bool unit_icon_src_rect(military::UnitType type, SDL_Rect& out) const noexcept {
        const int idx = static_cast<int>(type);
        if (idx < 0 || idx >= kUnitIconCount) return false;
        out = SDL_Rect{idx * kUnitIconSize, 0, kUnitIconSize, kUnitIconSize};
        return true;
    }

    bool mini_flag_src_rect(std::uint8_t nation_idx, SDL_Rect& out) const noexcept {
        if (nation_idx >= kMaxFlagNations) return false;
        out = SDL_Rect{static_cast<int>(nation_idx) * kMiniFlagW, 0, kMiniFlagW, kMiniFlagH};
        return true;
    }

    bool glyph_src_rect(std::uint32_t cp, SDL_Rect& out) const noexcept {
        const int slot = codepoint_to_slot(cp);
        if (slot < 0) return false;
        out = SDL_Rect{(slot % kGlyphCols) * kGlyphCellW, (slot / kGlyphCols) * kGlyphCellH,
                       kGlyphCellW, kGlyphCellH};
        return true;
    }

    /// Fija color/opacidad una vez antes de dibujar una cadena completa (evita cambiar estado por carácter).
    void prepare_glyph_batch(graphics::Color col) const noexcept {
        if (glyph_tex_ == nullptr) return;
        SDL_SetTextureColorMod(glyph_tex_, col.r, col.g, col.b);
        SDL_SetTextureAlphaMod(glyph_tex_, col.a);
    }

    bool draw_glyph_prepared(
        SDL_Renderer* r,
        int cx,
        int cy,
        std::uint32_t cp,
        int scale = 1) const noexcept {
        if (glyph_tex_ == nullptr || r == nullptr || scale <= 0) return false;
        const int slot = codepoint_to_slot(cp);
        if (slot < 0) return false;
        const int gx = (slot % kGlyphCols) * kGlyphCellW;
        const int gy = (slot / kGlyphCols) * kGlyphCellH;
        const SDL_Rect src{gx, gy, kGlyphCellW, kGlyphCellH};
        const SDL_Rect dst{cx, cy - kGlyphTopPad * scale, kGlyphCellW * scale, kGlyphCellH * scale};
        SDL_RenderCopy(r, glyph_tex_, &src, &dst);
        return true;
    }

private:
    static int codepoint_to_slot(std::uint32_t cp) noexcept {
        if (cp >= 32U && cp <= 126U) {
            return static_cast<int>(cp - 32U); // 0..94
        }
        switch (cp) {
            case 0x00C1U: case 0x00E1U: return 95;  // Á/á
            case 0x00C9U: case 0x00E9U: return 96;  // É/é
            case 0x00CDU: case 0x00EDU: return 97;  // Í/í
            case 0x00D3U: case 0x00F3U: return 98;  // Ó/ó
            case 0x00DAU: case 0x00FAU: return 99;  // Ú/ú
            case 0x00D1U: case 0x00F1U: return 100; // Ñ/ñ
            case 0x00DCU: case 0x00FCU: return 101; // Ü/ü
            case 0x00C4U: case 0x00E4U: return 102; // Ä/ä
            case 0x00D6U: case 0x00F6U: return 103; // Ö/ö
            default: return -1;
        }
    }

    static std::uint32_t rgba(Uint8 r, Uint8 g, Uint8 b, Uint8 a = 255U) noexcept {
        return graphics::pack_rgba32(graphics::Color{r, g, b, a});
    }

    static void fill_px(
        std::vector<std::uint32_t>& buf,
        int pitch_px,
        int ox, int x, int y, int w, int h,
        Uint8 r, Uint8 g, Uint8 b) noexcept {
        const std::uint32_t c = rgba(r, g, b, 255U);
        for (int py = y; py < y + h; ++py) {
            if (py < 0 || py >= kMiniFlagH) continue;
            std::uint32_t* row = buf.data() + static_cast<std::size_t>(py) * static_cast<std::size_t>(pitch_px);
            for (int px = x; px < x + w; ++px) {
                if (px < 0 || px >= kMiniFlagW) continue;
                row[ox + px] = c;
            }
        }
    }

    static void h_tri(
        std::vector<std::uint32_t>& buf, int pitch, int ox,
        Uint8 r1, Uint8 g1, Uint8 b1,
        Uint8 r2, Uint8 g2, Uint8 b2,
        Uint8 r3, Uint8 g3, Uint8 b3) noexcept {
        fill_px(buf, pitch, ox, 0, 0, 10, 2, r1, g1, b1);
        fill_px(buf, pitch, ox, 0, 2, 10, 3, r2, g2, b2);
        fill_px(buf, pitch, ox, 0, 5, 10, 2, r3, g3, b3);
    }

    static void v_tri(
        std::vector<std::uint32_t>& buf, int pitch, int ox,
        Uint8 r1, Uint8 g1, Uint8 b1,
        Uint8 r2, Uint8 g2, Uint8 b2,
        Uint8 r3, Uint8 g3, Uint8 b3) noexcept {
        fill_px(buf, pitch, ox, 0, 0, 3, 7, r1, g1, b1);
        fill_px(buf, pitch, ox, 3, 0, 4, 7, r2, g2, b2);
        fill_px(buf, pitch, ox, 7, 0, 3, 7, r3, g3, b3);
    }

    static void nordic(
        std::vector<std::uint32_t>& buf, int pitch, int ox,
        Uint8 br, Uint8 bg, Uint8 bb,
        Uint8 cr, Uint8 cg, Uint8 cb,
        bool fimb = false) noexcept {
        fill_px(buf, pitch, ox, 0, 0, 10, 7, br, bg, bb);
        if (fimb) {
            fill_px(buf, pitch, ox, 0, 2, 10, 3, 246, 246, 244);
            fill_px(buf, pitch, ox, 2, 0, 3, 7, 246, 246, 244);
        }
        fill_px(buf, pitch, ox, 0, 3, 10, 1, cr, cg, cb);
        fill_px(buf, pitch, ox, 3, 0, 1, 7, cr, cg, cb);
    }

    static void union_jack_mini(
        std::vector<std::uint32_t>& buf, int pitch, int ox, int w, int h) noexcept {
        fill_px(buf, pitch, ox, 0, 0, w, h, 18, 42, 114);
        // Saltire blanco + rojo aproximado
        for (int i = 0; i < w; ++i) {
            const int yy = (h > 1) ? (i * (h - 1)) / std::max(1, w - 1) : 0;
            fill_px(buf, pitch, ox, i, yy, 1, 1, 200, 28, 40);
            fill_px(buf, pitch, ox, i, (h - 1) - yy, 1, 1, 200, 28, 40);
        }
        const int cy = h / 2;
        const int cx = w / 2;
        fill_px(buf, pitch, ox, 0, std::max(0, cy - 1), w, std::min(h, 3), 240, 240, 238);
        fill_px(buf, pitch, ox, std::max(0, cx - 1), 0, std::min(w, 3), h, 240, 240, 238);
        fill_px(buf, pitch, ox, 0, cy, w, 1, 200, 24, 38);
        fill_px(buf, pitch, ox, cx, 0, 1, h, 200, 24, 38);
    }

    void build_unit_icon_atlas(SDL_Renderer* renderer) noexcept {
        const int w = kUnitIconCount * kUnitIconSize;
        const int h = kUnitIconSize;
        std::vector<std::uint32_t> px(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0U);
        const std::uint32_t white = rgba(255, 255, 255, 255);
        for (int idx = 0; idx < kUnitIconCount; ++idx) {
            const std::uint8_t* rows = military::unit_icon_8x8(static_cast<military::UnitType>(idx));
            const int ox = idx * kUnitIconSize;
            for (int ry = 0; ry < 8; ++ry) {
                const std::uint8_t bits = rows[ry];
                for (int rx = 0; rx < 8; ++rx) {
                    if ((bits & static_cast<std::uint8_t>(1U << (7 - rx))) != 0U) {
                        px[static_cast<std::size_t>(ry) * static_cast<std::size_t>(w) +
                           static_cast<std::size_t>(ox + rx)] = white;
                    }
                }
            }
        }
        unit_icons_tex_ = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
        if (unit_icons_tex_ != nullptr) {
            SDL_SetTextureBlendMode(unit_icons_tex_, SDL_BLENDMODE_BLEND);
#if SDL_VERSION_ATLEAST(2, 0, 12)
            SDL_SetTextureScaleMode(unit_icons_tex_, SDL_ScaleModeNearest);
#endif
            SDL_UpdateTexture(unit_icons_tex_, nullptr, px.data(), w * 4);
        }
    }

    void build_mini_flag_atlas(SDL_Renderer* renderer) noexcept {
        const int w = kMaxFlagNations * kMiniFlagW;
        const int h = kMiniFlagH;
        std::vector<std::uint32_t> px(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0U);
        for (int n = 0; n < kMaxFlagNations; ++n) {
            const int ox = n * kMiniFlagW;
            switch (n) {
                case 0: h_tri(px, w, ox, 22, 22, 24, 240, 240, 238, 198, 28, 34); break; // Alemania
                case 1: // Austria-Hungría
                    fill_px(px, w, ox, 0, 0, 10, 2, 198, 34, 34);
                    fill_px(px, w, ox, 0, 2, 10, 3, 240, 238, 232);
                    fill_px(px, w, ox, 0, 5, 5, 2, 198, 34, 34);
                    fill_px(px, w, ox, 5, 5, 5, 2, 46, 134, 68);
                    fill_px(px, w, ox, 2, 2, 1, 3, 198, 34, 34);
                    fill_px(px, w, ox, 7, 2, 1, 3, 214, 174, 48);
                    break;
                case 2: h_tri(px, w, ox, 242, 242, 240, 28, 72, 168, 204, 34, 38); break; // Rusia
                case 3: // Otomano
                    fill_px(px, w, ox, 0, 0, 10, 7, 196, 22, 32);
                    fill_px(px, w, ox, 3, 2, 2, 3, 246, 244, 240);
                    fill_px(px, w, ox, 4, 3, 1, 1, 196, 22, 32);
                    fill_px(px, w, ox, 6, 3, 1, 1, 246, 244, 240);
                    break;
                case 4: v_tri(px, w, ox, 24, 58, 146, 242, 242, 240, 204, 34, 42); break; // Francia
                case 5: union_jack_mini(px, w, ox, 10, 7); break; // Reino Unido
                case 6: // Italia
                    v_tri(px, w, ox, 34, 136, 68, 242, 242, 240, 204, 38, 44);
                    fill_px(px, w, ox, 4, 2, 2, 3, 202, 32, 38);
                    break;
                case 7: // España
                    fill_px(px, w, ox, 0, 0, 10, 2, 196, 26, 36);
                    fill_px(px, w, ox, 0, 2, 10, 3, 238, 196, 34);
                    fill_px(px, w, ox, 0, 5, 10, 2, 196, 26, 36);
                    fill_px(px, w, ox, 2, 2, 1, 2, 190, 42, 42);
                    break;
                case 8: // Portugal 1908
                    fill_px(px, w, ox, 0, 0, 5, 7, 24, 72, 166);
                    fill_px(px, w, ox, 5, 0, 5, 7, 244, 244, 242);
                    fill_px(px, w, ox, 4, 2, 2, 3, 214, 174, 48);
                    break;
                case 9: v_tri(px, w, ox, 24, 24, 26, 240, 204, 46, 204, 34, 42); break; // Bélgica
                case 10: h_tri(px, w, ox, 194, 34, 42, 244, 244, 240, 32, 74, 152); break; // Países Bajos
                case 11: h_tri(px, w, ox, 206, 40, 46, 244, 244, 240, 62, 164, 218); break; // Luxemburgo
                case 12: // Suiza
                    fill_px(px, w, ox, 0, 0, 10, 7, 204, 28, 34);
                    fill_px(px, w, ox, 4, 1, 2, 5, 246, 246, 244);
                    fill_px(px, w, ox, 3, 2, 4, 3, 246, 246, 244);
                    break;
                case 13: nordic(px, w, ox, 198, 28, 38, 246, 246, 244, false); break; // Dinamarca
                case 14: nordic(px, w, ox, 192, 26, 42, 20, 48, 122, true); break;    // Noruega
                case 15: nordic(px, w, ox, 24, 96, 174, 244, 204, 38, false); break;  // Suecia
                case 16: // Finlandia 1908
                    h_tri(px, w, ox, 242, 242, 240, 28, 72, 168, 204, 34, 38);
                    fill_px(px, w, ox, 0, 0, 4, 4, 196, 26, 36);
                    fill_px(px, w, ox, 1, 1, 2, 2, 232, 188, 52);
                    break;
                case 17: // Serbia
                    h_tri(px, w, ox, 198, 36, 42, 32, 68, 148, 244, 244, 240);
                    fill_px(px, w, ox, 2, 2, 2, 2, 232, 192, 64);
                    break;
                case 18: v_tri(px, w, ox, 26, 56, 146, 242, 206, 46, 204, 36, 42); break; // Rumanía
                case 19: // Montenegro
                    h_tri(px, w, ox, 198, 36, 42, 64, 134, 202, 244, 244, 240);
                    fill_px(px, w, ox, 4, 2, 2, 2, 224, 184, 54);
                    break;
                case 20: // Grecia
                    fill_px(px, w, ox, 0, 0, 10, 7, 24, 88, 174);
                    fill_px(px, w, ox, 0, 3, 10, 1, 246, 246, 244);
                    fill_px(px, w, ox, 4, 0, 2, 7, 246, 246, 244);
                    break;
                case 21: h_tri(px, w, ox, 244, 244, 242, 34, 138, 92, 208, 38, 44); break; // Bulgaria
                case 22: // Bosnia 1908
                    fill_px(px, w, ox, 0, 0, 10, 3, 232, 190, 44);
                    fill_px(px, w, ox, 0, 3, 10, 4, 198, 32, 38);
                    break;
                case 23: // Argelia francesa
                    v_tri(px, w, ox, 24, 58, 146, 242, 242, 240, 204, 34, 42);
                    fill_px(px, w, ox, 4, 2, 2, 2, 198, 36, 42);
                    break;
                case 24: // Túnez
                    fill_px(px, w, ox, 0, 0, 10, 7, 204, 24, 34);
                    fill_px(px, w, ox, 4, 2, 3, 3, 246, 246, 244);
                    fill_px(px, w, ox, 5, 3, 1, 1, 204, 24, 34);
                    fill_px(px, w, ox, 0, 0, 3, 3, 24, 58, 146);
                    break;
                case 25: // Marruecos 1908
                    fill_px(px, w, ox, 0, 0, 10, 7, 168, 22, 32);
                    fill_px(px, w, ox, 2, 1, 6, 1, 212, 174, 72);
                    fill_px(px, w, ox, 2, 5, 6, 1, 212, 174, 72);
                    break;
                case 26: // Egipto
                    fill_px(px, w, ox, 0, 0, 10, 7, 192, 24, 34);
                    fill_px(px, w, ox, 2, 1, 2, 2, 246, 244, 240);
                    fill_px(px, w, ox, 2, 4, 2, 2, 246, 244, 240);
                    fill_px(px, w, ox, 6, 2, 2, 2, 246, 244, 240);
                    break;
                case 27: // Chipre
                    fill_px(px, w, ox, 0, 0, 10, 7, 20, 48, 122);
                    union_jack_mini(px, w, ox, 5, 4);
                    fill_px(px, w, ox, 6, 2, 3, 3, 242, 238, 224);
                    fill_px(px, w, ox, 7, 3, 1, 1, 192, 112, 42);
                    break;
                case 28: // Creta
                    fill_px(px, w, ox, 0, 0, 10, 7, 24, 88, 174);
                    fill_px(px, w, ox, 0, 3, 10, 1, 246, 246, 244);
                    fill_px(px, w, ox, 4, 0, 2, 7, 246, 246, 244);
                    fill_px(px, w, ox, 0, 0, 4, 3, 198, 28, 36);
                    fill_px(px, w, ox, 1, 1, 1, 1, 246, 246, 244);
                    break;
                case 29: // Malta
                    fill_px(px, w, ox, 0, 0, 5, 7, 244, 244, 240);
                    fill_px(px, w, ox, 5, 0, 5, 7, 198, 28, 36);
                    union_jack_mini(px, w, ox, 4, 3);
                    break;
                default:
                    fill_px(px, w, ox, 0, 0, 10, 7, 96, 108, 116);
                    break;
            }
        }
        mini_flags_tex_ = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
        if (mini_flags_tex_ != nullptr) {
            SDL_SetTextureBlendMode(mini_flags_tex_, SDL_BLENDMODE_NONE);
#if SDL_VERSION_ATLEAST(2, 0, 12)
            SDL_SetTextureScaleMode(mini_flags_tex_, SDL_ScaleModeNearest);
#endif
            SDL_UpdateTexture(mini_flags_tex_, nullptr, px.data(), w * 4);
        }
    }

    void build_glyph_atlas(SDL_Renderer* renderer) noexcept {
        const int w = kGlyphCols * kGlyphCellW; // 80
        const int h = kGlyphRows * kGlyphCellH; // 80
        std::vector<std::uint32_t> px(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0U);
        const std::uint32_t white = rgba(255, 255, 255, 255);

        auto stamp = [&](int slot, std::uint32_t base_cp, int diacritic) noexcept {
            const int gx = (slot % kGlyphCols) * kGlyphCellW;
            const int gy = (slot / kGlyphCols) * kGlyphCellH;
            const std::uint8_t* g = platform::get_glyph_5x7_cp(base_cp);
            for (int row = 0; row < platform::kBitmapFontHeight; ++row) {
                const std::uint8_t bits = g[row];
                for (int col = 0; col < platform::kBitmapFontWidth; ++col) {
                    if ((bits & static_cast<std::uint8_t>(1U << (4 - col))) != 0U) {
                        px[static_cast<std::size_t>(gy + kGlyphTopPad + row) * static_cast<std::size_t>(w) +
                           static_cast<std::size_t>(gx + col)] = white;
                    }
                }
            }
            if (diacritic == 1) {
                px[static_cast<std::size_t>(gy + 1) * static_cast<std::size_t>(w) + static_cast<std::size_t>(gx + 2)] = white;
                px[static_cast<std::size_t>(gy + 0) * static_cast<std::size_t>(w) + static_cast<std::size_t>(gx + 3)] = white;
            } else if (diacritic == 2) {
                px[static_cast<std::size_t>(gy + 1) * static_cast<std::size_t>(w) + static_cast<std::size_t>(gx + 1)] = white;
                px[static_cast<std::size_t>(gy + 0) * static_cast<std::size_t>(w) + static_cast<std::size_t>(gx + 2)] = white;
                px[static_cast<std::size_t>(gy + 1) * static_cast<std::size_t>(w) + static_cast<std::size_t>(gx + 3)] = white;
            } else if (diacritic == 3) {
                px[static_cast<std::size_t>(gy + 1) * static_cast<std::size_t>(w) + static_cast<std::size_t>(gx + 1)] = white;
                px[static_cast<std::size_t>(gy + 1) * static_cast<std::size_t>(w) + static_cast<std::size_t>(gx + 3)] = white;
            }
        };

        for (std::uint32_t cp = 32U; cp <= 126U; ++cp) {
            stamp(static_cast<int>(cp - 32U), cp, 0);
        }
        stamp(95, 'A', 1);
        stamp(96, 'E', 1);
        stamp(97, 'I', 1);
        stamp(98, 'O', 1);
        stamp(99, 'U', 1);
        stamp(100, 'N', 2);
        stamp(101, 'U', 3);
        stamp(102, 'A', 3);
        stamp(103, 'O', 3);

        glyph_tex_ = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
        if (glyph_tex_ != nullptr) {
            SDL_SetTextureBlendMode(glyph_tex_, SDL_BLENDMODE_BLEND);
#if SDL_VERSION_ATLEAST(2, 0, 12)
            SDL_SetTextureScaleMode(glyph_tex_, SDL_ScaleModeNearest);
#endif
            SDL_UpdateTexture(glyph_tex_, nullptr, px.data(), w * 4);
        }
    }

    SDL_Texture* unit_icons_tex_ = nullptr;
    SDL_Texture* mini_flags_tex_ = nullptr;
    SDL_Texture* glyph_tex_ = nullptr;
    bool initialized_ = false;
};

} // namespace engine::runtime

#endif // ENGINE_RUNTIME_MICRO_BADGE_ATLAS_HPP
