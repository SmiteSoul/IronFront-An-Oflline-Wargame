#ifndef ENGINE_PROVINCE_ISO_CITY_RENDERER_HPP
#define ENGINE_PROVINCE_ISO_CITY_RENDERER_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "engine/province/province_manager.hpp"

struct SDL_Renderer;
struct SDL_Texture;

namespace engine::province {

constexpr int kIsoAtlasSize = 512;
constexpr int kIsoSpriteCellW = 80;
constexpr int kIsoSpriteCellH = 80;
constexpr int kIsoSpriteCols = 6;
constexpr int kIsoSpriteRows = 6;
constexpr int kIsoTileHalfW = 36;
constexpr int kIsoTileHalfH = 18;
constexpr int kIsoGridSize = 5;

/// Identificadores fijos de sprites dentro del atlas RGBA32 único de 512x512 (~1 MB VRAM).
enum class IsoSpriteId : std::uint8_t {
    TileGrass = 0,
    TilePlaza = 1,
    TileRail = 2,
    TileSeaQuay = 3,
    TileEmptyParcel = 4,
    Scaffolding = 5,

    TownHall = 6,
    CapitalPalace = 7,
    RecruitingOffice = 8,
    BarracksLv1 = 9,
    BarracksLv2 = 10,
    DamageOverlay = 11,

    FactoryLv1 = 12,
    FactoryLv2 = 13,
    FactoryLv3 = 14,
    FactoryLv4 = 15,
    RailStation = 16,
    PineTree = 17,

    FortressLv1 = 18,
    FortressLv2 = 19,
    FortressLv3 = 20,
    FortressLv4 = 21,
    FortressLv5 = 22,
    SelectHalo = 23,

    HarborDock = 24,
    AerodromeHangar = 25,
    GarrisonCamp = 26,
    SmokePuff = 27,
    FlagBanner = 28,
    WaterRipple = 29,

    Count = 30
};

/// Elemento dibujable ordenado por profundidad isométrica `(gx + gy)` con datos para picking.
struct IsoRenderItem {
    std::int32_t gx = 0;
    std::int32_t gy = 0;
    std::int32_t depth = 0;
    std::uint8_t parcel_index = 0xFFU; // 0..7 si es seleccionable; 0xFF = decoración
    IsoSpriteId sprite = IsoSpriteId::TileGrass;
    bool under_construction = false;
    bool damaged = false;
    bool disabled = false;
    bool suspended = false;
    bool destroyed = false;
    bool show_smoke = false;
    bool is_capital = false;
    std::int32_t morale = 85;
    float progress = 0.0f;
};

/// Cámara 2D específica de la vista isométrica provincial (desplazamiento + zoom entero).
struct IsoCamera {
    int viewport_x = 256;
    int viewport_y = 22;
    int viewport_w = 448;
    int viewport_h = 490;
    int zoom = 1;       // 1 o 2 (múltiplo entero para pixel art nítido)
    float pan_x = 0.0f;
    float pan_y = 0.0f;

    void reset() noexcept {
        zoom = 1;
        pan_x = 0.0f;
        pan_y = 0.0f;
    }
};

/// Resultado del picking interactivo con ratón sobre la ciudad isométrica.
struct IsoPickResult {
    bool hit = false;
    std::uint8_t parcel_index = 0xFFU;
    bool hit_building_sprite = false;
};

/// Renderizador 2D isométrico basado en atlas único RGBA32 de CPU/SDL2 (cero SDL_RENDERER_TARGETTEXTURE).
class IsoCityRenderer {
public:
    IsoCityRenderer() = default;
    ~IsoCityRenderer() noexcept;

    IsoCityRenderer(const IsoCityRenderer&) = delete;
    IsoCityRenderer& operator=(const IsoCityRenderer&) = delete;

    /// Genera el atlas pixel art una sola vez en CPU y sube la textura SDL única (si renderer != nullptr).
    bool initialize(SDL_Renderer* renderer) noexcept;
    void shutdown() noexcept;

    bool is_initialized() const noexcept { return initialized_; }
    std::size_t atlas_vram_bytes() const noexcept {
        return initialized_ ? static_cast<std::size_t>(kIsoAtlasSize * kIsoAtlasSize * 4) : 0U;
    }

    /// Proyección isométrica 2:1 mundo -> pantalla y pantalla -> mundo (rejilla flotante).
    static void grid_to_screen(
        const IsoCamera& cam,
        int gx,
        int gy,
        int& out_cx,
        int& out_cy) noexcept;

    static bool screen_to_grid_diamond(
        const IsoCamera& cam,
        int sx,
        int sy,
        int& out_gx,
        int& out_gy) noexcept;

    /// Construye la lista ordenada por profundidad de la ciudad para una provincia dada.
    std::vector<IsoRenderItem> build_scene_items(
        const ProvinceState& ps,
        const world::Province& wp,
        std::int32_t garrison_units,
        simulation::WorldTime now) const noexcept;

    /// Picking por orden inverso de pintado + máscara alfa real + rombo de parcela vacía.
    IsoPickResult pick_parcel(
        const IsoCamera& cam,
        const ProvinceState& ps,
        const world::Province& wp,
        std::int32_t garrison_units,
        simulation::WorldTime now,
        int mouse_x,
        int mouse_y) const noexcept;

    /// Renderiza la escena isométrica completa en SDL2 dentro de `cam.viewport_*`.
    void render_scene(
        SDL_Renderer* renderer,
        const IsoCamera& cam,
        const ProvinceState& ps,
        const world::Province& wp,
        std::int32_t garrison_units,
        simulation::WorldTime now,
        std::uint64_t anim_tick,
        std::uint8_t hovered_parcel,
        std::uint8_t selected_parcel) const noexcept;

    /// Acceso de solo lectura al atlas de píxeles RGBA32 (útil para pruebas deterministas sin ventana).
    bool sprite_pixel_opaque(IsoSpriteId id, int lx, int ly) const noexcept;
    static void sprite_atlas_rect(IsoSpriteId id, int& out_x, int& out_y) noexcept;

private:
    void generate_atlas_pixels() noexcept;
    void put_px(IsoSpriteId id, int x, int y, std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a = 255) noexcept;
    void fill_rect(IsoSpriteId id, int x, int y, int w, int h, std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a = 255) noexcept;
    void draw_iso_diamond(IsoSpriteId id, int cx, int cy, int hw, int hh,
                          std::uint8_t r1, std::uint8_t g1, std::uint8_t b1,
                          std::uint8_t r2, std::uint8_t g2, std::uint8_t b2,
                          bool edge_hi = false) noexcept;
    void draw_iso_box(IsoSpriteId id, int cx, int base_y, int hw, int hh, int h_wall,
                      std::uint8_t top_r, std::uint8_t top_g, std::uint8_t top_b,
                      std::uint8_t left_r, std::uint8_t left_g, std::uint8_t left_b,
                      std::uint8_t right_r, std::uint8_t right_g, std::uint8_t right_b) noexcept;
    void draw_iso_gable_roof(IsoSpriteId id, int cx, int roof_base_y, int hw, int hh, int ridge_h,
                             std::uint8_t r_l, std::uint8_t g_l, std::uint8_t b_l,
                             std::uint8_t r_r, std::uint8_t g_r, std::uint8_t b_r) noexcept;

    static IsoSpriteId sprite_for_slot(const ProvinceBuildingSlot& slot, bool is_capital) noexcept;

    SDL_Texture* atlas_tex_ = nullptr;
    std::vector<std::uint8_t> atlas_rgba_; // 512x512x4 CPU copy (permite alpha hit-testing exacto)
    bool initialized_ = false;
};

} // namespace engine::province

#endif // ENGINE_PROVINCE_ISO_CITY_RENDERER_HPP
