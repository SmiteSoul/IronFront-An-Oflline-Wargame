#include "engine/province/iso_city_renderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#if defined(ENGINE_HAS_SDL2) || defined(__EMSCRIPTEN__)
#include <SDL.h>
#include <SDL_version.h>
#endif

namespace engine::province {

namespace {

constexpr int kAnchorX = 40;
constexpr int kAnchorY = 60;

int abs_i(int v) noexcept { return (v < 0) ? -v : v; }

} // namespace

IsoCityRenderer::~IsoCityRenderer() noexcept {
    shutdown();
}

void IsoCityRenderer::sprite_atlas_rect(IsoSpriteId id, int& out_x, int& out_y) noexcept {
    const int idx = static_cast<int>(id);
    const int col = idx % kIsoSpriteCols;
    const int row = idx / kIsoSpriteCols;
    out_x = col * kIsoSpriteCellW;
    out_y = row * kIsoSpriteCellH;
}

bool IsoCityRenderer::sprite_pixel_opaque(IsoSpriteId id, int lx, int ly) const noexcept {
    if (!initialized_ || lx < 0 || ly < 0 || lx >= kIsoSpriteCellW || ly >= kIsoSpriteCellH) {
        return false;
    }
    int ax = 0;
    int ay = 0;
    sprite_atlas_rect(id, ax, ay);
    const std::size_t off =
        (static_cast<std::size_t>(ay + ly) * static_cast<std::size_t>(kIsoAtlasSize) +
         static_cast<std::size_t>(ax + lx)) * 4U;
    return (off + 3U < atlas_rgba_.size()) && (atlas_rgba_[off + 3U] >= 32U);
}

void IsoCityRenderer::put_px(
    IsoSpriteId id,
    int x,
    int y,
    std::uint8_t r,
    std::uint8_t g,
    std::uint8_t b,
    std::uint8_t a) noexcept {
    if (x < 0 || y < 0 || x >= kIsoSpriteCellW || y >= kIsoSpriteCellH) return;
    int ax = 0;
    int ay = 0;
    sprite_atlas_rect(id, ax, ay);
    const std::size_t off =
        (static_cast<std::size_t>(ay + y) * static_cast<std::size_t>(kIsoAtlasSize) +
         static_cast<std::size_t>(ax + x)) * 4U;
    if (off + 3U < atlas_rgba_.size()) {
        atlas_rgba_[off + 0U] = r;
        atlas_rgba_[off + 1U] = g;
        atlas_rgba_[off + 2U] = b;
        atlas_rgba_[off + 3U] = a;
    }
}

void IsoCityRenderer::fill_rect(
    IsoSpriteId id,
    int x,
    int y,
    int w,
    int h,
    std::uint8_t r,
    std::uint8_t g,
    std::uint8_t b,
    std::uint8_t a) noexcept {
    for (int py = y; py < y + h; ++py) {
        for (int px = x; px < x + w; ++px) {
            put_px(id, px, py, r, g, b, a);
        }
    }
}

void IsoCityRenderer::draw_iso_diamond(
    IsoSpriteId id,
    int cx,
    int cy,
    int hw,
    int hh,
    std::uint8_t r1,
    std::uint8_t g1,
    std::uint8_t b1,
    std::uint8_t r2,
    std::uint8_t g2,
    std::uint8_t b2,
    bool edge_hi) noexcept {
    for (int dy = -hh; dy <= hh; ++dy) {
        const int span = ((hh - abs_i(dy)) * hw) / std::max(1, hh);
        for (int dx = -span; dx <= span; ++dx) {
            const bool is_edge = (abs_i(dx) >= span - 1) || (abs_i(dy) == hh);
            const bool checker = ((dx + dy * 2) & 3) == 0;
            if (is_edge && edge_hi) {
                put_px(id, cx + dx, cy + dy, r2, g2, b2);
            } else {
                put_px(id, cx + dx, cy + dy, checker ? r2 : r1, checker ? g2 : g1, checker ? b2 : b1);
            }
        }
    }
}

void IsoCityRenderer::draw_iso_box(
    IsoSpriteId id,
    int cx,
    int base_y,
    int hw,
    int hh,
    int h_wall,
    std::uint8_t top_r,
    std::uint8_t top_g,
    std::uint8_t top_b,
    std::uint8_t left_r,
    std::uint8_t left_g,
    std::uint8_t left_b,
    std::uint8_t right_r,
    std::uint8_t right_g,
    std::uint8_t right_b) noexcept {
    // Caras laterales (izquierda iluminada, derecha en sombra suave)
    for (int x = -hw; x <= hw; ++x) {
        const int y_bottom = base_y + hh - (abs_i(x) * hh) / std::max(1, hw);
        const bool is_left = (x < 0);
        const bool is_corner = (x == 0 || x == -hw || x == hw);
        for (int h = 0; h < h_wall; ++h) {
            const int py = y_bottom - h;
            if (is_corner) {
                put_px(id, cx + x, py,
                       static_cast<std::uint8_t>(std::max(0, static_cast<int>(right_r) - 22)),
                       static_cast<std::uint8_t>(std::max(0, static_cast<int>(right_g) - 22)),
                       static_cast<std::uint8_t>(std::max(0, static_cast<int>(right_b) - 22)));
            } else if (is_left) {
                put_px(id, cx + x, py, left_r, left_g, left_b);
            } else {
                put_px(id, cx + x, py, right_r, right_g, right_b);
            }
        }
    }
    // Techo plano isométrico
    draw_iso_diamond(id, cx, base_y - h_wall, hw, hh, top_r, top_g, top_b,
                     static_cast<std::uint8_t>(std::min(255, static_cast<int>(top_r) + 12)),
                     static_cast<std::uint8_t>(std::min(255, static_cast<int>(top_g) + 12)),
                     static_cast<std::uint8_t>(std::min(255, static_cast<int>(top_b) + 12)),
                     false);
}

void IsoCityRenderer::draw_iso_gable_roof(
    IsoSpriteId id,
    int cx,
    int roof_base_y,
    int hw,
    int hh,
    int ridge_h,
    std::uint8_t r_l,
    std::uint8_t g_l,
    std::uint8_t b_l,
    std::uint8_t r_r,
    std::uint8_t g_r,
    std::uint8_t b_r) noexcept {
    for (int dy = -hh; dy <= hh; ++dy) {
        const int span = ((hh - abs_i(dy)) * hw) / std::max(1, hh);
        for (int dx = -span; dx <= span; ++dx) {
            const float slope = 1.0f - static_cast<float>(abs_i(dx)) / static_cast<float>(std::max(1, span));
            const int lift = static_cast<int>(slope * static_cast<float>(ridge_h));
            const int py = roof_base_y + dy - lift;
            if (dx <= 0) {
                put_px(id, cx + dx, py, r_l, g_l, b_l);
                put_px(id, cx + dx, py + 1, r_l, g_l, b_l);
            } else {
                put_px(id, cx + dx, py, r_r, g_r, b_r);
                put_px(id, cx + dx, py + 1, r_r, g_r, b_r);
            }
        }
    }
}

bool IsoCityRenderer::initialize(SDL_Renderer* renderer) noexcept {
    shutdown();
    atlas_rgba_.assign(static_cast<std::size_t>(kIsoAtlasSize * kIsoAtlasSize * 4), 0U);
    generate_atlas_pixels();

#if defined(ENGINE_HAS_SDL2) || defined(__EMSCRIPTEN__)
    if (renderer != nullptr) {
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
        atlas_tex_ = SDL_CreateTexture(
            renderer,
            SDL_PIXELFORMAT_RGBA32,
            SDL_TEXTUREACCESS_STATIC,
            kIsoAtlasSize,
            kIsoAtlasSize);
        if (atlas_tex_ == nullptr) {
            return false;
        }
        SDL_UpdateTexture(atlas_tex_, nullptr, atlas_rgba_.data(), kIsoAtlasSize * 4);
        SDL_SetTextureBlendMode(atlas_tex_, SDL_BLENDMODE_BLEND);
#if SDL_VERSION_ATLEAST(2, 0, 12)
        SDL_SetTextureScaleMode(atlas_tex_, SDL_ScaleModeNearest);
#endif
    }
#else
    (void)renderer;
#endif
    initialized_ = true;
    return true;
}

void IsoCityRenderer::shutdown() noexcept {
#if defined(ENGINE_HAS_SDL2) || defined(__EMSCRIPTEN__)
    if (atlas_tex_ != nullptr) {
        SDL_DestroyTexture(atlas_tex_);
        atlas_tex_ = nullptr;
    }
#endif
    atlas_rgba_.clear();
    initialized_ = false;
}

void IsoCityRenderer::generate_atlas_pixels() noexcept {
    // 0: TileGrass (pradera europea de época)
    draw_iso_diamond(IsoSpriteId::TileGrass, kAnchorX, kAnchorY, kIsoTileHalfW, kIsoTileHalfH,
                     82, 106, 62, 74, 96, 54, true);

    // 1: TilePlaza (adoquinado urbano)
    draw_iso_diamond(IsoSpriteId::TilePlaza, kAnchorX, kAnchorY, kIsoTileHalfW, kIsoTileHalfH,
                     132, 126, 112, 114, 108, 96, true);

    // 2: TileRail (balasto y vía férrea en diagonal isométrica)
    draw_iso_diamond(IsoSpriteId::TileRail, kAnchorX, kAnchorY, kIsoTileHalfW, kIsoTileHalfH,
                     88, 100, 68, 78, 88, 58, true);
    for (int t = -24; t <= 24; t += 2) {
        const int rx = kAnchorX + t;
        const int ry = kAnchorY - t / 2;
        fill_rect(IsoSpriteId::TileRail, rx - 2, ry - 2, 5, 4, 96, 76, 54);
        put_px(IsoSpriteId::TileRail, rx, ry - 2, 185, 190, 195);
        put_px(IsoSpriteId::TileRail, rx, ry + 1, 165, 170, 175);
    }

    // 3: TileSeaQuay (agua portuaria y malecón de piedra)
    draw_iso_diamond(IsoSpriteId::TileSeaQuay, kAnchorX, kAnchorY, kIsoTileHalfW, kIsoTileHalfH,
                     42, 82, 112, 34, 68, 96, true);
    for (int dy = -kIsoTileHalfH; dy <= kIsoTileHalfH; ++dy) {
        const int span = ((kIsoTileHalfH - abs_i(dy)) * kIsoTileHalfW) / kIsoTileHalfH;
        for (int dx = -span; dx <= -span / 3; ++dx) {
            put_px(IsoSpriteId::TileSeaQuay, kAnchorX + dx, kAnchorY + dy, 138, 130, 114);
        }
    }

    // 4: TileEmptyParcel (terreno parcelado con estacas de replanteo)
    draw_iso_diamond(IsoSpriteId::TileEmptyParcel, kAnchorX, kAnchorY, kIsoTileHalfW - 2, kIsoTileHalfH - 1,
                     116, 112, 84, 146, 134, 92, true);
    // Cuatro estacas de madera en vértices
    fill_rect(IsoSpriteId::TileEmptyParcel, kAnchorX - 2, kAnchorY - kIsoTileHalfH + 1, 3, 7, 130, 88, 46);
    fill_rect(IsoSpriteId::TileEmptyParcel, kAnchorX - 2, kAnchorY + kIsoTileHalfH - 5, 3, 7, 130, 88, 46);
    fill_rect(IsoSpriteId::TileEmptyParcel, kAnchorX - kIsoTileHalfW + 3, kAnchorY - 3, 3, 6, 130, 88, 46);
    fill_rect(IsoSpriteId::TileEmptyParcel, kAnchorX + kIsoTileHalfW - 5, kAnchorY - 3, 3, 6, 130, 88, 46);

    // 5: Scaffolding (andamiaje de obra y grúa de madera)
    for (int x = -18; x <= 18; x += 6) {
        fill_rect(IsoSpriteId::Scaffolding, kAnchorX + x, kAnchorY - 26, 2, 26, 152, 108, 56);
    }
    fill_rect(IsoSpriteId::Scaffolding, kAnchorX - 18, kAnchorY - 12, 37, 2, 172, 128, 72);
    fill_rect(IsoSpriteId::Scaffolding, kAnchorX - 18, kAnchorY - 22, 37, 2, 172, 128, 72);
    fill_rect(IsoSpriteId::Scaffolding, kAnchorX + 12, kAnchorY - 36, 3, 36, 118, 82, 40);
    fill_rect(IsoSpriteId::Scaffolding, kAnchorX - 4, kAnchorY - 36, 20, 2, 118, 82, 40);

    // 6: TownHall (Ayuntamiento provincial 1908)
    draw_iso_box(IsoSpriteId::TownHall, kAnchorX, kAnchorY, 22, 11, 14,
                 190, 178, 152, 196, 184, 158, 156, 144, 122);
    draw_iso_gable_roof(IsoSpriteId::TownHall, kAnchorX, kAnchorY - 14, 23, 12, 8,
                        116, 62, 52, 88, 46, 40);
    // Torre del reloj municipal
    draw_iso_box(IsoSpriteId::TownHall, kAnchorX, kAnchorY - 18, 7, 4, 16,
                 165, 160, 148, 188, 176, 152, 148, 138, 118);
    draw_iso_gable_roof(IsoSpriteId::TownHall, kAnchorX, kAnchorY - 34, 8, 4, 8,
                        68, 86, 84, 52, 68, 66);
    fill_rect(IsoSpriteId::TownHall, kAnchorX - 2, kAnchorY - 29, 3, 3, 235, 228, 195);

    // 7: CapitalPalace (Palacio Nacional / Cúpula de cobre verdigrís)
    draw_iso_box(IsoSpriteId::CapitalPalace, kAnchorX, kAnchorY, 26, 13, 16,
                 210, 198, 172, 212, 200, 176, 168, 156, 134);
    draw_iso_box(IsoSpriteId::CapitalPalace, kAnchorX, kAnchorY - 16, 14, 7, 9,
                 198, 188, 166, 204, 194, 170, 162, 152, 132);
    // Cúpula imperial verde-oxidado y chapitel dorado
    for (int dy = -12; dy <= 0; ++dy) {
        const int r = static_cast<int>(std::sqrt(std::max(0.0f, 144.0f - static_cast<float>(dy * dy))));
        for (int dx = -r; dx <= r; ++dx) {
            const std::uint8_t shade = (dx < 0) ? 35 : 0;
            put_px(IsoSpriteId::CapitalPalace, kAnchorX + dx, kAnchorY - 25 + dy,
                   static_cast<std::uint8_t>(68 + shade),
                   static_cast<std::uint8_t>(124 + shade),
                   static_cast<std::uint8_t>(112 + shade));
        }
    }
    fill_rect(IsoSpriteId::CapitalPalace, kAnchorX, kAnchorY - 46, 2, 10, 228, 188, 64);

    // 8: RecruitingOffice (Oficina de reclutamiento)
    draw_iso_box(IsoSpriteId::RecruitingOffice, kAnchorX, kAnchorY, 18, 9, 12,
                 182, 170, 148, 176, 98, 74, 142, 76, 56);
    draw_iso_gable_roof(IsoSpriteId::RecruitingOffice, kAnchorX, kAnchorY - 12, 19, 10, 7,
                        86, 92, 98, 64, 70, 76);
    // Cartel y toldo tricolor en fachada izquierda
    fill_rect(IsoSpriteId::RecruitingOffice, kAnchorX - 11, kAnchorY - 7, 6, 4, 225, 212, 172);
    fill_rect(IsoSpriteId::RecruitingOffice, kAnchorX - 11, kAnchorY - 10, 6, 2, 184, 52, 48);

    // 9: BarracksLv1 (Cuartel Nv 1)
    draw_iso_box(IsoSpriteId::BarracksLv1, kAnchorX, kAnchorY, 21, 10, 12,
                 158, 152, 142, 162, 86, 68, 128, 68, 52);
    draw_iso_gable_roof(IsoSpriteId::BarracksLv1, kAnchorX, kAnchorY - 12, 22, 11, 7,
                        92, 78, 68, 70, 58, 50);
    // Ventanas en fila
    for (int wx = -14; wx <= -4; wx += 5) {
        fill_rect(IsoSpriteId::BarracksLv1, kAnchorX + wx, kAnchorY - 6, 2, 3, 46, 52, 58);
    }

    // 10: BarracksLv2 (Cuartel Regimental Nv 2)
    draw_iso_box(IsoSpriteId::BarracksLv2, kAnchorX, kAnchorY, 24, 12, 16,
                 164, 158, 148, 168, 88, 68, 132, 68, 52);
    draw_iso_gable_roof(IsoSpriteId::BarracksLv2, kAnchorX, kAnchorY - 16, 25, 13, 9,
                        96, 58, 52, 72, 42, 38);
    for (int wx = -16; wx <= -4; wx += 5) {
        fill_rect(IsoSpriteId::BarracksLv2, kAnchorX + wx, kAnchorY - 11, 2, 3, 232, 214, 146);
        fill_rect(IsoSpriteId::BarracksLv2, kAnchorX + wx, kAnchorY - 5, 2, 3, 44, 48, 54);
    }

    // 11: DamageOverlay (boquetes y hollín de bombardeo)
    fill_rect(IsoSpriteId::DamageOverlay, kAnchorX - 9, kAnchorY - 14, 5, 5, 36, 32, 30, 215);
    fill_rect(IsoSpriteId::DamageOverlay, kAnchorX + 3, kAnchorY - 19, 6, 4, 44, 38, 34, 210);
    fill_rect(IsoSpriteId::DamageOverlay, kAnchorX - 4, kAnchorY - 7, 7, 4, 58, 46, 38, 190);

    // 12..15: Factory Lv1..Lv4 (Fábricas de ladrillo e hierro 1908..1914 con 1..4 chimeneas)
    for (int lv = 1; lv <= 4; ++lv) {
        const IsoSpriteId fid = static_cast<IsoSpriteId>(static_cast<int>(IsoSpriteId::FactoryLv1) + (lv - 1));
        const int hw = 18 + lv * 2;
        const int hh = 9 + lv;
        const int wh = 11 + lv * 2;
        draw_iso_box(fid, kAnchorX, kAnchorY, hw, hh, wh,
                     112, 108, 106, 154, 82, 62, 118, 62, 46);
        draw_iso_gable_roof(fid, kAnchorX, kAnchorY - wh, hw + 1, hh + 1, 6 + lv,
                            78, 82, 88, 58, 62, 68);
        // Chimeneas humeantes según nivel (1..4)
        for (int c = 0; c < lv; ++c) {
            const int cx = kAnchorX - 10 + c * 7;
            const int cy = kAnchorY - wh - 4 + (c % 2) * 3;
            const int ch = 16 + lv * 2;
            fill_rect(fid, cx, cy - ch, 3, ch, 128, 72, 58);
            fill_rect(fid, cx, cy - ch, 3, 2, 54, 52, 56);
        }
        // Ventanales industriales iluminados
        for (int wx = -hw + 5; wx <= -4; wx += 5) {
            fill_rect(fid, kAnchorX + wx, kAnchorY - 5, 3, 4, 224, 168, 76);
        }
    }

    // 16: RailStation (Estación ferroviaria arqueada con locomotora)
    draw_iso_box(IsoSpriteId::RailStation, kAnchorX, kAnchorY, 22, 11, 10,
                 164, 158, 144, 158, 92, 72, 128, 72, 56);
    draw_iso_gable_roof(IsoSpriteId::RailStation, kAnchorX, kAnchorY - 10, 23, 12, 9,
                        72, 92, 104, 52, 70, 82);
    // Vagón/locomotora junto al andén
    fill_rect(IsoSpriteId::RailStation, kAnchorX - 16, kAnchorY + 2, 12, 5, 38, 42, 46);
    fill_rect(IsoSpriteId::RailStation, kAnchorX - 15, kAnchorY - 1, 3, 3, 54, 58, 62);

    // 17: PineTree (árbol decorativo)
    fill_rect(IsoSpriteId::PineTree, kAnchorX - 1, kAnchorY - 6, 3, 7, 94, 64, 38);
    for (int row = 0; row < 12; ++row) {
        const int w = 1 + (row * 6) / 12;
        fill_rect(IsoSpriteId::PineTree, kAnchorX - w, kAnchorY - 17 + row, w * 2 + 1, 1,
                  (row & 1) ? 46 : 58, (row & 1) ? 84 : 98, 44);
    }

    // 18..22: Fortress Lv1..Lv5 (Fortalezas poligonales / hormigón armado)
    for (int lv = 1; lv <= 5; ++lv) {
        const IsoSpriteId fid = static_cast<IsoSpriteId>(static_cast<int>(IsoSpriteId::FortressLv1) + (lv - 1));
        const int hw = 18 + lv * 2;
        const int hh = 9 + lv;
        const int wh = 7 + lv * 2;
        const std::uint8_t base_c = static_cast<std::uint8_t>(118 + lv * 10);
        draw_iso_box(fid, kAnchorX, kAnchorY, hw, hh, wh,
                     base_c, static_cast<std::uint8_t>(base_c - 4), static_cast<std::uint8_t>(base_c - 10),
                     static_cast<std::uint8_t>(base_c - 12), static_cast<std::uint8_t>(base_c - 14), static_cast<std::uint8_t>(base_c - 18),
                     static_cast<std::uint8_t>(base_c - 38), static_cast<std::uint8_t>(base_c - 40), static_cast<std::uint8_t>(base_c - 44));
        // Cúpulas blindadas de acero a partir de Lv 2+ y estrella poligonal
        if (lv >= 2) {
            fill_rect(fid, kAnchorX - 6, kAnchorY - wh - 4, 12, 4, 82, 88, 92);
            fill_rect(fid, kAnchorX - 4, kAnchorY - wh - 6, 8, 2, 108, 114, 120);
        }
        if (lv >= 4) {
            fill_rect(fid, kAnchorX - 15, kAnchorY - wh - 2, 6, 3, 76, 82, 86);
            fill_rect(fid, kAnchorX + 9, kAnchorY - wh - 2, 6, 3, 76, 82, 86);
        }
    }

    // 23: SelectHalo (marco dorado brillante isométrico)
    for (int dy = -kIsoTileHalfH; dy <= kIsoTileHalfH; ++dy) {
        const int span = ((kIsoTileHalfH - abs_i(dy)) * kIsoTileHalfW) / kIsoTileHalfH;
        put_px(IsoSpriteId::SelectHalo, kAnchorX - span, kAnchorY + dy, 250, 214, 74, 240);
        put_px(IsoSpriteId::SelectHalo, kAnchorX - span + 1, kAnchorY + dy, 250, 214, 74, 220);
        put_px(IsoSpriteId::SelectHalo, kAnchorX + span, kAnchorY + dy, 250, 214, 74, 240);
        put_px(IsoSpriteId::SelectHalo, kAnchorX + span - 1, kAnchorY + dy, 250, 214, 74, 220);
    }

    // 24: HarborDock (Muelle, almacén portuario, grúa y buque de vapor)
    draw_iso_box(IsoSpriteId::HarborDock, kAnchorX - 8, kAnchorY - 2, 14, 7, 9,
                 164, 152, 134, 152, 134, 112, 118, 104, 88);
    draw_iso_gable_roof(IsoSpriteId::HarborDock, kAnchorX - 8, kAnchorY - 11, 15, 8, 5,
                        98, 72, 58, 76, 54, 44);
    // Grúa metálica portuaria + buque de vapor amarrado
    fill_rect(IsoSpriteId::HarborDock, kAnchorX + 2, kAnchorY - 26, 2, 22, 66, 72, 78);
    fill_rect(IsoSpriteId::HarborDock, kAnchorX + 2, kAnchorY - 26, 12, 2, 66, 72, 78);
    fill_rect(IsoSpriteId::HarborDock, kAnchorX + 6, kAnchorY - 2, 18, 6, 48, 54, 62);
    fill_rect(IsoSpriteId::HarborDock, kAnchorX + 11, kAnchorY - 9, 4, 7, 178, 74, 58);

    // 25: AerodromeHangar (Hangar de lona/chapa 1911+ y biplano estacionado)
    draw_iso_box(IsoSpriteId::AerodromeHangar, kAnchorX - 4, kAnchorY - 2, 20, 10, 10,
                 124, 128, 132, 118, 122, 126, 88, 92, 96);
    draw_iso_gable_roof(IsoSpriteId::AerodromeHangar, kAnchorX - 4, kAnchorY - 12, 21, 11, 6,
                        108, 116, 124, 82, 88, 94);
    // Puerta oscura del hangar + manga de viento + biplano crema
    fill_rect(IsoSpriteId::AerodromeHangar, kAnchorX - 15, kAnchorY - 6, 8, 7, 36, 40, 46);
    fill_rect(IsoSpriteId::AerodromeHangar, kAnchorX + 18, kAnchorY - 22, 2, 20, 148, 132, 102);
    fill_rect(IsoSpriteId::AerodromeHangar, kAnchorX + 12, kAnchorY - 22, 6, 3, 212, 72, 56);
    fill_rect(IsoSpriteId::AerodromeHangar, kAnchorX + 4, kAnchorY + 2, 11, 2, 224, 212, 174);
    fill_rect(IsoSpriteId::AerodromeHangar, kAnchorX + 8, kAnchorY - 1, 3, 6, 182, 168, 132);

    // 26: GarrisonCamp (Tiendas de campaña y cañón ligero)
    draw_iso_gable_roof(IsoSpriteId::GarrisonCamp, kAnchorX - 7, kAnchorY + 2, 8, 4, 6,
                        132, 128, 98, 104, 100, 76);
    draw_iso_gable_roof(IsoSpriteId::GarrisonCamp, kAnchorX + 8, kAnchorY + 3, 8, 4, 6,
                        126, 122, 94, 98, 94, 72);

    // 27: SmokePuff
    fill_rect(IsoSpriteId::SmokePuff, kAnchorX - 3, kAnchorY - 5, 6, 5, 205, 205, 210, 170);
    fill_rect(IsoSpriteId::SmokePuff, kAnchorX - 1, kAnchorY - 8, 5, 4, 225, 225, 230, 135);

    // 28: FlagBanner (mástil para estandarte de moral)
    fill_rect(IsoSpriteId::FlagBanner, kAnchorX, kAnchorY - 14, 2, 14, 220, 210, 180);

    // 29: WaterRipple
    fill_rect(IsoSpriteId::WaterRipple, kAnchorX - 8, kAnchorY, 7, 1, 142, 188, 214, 190);
    fill_rect(IsoSpriteId::WaterRipple, kAnchorX + 2, kAnchorY + 3, 6, 1, 142, 188, 214, 170);
}

void IsoCityRenderer::grid_to_screen(
    const IsoCamera& cam,
    int gx,
    int gy,
    int& out_cx,
    int& out_cy) noexcept {
    const int zoom = std::clamp(cam.zoom, 1, 3);
    const int hw = kIsoTileHalfW * zoom;
    const int hh = kIsoTileHalfH * zoom;
    const int origin_x = cam.viewport_x + cam.viewport_w / 2 + static_cast<int>(cam.pan_x);
    const int origin_y = cam.viewport_y + cam.viewport_h / 2 - (kIsoGridSize - 1) * hh + 14 * zoom + static_cast<int>(cam.pan_y);
    out_cx = origin_x + (gx - gy) * hw;
    out_cy = origin_y + (gx + gy) * hh;
}

bool IsoCityRenderer::screen_to_grid_diamond(
    const IsoCamera& cam,
    int sx,
    int sy,
    int& out_gx,
    int& out_gy) noexcept {
    const int zoom = std::clamp(cam.zoom, 1, 3);
    const int hw = kIsoTileHalfW * zoom;
    const int hh = kIsoTileHalfH * zoom;
    const int origin_x = cam.viewport_x + cam.viewport_w / 2 + static_cast<int>(cam.pan_x);
    const int origin_y = cam.viewport_y + cam.viewport_h / 2 - (kIsoGridSize - 1) * hh + 14 * zoom + static_cast<int>(cam.pan_y);

    const float dx = static_cast<float>(sx - origin_x);
    const float dy = static_cast<float>(sy - origin_y);
    const float fx = (dx / static_cast<float>(hw) + dy / static_cast<float>(hh)) * 0.5f;
    const float fy = (dy / static_cast<float>(hh) - dx / static_cast<float>(hw)) * 0.5f;

    out_gx = static_cast<int>(std::lround(fx));
    out_gy = static_cast<int>(std::lround(fy));
    return (out_gx >= 0 && out_gx < kIsoGridSize && out_gy >= 0 && out_gy < kIsoGridSize);
}

IsoSpriteId IsoCityRenderer::sprite_for_slot(const ProvinceBuildingSlot& slot, bool is_capital) noexcept {
    if (slot.parcel_index == 0U) {
        return is_capital ? IsoSpriteId::CapitalPalace : IsoSpriteId::TownHall;
    }
    const std::uint8_t visual_lv = (slot.level > 0U) ? slot.level : std::max<std::uint8_t>(1U, slot.target_level);
    switch (slot.type) {
        case BuildingType::RecruitingOffice: return IsoSpriteId::RecruitingOffice;
        case BuildingType::Barracks:
            return (visual_lv >= 2U) ? IsoSpriteId::BarracksLv2 : IsoSpriteId::BarracksLv1;
        case BuildingType::Factory:
            if (visual_lv >= 4U) return IsoSpriteId::FactoryLv4;
            if (visual_lv == 3U) return IsoSpriteId::FactoryLv3;
            if (visual_lv == 2U) return IsoSpriteId::FactoryLv2;
            return IsoSpriteId::FactoryLv1;
        case BuildingType::Fortress:
            if (visual_lv >= 5U) return IsoSpriteId::FortressLv5;
            if (visual_lv == 4U) return IsoSpriteId::FortressLv4;
            if (visual_lv == 3U) return IsoSpriteId::FortressLv3;
            if (visual_lv == 2U) return IsoSpriteId::FortressLv2;
            return IsoSpriteId::FortressLv1;
        case BuildingType::Railroad:  return IsoSpriteId::RailStation;
        case BuildingType::Harbor:    return IsoSpriteId::HarborDock;
        case BuildingType::Aerodrome: return IsoSpriteId::AerodromeHangar;
        default:                      return IsoSpriteId::TownHall;
    }
}

std::vector<IsoRenderItem> IsoCityRenderer::build_scene_items(
    const ProvinceState& ps,
    const world::Province& wp,
    std::int32_t garrison_units,
    simulation::WorldTime now) const noexcept {
    std::vector<IsoRenderItem> items;
    const auto& layout = default_parcel_layout();

    for (std::size_t p = 0; p < kMaxProvinceParcels; ++p) {
        const ParcelLayoutPoint& pt = layout[p];
        if (pt.is_coastal_dock && !wp.is_coastal) {
            continue; // Provincia interior no muestra parcela marítima
        }
        const ProvinceBuildingSlot& sl = ps.slots[p];
        if (!sl.occupied && p > 0U) {
            continue;
        }

        IsoRenderItem item;
        item.gx = pt.gx;
        item.gy = pt.gy;
        item.depth = pt.gx + pt.gy;
        item.parcel_index = static_cast<std::uint8_t>(p);
        item.sprite = sprite_for_slot(sl, ps.is_capital);
        item.under_construction = sl.is_busy();
        item.disabled = (sl.state == BuildingState::Disabled || (sl.occupied && !sl.enabled && sl.level > 0U && sl.state != BuildingState::Destroyed));
        item.suspended = (sl.state == BuildingState::Suspended || (sl.occupied && sl.auto_suspended && sl.state != BuildingState::Destroyed));
        item.destroyed = (sl.state == BuildingState::Destroyed);
        item.damaged = (sl.occupied && (sl.integrity_pct < 100 || item.destroyed));
        item.show_smoke = sl.is_active() && !sl.is_busy() &&
                          (sl.type == BuildingType::Factory || sl.type == BuildingType::Railroad);
        item.is_capital = ps.is_capital && (p == 0U);
        item.morale = ps.morale;
        if (sl.is_busy() && sl.build_complete_time > sl.build_start_time) {
            const double num = static_cast<double>(std::max<simulation::WorldTime>(0, now - sl.build_start_time));
            const double den = static_cast<double>(sl.build_complete_time - sl.build_start_time);
            item.progress = static_cast<float>(std::clamp(num / den, 0.0, 1.0));
        }
        items.push_back(item);
    }

    // Decoraciones contextuales: árboles en bordes vacíos y campamento de guarnición si hay tropas
    if (garrison_units > 0) {
        IsoRenderItem camp;
        camp.gx = 2;
        camp.gy = 4;
        camp.depth = camp.gx + camp.gy;
        camp.parcel_index = 0xFFU;
        camp.sprite = IsoSpriteId::GarrisonCamp;
        items.push_back(camp);
    }

    static constexpr int kDecoCoords[3][2] = {{0, 0}, {0, 4}, {4, 0}};
    for (int d = 0; d < 3; ++d) {
        const int gx = kDecoCoords[d][0];
        const int gy = kDecoCoords[d][1];
        if (wp.is_coastal && gx == 4) continue;
        IsoRenderItem tree;
        tree.gx = gx;
        tree.gy = gy;
        tree.depth = gx + gy;
        tree.parcel_index = 0xFFU;
        tree.sprite = IsoSpriteId::PineTree;
        items.push_back(tree);
    }

    std::stable_sort(items.begin(), items.end(), [](const IsoRenderItem& a, const IsoRenderItem& b) {
        if (a.depth != b.depth) return a.depth < b.depth;
        return a.gx < b.gx;
    });
    return items;
}

IsoPickResult IsoCityRenderer::pick_parcel(
    const IsoCamera& cam,
    const ProvinceState& ps,
    const world::Province& wp,
    std::int32_t garrison_units,
    simulation::WorldTime now,
    int mouse_x,
    int mouse_y) const noexcept {
    IsoPickResult res;
    if (mouse_x < cam.viewport_x || mouse_x >= cam.viewport_x + cam.viewport_w ||
        mouse_y < cam.viewport_y || mouse_y >= cam.viewport_y + cam.viewport_h) {
        return res;
    }

    const int zoom = std::clamp(cam.zoom, 1, 3);
    const auto items = build_scene_items(ps, wp, garrison_units, now);

    // 1. Comprobar primero edificios en orden inverso al dibujado (primer plano -> fondo) usando máscara alfa
    for (auto it = items.rbegin(); it != items.rend(); ++it) {
        if (it->parcel_index >= kMaxProvinceParcels) continue;
        int cx = 0;
        int cy = 0;
        grid_to_screen(cam, it->gx, it->gy, cx, cy);
        const int sx0 = cx - kAnchorX * zoom;
        const int sy0 = cy - kAnchorY * zoom;
        const int lx = (mouse_x - sx0) / zoom;
        const int ly = (mouse_y - sy0) / zoom;
        if (lx >= 0 && ly >= 0 && lx < kIsoSpriteCellW && ly < kIsoSpriteCellH) {
            if (sprite_pixel_opaque(it->sprite, lx, ly) ||
                (it->under_construction && sprite_pixel_opaque(IsoSpriteId::Scaffolding, lx, ly))) {
                res.hit = true;
                res.parcel_index = it->parcel_index;
                res.hit_building_sprite = true;
                return res;
            }
        }
    }

    // 2. Comprobar rombos de parcelas vacías u ocupadas en el suelo
    int gx = -1;
    int gy = -1;
    if (screen_to_grid_diamond(cam, mouse_x, mouse_y, gx, gy)) {
        const auto& layout = default_parcel_layout();
        for (std::size_t p = 0; p < kMaxProvinceParcels; ++p) {
            if (layout[p].gx == gx && layout[p].gy == gy) {
                if (layout[p].is_coastal_dock && !wp.is_coastal) {
                    continue;
                }
                res.hit = true;
                res.parcel_index = static_cast<std::uint8_t>(p);
                res.hit_building_sprite = false;
                return res;
            }
        }
    }
    return res;
}

void IsoCityRenderer::render_scene(
    SDL_Renderer* renderer,
    const IsoCamera& cam,
    const ProvinceState& ps,
    const world::Province& wp,
    std::int32_t garrison_units,
    simulation::WorldTime now,
    std::uint64_t anim_tick,
    std::uint8_t hovered_parcel,
    std::uint8_t selected_parcel) const noexcept {
#if defined(ENGINE_HAS_SDL2) || defined(__EMSCRIPTEN__)
    if (!initialized_ || renderer == nullptr || atlas_tex_ == nullptr) return;

    const SDL_Rect clip = {cam.viewport_x, cam.viewport_y, cam.viewport_w, cam.viewport_h};
    SDL_RenderSetClipRect(renderer, &clip);

    // Fondo atmosférico sobrio de mapa/ciudad 1908
    SDL_SetRenderDrawColor(renderer, 30, 38, 34, 255);
    SDL_RenderFillRect(renderer, &clip);

    const int zoom = std::clamp(cam.zoom, 1, 3);
    const auto& layout = default_parcel_layout();
    const bool has_rail = false;
    (void)has_rail;
    const bool rail_active = ps.slots[5].is_active();

    auto draw_sprite_at = [&](IsoSpriteId id, int cx, int cy, int dy_offset = 0) {
        int ax = 0;
        int ay = 0;
        sprite_atlas_rect(id, ax, ay);
        SDL_Rect src = {ax, ay, kIsoSpriteCellW, kIsoSpriteCellH};
        SDL_Rect dst = {cx - kAnchorX * zoom, cy - kAnchorY * zoom + dy_offset * zoom,
                        kIsoSpriteCellW * zoom, kIsoSpriteCellH * zoom};
        SDL_RenderCopy(renderer, atlas_tex_, &src, &dst);
    };

    // Pasada 1: Terreno y parcelas base ordenadas por profundidad (gx + gy)
    for (int depth = 0; depth <= (kIsoGridSize - 1) * 2; ++depth) {
        for (int gx = 0; gx < kIsoGridSize; ++gx) {
            const int gy = depth - gx;
            if (gy < 0 || gy >= kIsoGridSize) continue;
            int cx = 0;
            int cy = 0;
            grid_to_screen(cam, gx, gy, cx, cy);

            IsoSpriteId ground = IsoSpriteId::TileGrass;
            std::uint8_t parcel_idx = 0xFFU;
            for (std::size_t p = 0; p < kMaxProvinceParcels; ++p) {
                if (layout[p].gx == gx && layout[p].gy == gy) {
                    parcel_idx = static_cast<std::uint8_t>(p);
                    break;
                }
            }

            if (wp.is_coastal && gx == 4) {
                ground = IsoSpriteId::TileSeaQuay;
            } else if ((gx == 0 && gy >= 1 && gy <= 3) || (rail_active && gy == 2 && gx <= 2)) {
                ground = IsoSpriteId::TileRail;
            } else if (gx >= 1 && gx <= 3 && gy >= 1 && gy <= 3) {
                ground = IsoSpriteId::TilePlaza;
            }
            if (parcel_idx > 0U && parcel_idx < kMaxProvinceParcels) {
                if (!(layout[parcel_idx].is_coastal_dock && !wp.is_coastal) && !ps.slots[parcel_idx].occupied) {
                    ground = IsoSpriteId::TileEmptyParcel;
                }
            }

            draw_sprite_at(ground, cx, cy);
            if (wp.is_coastal && gx == 4 && ((anim_tick / 18ULL + static_cast<std::uint64_t>(gy)) % 2ULL == 0ULL)) {
                draw_sprite_at(IsoSpriteId::WaterRipple, cx + 6 * zoom, cy + 2 * zoom);
            }
            if (parcel_idx != 0xFFU && (parcel_idx == selected_parcel || parcel_idx == hovered_parcel)) {
                draw_sprite_at(IsoSpriteId::SelectHalo, cx, cy);
            }
        }
    }

    // Pasada 2: Edificios, andamios, animaciones discretas y barras de obra
    const auto items = build_scene_items(ps, wp, garrison_units, now);
    for (const IsoRenderItem& it : items) {
        int cx = 0;
        int cy = 0;
        grid_to_screen(cam, it.gx, it.gy, cx, cy);

        if (it.destroyed) {
            SDL_SetTextureColorMod(atlas_tex_, 120, 96, 90);
        } else if (it.disabled) {
            SDL_SetTextureColorMod(atlas_tex_, 135, 140, 148);
        } else if (it.suspended) {
            SDL_SetTextureColorMod(atlas_tex_, 178, 162, 126);
        }
        draw_sprite_at(it.sprite, cx, cy);
        if (it.destroyed || it.disabled || it.suspended) {
            SDL_SetTextureColorMod(atlas_tex_, 255, 255, 255);
        }
        if (it.damaged) {
            draw_sprite_at(IsoSpriteId::DamageOverlay, cx, cy);
        }
        if (!it.under_construction && (it.destroyed || it.disabled || it.suspended)) {
            const int bw = 20 * zoom;
            const int bx = cx - bw / 2;
            const int by = cy - 40 * zoom;
            SDL_Rect bg = {bx - 1, by - 1, bw + 2, 4 * zoom + 2};
            SDL_SetRenderDrawColor(renderer, 16, 18, 20, 235);
            SDL_RenderFillRect(renderer, &bg);
            SDL_Rect fg = {bx, by, bw, 4 * zoom};
            if (it.destroyed) {
                SDL_SetRenderDrawColor(renderer, 204, 58, 52, 255);
            } else if (it.suspended) {
                SDL_SetRenderDrawColor(renderer, 224, 174, 62, 255);
            } else {
                SDL_SetRenderDrawColor(renderer, 128, 138, 150, 255);
            }
            SDL_RenderFillRect(renderer, &fg);
        }
        if (it.under_construction) {
            draw_sprite_at(IsoSpriteId::Scaffolding, cx, cy);
            // Barra de progreso sobre obra
            const int bw = 32 * zoom;
            const int bx = cx - bw / 2;
            const int by = cy - 42 * zoom;
            SDL_Rect bg = {bx - 1, by - 1, bw + 2, 5 * zoom + 2};
            SDL_SetRenderDrawColor(renderer, 20, 22, 24, 230);
            SDL_RenderFillRect(renderer, &bg);
            const int fill_w = std::max(2, static_cast<int>(static_cast<float>(bw) * it.progress));
            SDL_Rect fg = {bx, by, fill_w, 5 * zoom};
            SDL_SetRenderDrawColor(renderer, 232, 186, 62, 255);
            SDL_RenderFillRect(renderer, &fg);
        }
        if (it.show_smoke) {
            const int frame = static_cast<int>((anim_tick / 10ULL + static_cast<std::uint64_t>(it.gx)) % 4ULL);
            draw_sprite_at(IsoSpriteId::SmokePuff, cx - 2 * zoom, cy - (26 + frame * 3) * zoom);
        }
        if (it.parcel_index == 0U) {
            // Bandera de estabilidad sobre el Ayuntamiento según moral provincial
            draw_sprite_at(IsoSpriteId::FlagBanner, cx + 10 * zoom, cy - 28 * zoom);
            const int wave = static_cast<int>((anim_tick / 8ULL) % 2ULL);
            SDL_Rect flag = {cx + 12 * zoom, cy - (42 - wave) * zoom, 8 * zoom, 5 * zoom};
            if (it.morale >= 70) {
                SDL_SetRenderDrawColor(renderer, 64, 178, 86, 255);
            } else if (it.morale >= 33) {
                SDL_SetRenderDrawColor(renderer, 224, 168, 54, 255);
            } else {
                SDL_SetRenderDrawColor(renderer, 206, 56, 52, 255);
            }
            SDL_RenderFillRect(renderer, &flag);
        }
    }

    SDL_RenderSetClipRect(renderer, nullptr);
#else
    (void)renderer;
    (void)cam;
    (void)ps;
    (void)wp;
    (void)garrison_units;
    (void)now;
    (void)anim_tick;
    (void)hovered_parcel;
    (void)selected_parcel;
#endif
}

} // namespace engine::province
