#ifndef ENGINE_WORLD_WORLD_TYPES_HPP
#define ENGINE_WORLD_WORLD_TYPES_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "engine/graphics/types.hpp"

namespace engine::world {

constexpr std::uint16_t kNoProvince = 0xFFFFU;
constexpr std::uint8_t kNoNation = 0xFFU;
constexpr std::uint8_t kNationCount = 6U;

/// Configurable parameters driving the 10-stage procedural world pipeline.
/// Stored alongside the seed so any world can be reproduced identically.
struct GenerationParams {
    std::uint64_t seed = 1001ULL;

    /// Resolución lógica de la textura del mapa horneada tras generar.
    int width = 640;
    int height = 304;

    /// Cantidad objetivo de provincias (~40).
    int target_provinces = 40;

    /// Iteraciones de relajación de Lloyd para equilibrar áreas provinciales.
    int lloyd_iterations = 3;

    /// Umbral de nivel del mar aplicado al campo normalizado (0..1).
    float sea_level = 0.45f;

    /// Frecuencia del ruido continental (menor = masas más amplias).
    float continent_frequency = 2.65f;

    /// Fuerza de deformación de costas (penínsulas, cabos y bahías pronunciadas).
    float coast_warp_strength = 0.72f;

    /// Fuerza de los golfos y bahías abiertos excavados (0 = desactivado).
    float gulf_strength = 0.76f;

    /// Fuerza de deformación de fronteras internas (evita líneas rectas).
    float border_warp_strength = 18.0f;

    /// Frecuencia de ruido para deformación de fronteras internas.
    float border_warp_frequency = 0.028f;

    /// Tamaño mínimo de isla en píxeles (conserva islas costeras razonables).
    int min_island_pixels = 650;

    /// Tamaño mínimo de cuerpo de agua interior en píxeles.
    int min_lake_pixels = 300;

    /// Fuerza de ajuste de pesos en Lloyd (equilibra tamaños provinciales).
    float area_balance_strength = 0.36f;
};

/// One of the 6 initial nations in the European-inspired regional scenario.
struct Nation {
    std::uint8_t id = kNoNation;
    std::string name;
    graphics::Color color = {};
    graphics::Color accent_color = {};
    std::uint16_t anchor_province_id = kNoProvince;
    std::vector<std::uint16_t> provinces;
    float center_x = 0.0f;
    float center_y = 0.0f;
    std::uint32_t total_area = 0;
};

/// Neighbor relationship recording exact shared border length in pixels
/// and centroid crossing coordinate `(border_x, border_y)`.
struct ProvinceNeighbor {
    std::uint16_t province_id = kNoProvince;
    std::uint32_t border_length = 0;
    float border_x = 0.0f;
    float border_y = 0.0f;
    bool has_border_point = false;
};

/// Single generated territorial province.
struct Province {
    std::uint16_t id = kNoProvince;
    std::string name;
    std::uint8_t nation_id = kNoNation;
    std::uint16_t landmass_id = 0;
    float center_x = 0.0f;
    float center_y = 0.0f;
    std::uint32_t area_pixels = 0;
    int min_x = 0;
    int min_y = 0;
    int max_x = 0;
    int max_y = 0;
    bool is_coastal = false;
    /// Subtle deterministic shade offset (-1, 0, +1) to distinguish adjacent provinces.
    std::int8_t shade_variant = 0;
    std::vector<ProvinceNeighbor> neighbors;
    /// Simplified border/coast geometry cache (optional line segments or contour points).
    std::vector<std::uint32_t> border_pixel_indices;
};

/// Automated quality & geographic validation summary produced after generation.
struct WorldValidationReport {
    bool valid = false;
    int province_count = 0;
    int nation_count = 0;
    int landmass_count = 0;
    float land_ratio = 0.0f;
    std::uint32_t min_province_area = 0;
    std::uint32_t max_province_area = 0;
    float mean_province_area = 0.0f;
    float area_max_to_min_ratio = 0.0f;
    float area_stddev_ratio = 0.0f;
    int disconnected_provinces = 0;
    int disconnected_nations = 0;
    int empty_provinces = 0;
    int empty_nations = 0;
    std::uint32_t coastline_pixels = 0;
    std::uint32_t provincial_border_pixels = 0;
    std::uint32_t national_border_pixels = 0;
    std::uint64_t generation_time_us = 0;
    int provinces_per_nation[kNationCount] = {};
};

/// Rendering toggle flags for baking the world map into a cached RGBA32 pixel buffer.
struct MapRenderOptions {
    bool show_provincial_borders = true;
    bool show_national_borders = true;
    std::uint16_t hovered_province = kNoProvince;
    std::uint16_t selected_province = kNoProvince;
};

/// Complete generated regional world kept in memory once per seed.
struct WorldMap {
    GenerationParams params = {};
    int width = 0;
    int height = 0;

    /// Raw elevation sample per pixel (0..1, useful for relief & coastal shelves).
    std::vector<float> elevation;
    /// Land mask: 1 = land, 0 = water.
    std::vector<std::uint8_t> land_mask;
    /// Continental/island component ID per land pixel (0 = water, 1+ = landmass).
    std::vector<std::uint16_t> landmass_id;
    /// Distance in pixels from nearest land cell (used for shallow coastal water bands).
    std::vector<std::uint8_t> water_distance;
    /// Province ownership per pixel (kNoProvince = water).
    std::vector<std::uint16_t> province_map;

    std::vector<Province> provinces;
    std::vector<Nation> nations;
    WorldValidationReport report = {};

    std::uint16_t province_at(int x, int y) const noexcept {
        if (x < 0 || y < 0 || x >= width || y >= height) {
            return kNoProvince;
        }
        return province_map[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                            static_cast<std::size_t>(x)];
    }

    bool is_land(int x, int y) const noexcept {
        if (x < 0 || y < 0 || x >= width || y >= height) {
            return false;
        }
        return land_mask[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                         static_cast<std::size_t>(x)] != 0;
    }

    std::uint8_t nation_at(int x, int y) const noexcept {
        const std::uint16_t pid = province_at(x, y);
        if (pid == kNoProvince || pid >= provinces.size()) {
            return kNoNation;
        }
        return provinces[pid].nation_id;
    }
};

} // namespace engine::world

#endif // ENGINE_WORLD_WORLD_TYPES_HPP
