#ifndef ENGINE_GEO_GEO_PROJECTOR_HPP
#define ENGINE_GEO_GEO_PROJECTOR_HPP

#include <cstdint>
#include <vector>

#include "engine/core/error.hpp"
#include "engine/geo/geo_types.hpp"
#include "engine/world/world_types.hpp"

namespace engine::geo {

/// Proyección equirectangular compensada por coseno de latitud media para mantener
/// proporciones geográficas auténticas dentro del lienzo del mapa (ej. 640x304).
struct GeoProjection {
    float min_lon = 5.5f;
    float max_lon = 15.5f;
    float min_lat = 47.0f;
    float max_lat = 55.2f;
    float cos_mid_lat = 0.628f;
    float pixels_per_deg = 36.0f;
    float offset_x = 0.0f;
    float offset_y = 0.0f;
    int width = 640;
    int height = 304;

    void fit_bounds(
        float bbox_min_lon,
        float bbox_min_lat,
        float bbox_max_lon,
        float bbox_max_lat,
        int map_width,
        int map_height,
        float margin_ratio = 0.06f) noexcept;

    void lonlat_to_map(float lon, float lat, float& out_x, float& out_y) const noexcept;
    void map_to_lonlat(float mx, float my, float& out_lon, float& out_lat) const noexcept;
};

struct ProjectedRiverLine {
    std::string name;
    std::uint8_t importance = 1;
    std::vector<std::pair<int, int>> points;
};

struct ProjectedCityMarker {
    std::uint32_t city_idx = 0;
    int mx = 0;
    int my = 0;
};

struct ProjectedResourceMarker {
    std::uint32_t resource_idx = 0;
    int mx = 0;
    int my = 0;
};

struct MountainSpriteMarker {
    int mx = 0;
    int my = 0;
    std::uint8_t variant = 0; // 0..2 silueta pixel art
    bool high_peak = false;   // true => cumbre nevada
};

/// Metadatos por provincia generada en Modo Mundo Real para vincular cada
/// región jugable del WorldMap con su registro geográfico real (o indicar si
/// procede de una subdivisión aproximada derivada).
struct RealProvinceBinding {
    std::uint16_t world_province_id = world::kNoProvince;
    std::uint32_t source_region_id = kInvalidGeoId;
    bool is_approximation = false;
    bool is_auxiliary = false;
    BoundaryQuality quality_category = BoundaryQuality::PendingVerification;
    PoliticalStatus political_status = PoliticalStatus::SovereignState;
    std::uint16_t source_idx = 0;
    std::string suzerain_name;
    std::string approx_label_es;
    std::string provenance_note_es;
};

/// Contexto completo proyectado para renderizado e inspección del escenario real activo.
struct RealMapContext {
    std::int32_t year = 2026;
    AdminDetailLevel detail_level = AdminDetailLevel::Admin1;
    GeoProjection projection = {};
    std::vector<RealProvinceBinding> province_bindings;
    /// Máscara booleana auxiliar para contexto de países vecinos (1 = tierra extranjera vecina).
    std::vector<std::uint8_t> neighbor_land_mask;
    std::vector<std::uint8_t> neighbor_border_mask;
    /// Máscara cacheada de ríos (evita re-rasterizar polilíneas en cada redibujo del mapa).
    std::vector<std::uint8_t> river_mask;
    std::vector<ProjectedRiverLine> rivers;
    std::vector<ProjectedCityMarker> cities;
    std::vector<ProjectedResourceMarker> resources;
    /// Marcadores deterministas de sprites decorativos de montaña sobre zonas elevadas.
    std::vector<MountainSpriteMarker> mountain_sprites;

    const RealProvinceBinding* find_binding(std::uint16_t province_id) const noexcept {
        if (province_id < province_bindings.size()) {
            return &province_bindings[province_id];
        }
        return nullptr;
    }
};

/// Convierte un período y nivel administrativo de `RealCountryPack` en un
/// `world::WorldMap` y un `RealMapContext` listos para renderizado y simulación,
/// conservando las geometrías y métricas originales intactas en `period`.
core::Error build_real_world_map(
    const RealScenarioPeriod& period,
    AdminDetailLevel requested_level,
    bool use_original_geometry,
    int map_width,
    int map_height,
    world::WorldMap& out_world,
    RealMapContext& out_ctx) noexcept;

/// Hornea el búfer RGBA32 del mapa en Modo Mundo Real respetando capas visibles
/// (países vecinos, fronteras nacionales, fronteras regionales, ríos, selección).
core::Error bake_real_world_map_buffer(
    const world::WorldMap& world,
    const RealMapContext& ctx,
    const RealMapLayerOptions& layers,
    std::uint16_t hovered_province,
    std::uint16_t selected_province,
    std::vector<std::uint32_t>& out_rgba32) noexcept;

/// Hornea el búfer RGBA32 directamente a resolución de pantalla para la cámara actual
/// (re-proyectando polígonos y ríos vectoriales para fronteras finas de 1 px en cualquier zoom).
core::Error bake_real_world_viewport_buffer(
    const RealScenarioPeriod& period,
    const world::WorldMap& world,
    const RealMapContext& ctx,
    const RealMapLayerOptions& layers,
    float cam_x,
    float cam_y,
    int zoom,
    int view_w,
    int view_h,
    std::uint16_t hovered_province,
    std::uint16_t selected_province,
    std::vector<std::uint32_t>& out_rgba32,
    std::vector<std::uint16_t>& scratch_pid,
    std::vector<std::uint32_t>& scratch_country,
    std::vector<std::uint8_t>& scratch_neighbor) noexcept;

/// Prueba de pertenencia punto-en-polígono sobre la geometría original o simplificada.
bool point_in_polyset(float lon, float lat, const PolySet& polys) noexcept;

} // namespace engine::geo

#endif // ENGINE_GEO_GEO_PROJECTOR_HPP
