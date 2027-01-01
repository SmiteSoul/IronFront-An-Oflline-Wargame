#include "engine/geo/geo_projector.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <unordered_map>

#include "engine/graphics/types.hpp"

namespace engine::geo {

namespace {

constexpr float kPi = 3.14159265358979323846f;

graphics::Color blend_shade(graphics::Color base, int delta) noexcept {
    const auto clamp_u8 = [](int v) noexcept -> std::uint8_t {
        return static_cast<std::uint8_t>(std::clamp(v, 0, 255));
    };
    return graphics::Color{
        clamp_u8(static_cast<int>(base.r) + delta),
        clamp_u8(static_cast<int>(base.g) + delta),
        clamp_u8(static_cast<int>(base.b) + delta),
        255U
    };
}

float ridge_band(
    float lon, float lat,
    float lon0, float lat0,
    float lon1, float lat1,
    float sigma_perp, float sigma_end) noexcept {
    const float vx = lon1 - lon0;
    const float vy = lat1 - lat0;
    const float len2 = vx * vx + vy * vy;
    if (len2 <= 1e-6f) {
        const float dx = (lon - lon0) / std::max(0.1f, sigma_perp);
        const float dy = (lat - lat0) / std::max(0.1f, sigma_perp);
        return std::exp(-(dx * dx + dy * dy));
    }
    const float wx = lon - lon0;
    const float wy = lat - lat0;
    const float t = (wx * vx + wy * vy) / len2;
    const float tc = std::clamp(t, 0.0f, 1.0f);
    const float px = lon0 + tc * vx;
    const float py = lat0 + tc * vy;
    const float dx = lon - px;
    const float dy = lat - py;
    const float d_perp2 = (dx * dx + dy * dy) / std::max(0.04f, sigma_perp * sigma_perp);
    float end_falloff = 0.0f;
    if (t < 0.0f) {
        const float e = (-t * std::sqrt(len2)) / std::max(0.1f, sigma_end);
        end_falloff = e * e;
    } else if (t > 1.0f) {
        const float e = ((t - 1.0f) * std::sqrt(len2)) / std::max(0.1f, sigma_end);
        end_falloff = e * e;
    }
    return std::exp(-(d_perp2 + end_falloff));
}

float compute_historical_elevation(float lon, float lat) noexcept {
    float elev = 0.52f;
    // Principales sistemas orográficos europeos, mediterráneos, anatólicos y del Cáucaso
    elev += 0.41f * ridge_band(lon, lat, 6.4f, 45.2f, 15.2f, 47.4f, 1.35f, 1.2f);   // Alpes
    elev += 0.34f * ridge_band(lon, lat, -1.8f, 42.9f, 2.9f, 42.4f, 0.78f, 0.8f);   // Pirineos
    elev += 0.26f * ridge_band(lon, lat, -6.5f, 42.9f, -2.5f, 42.8f, 0.88f, 0.9f);  // Cordillera Cantábrica
    elev += 0.27f * ridge_band(lon, lat, -4.2f, 37.1f, -2.2f, 37.6f, 0.78f, 0.8f);  // Béticas / Sierra Nevada
    elev += 0.22f * ridge_band(lon, lat, -5.2f, 40.3f, -1.5f, 40.8f, 1.35f, 1.1f);  // Sistema Central / Ibérico
    elev += 0.25f * ridge_band(lon, lat, 2.2f, 44.6f, 4.4f, 46.2f, 1.20f, 1.0f);    // Macizo Central
    elev += 0.24f * ridge_band(lon, lat, 6.8f, 47.8f, 8.3f, 48.6f, 0.95f, 0.8f);    // Vosgos y Selva Negra
    elev += 0.29f * ridge_band(lon, lat, 9.5f, 44.3f, 15.8f, 39.2f, 0.95f, 0.9f);   // Apeninos
    elev += 0.32f * ridge_band(lon, lat, 18.2f, 49.3f, 25.5f, 48.0f, 1.15f, 1.0f);  // Cárpatos Occidentales/Orientales
    elev += 0.30f * ridge_band(lon, lat, 25.5f, 48.0f, 22.8f, 45.3f, 1.05f, 0.9f);  // Cárpatos Meridionales
    elev += 0.29f * ridge_band(lon, lat, 14.5f, 45.2f, 20.6f, 42.1f, 1.10f, 1.0f);  // Alpes Dináricos
    elev += 0.27f * ridge_band(lon, lat, 20.6f, 42.1f, 22.4f, 38.7f, 0.95f, 0.9f);  // Pindo / Grecia
    elev += 0.27f * ridge_band(lon, lat, 22.6f, 42.8f, 26.8f, 42.7f, 0.88f, 0.8f);  // Balcanes / Ródope
    elev += 0.34f * ridge_band(lon, lat, 6.2f, 60.2f, 17.5f, 68.5f, 1.50f, 1.3f);   // Alpes Escandinavos
    elev += 0.26f * ridge_band(lon, lat, -5.6f, 56.4f, -3.2f, 57.9f, 0.92f, 0.8f);  // Tierras Altas de Escocia
    elev += 0.43f * ridge_band(lon, lat, 39.2f, 43.7f, 48.2f, 41.2f, 1.25f, 1.1f);  // Gran Cáucaso
    elev += 0.31f * ridge_band(lon, lat, 29.5f, 37.1f, 41.5f, 38.2f, 1.35f, 1.2f);  // Montes Tauro / Meseta Anatolia
    elev += 0.29f * ridge_band(lon, lat, 32.5f, 41.1f, 42.2f, 40.7f, 1.10f, 1.0f);  // Montes Pónticos
    elev += 0.30f * ridge_band(lon, lat, -7.8f, 31.4f, 6.2f, 35.8f, 1.35f, 1.2f);   // Cordillera del Atlas
    elev += 0.29f * ridge_band(lon, lat, 58.6f, 52.5f, 60.2f, 64.5f, 1.35f, 1.3f);  // Montes Urales

    // Microtextura orográfica determinista para evitar llanuras planas sin variar siluetas
    const float micro =
        0.020f * std::sin(lon * 1.45f + lat * 0.85f) * std::cos(lat * 1.75f - lon * 0.65f) +
        0.012f * std::sin(lon * 3.10f - lat * 2.40f);
    return std::clamp(elev + micro, 0.50f, 0.98f);
}

inline std::uint32_t hash_2d(int x, int y) noexcept {
    std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393U +
                      static_cast<std::uint32_t>(y) * 668265263U;
    h = (h ^ (h >> 13U)) * 1274126177U;
    return h ^ (h >> 16U);
}

/// Dibuja un sprite cartográfico de montaña en píxel art dentro del búfer horneado,
/// respetando fronteras nacionales, costas y ríos para mantener nitidez absoluta.
void stamp_mountain_sprite(
    const world::WorldMap& world,
    const RealMapContext& ctx,
    const RealMapLayerOptions& layers,
    const MountainSpriteMarker& m,
    std::vector<std::uint32_t>& out_rgba32) noexcept {
    // 3 variantes compactas y discretas de sombreado orográfico (sin pirámides toscas)
    static constexpr int kVarH[3] = {5, 4, 5};
    static constexpr int kVarW[3] = {9, 9, 9};
    static constexpr const char* kVar0[5] = {
        "....O....",
        "...OLS...",
        "..OLLSS..",
        ".OLLLSSS.",
        "........."
    };
    static constexpr const char* kVar1[4] = {
        "..O...O..",
        ".OLS.OLS.",
        "OLLSSOLSS",
        "........."
    };
    static constexpr const char* kVar2[5] = {
        "....N....",
        "...OLS...",
        ".O.LLSSO.",
        "OLSLLSSSO",
        "........."
    };

    const int vi = static_cast<int>(m.variant % 3U);
    const int sh = kVarH[vi];
    const int sw = kVarW[vi];
    const char* const* rows = (vi == 0) ? kVar0 : ((vi == 1) ? kVar1 : kVar2);
    const int map_w = world.width;
    const int map_h = world.height;
    const int x0 = m.mx - sw / 2;
    const int y0 = m.my - sh + 2;
    const bool has_rivers = layers.show_rivers && ctx.river_mask.size() == out_rgba32.size();

    for (int ry = 0; ry < sh; ++ry) {
        const int py = y0 + ry;
        if (py <= 0 || py >= map_h - 1) continue;
        const std::size_t row_off = static_cast<std::size_t>(py) * static_cast<std::size_t>(map_w);
        const char* rstr = rows[ry];
        for (int rx = 0; rx < sw; ++rx) {
            const char ch = rstr[rx];
            if (ch == '.') continue;
            const int px = x0 + rx;
            if (px <= 0 || px >= map_w - 1) continue;
            const std::size_t idx = row_off + static_cast<std::size_t>(px);
            const std::uint16_t pid = world.province_map[idx];
            if (pid == world::kNoProvince || pid >= world.provinces.size()) continue;
            if (has_rivers && ctx.river_mask[idx] != 0U) continue;

            const std::uint16_t p_left  = world.province_map[idx - 1U];
            const std::uint16_t p_right = world.province_map[idx + 1U];
            const std::uint16_t p_up    = world.province_map[idx - static_cast<std::size_t>(map_w)];
            const std::uint16_t p_down  = world.province_map[idx + static_cast<std::size_t>(map_w)];
            if (p_left == world::kNoProvince || p_right == world::kNoProvince ||
                p_up == world::kNoProvince || p_down == world::kNoProvince) {
                continue;
            }
            const std::uint8_t my_nat = world.provinces[pid].nation_id;
            if (layers.show_country_borders &&
                ((p_right != pid && world.provinces[p_right].nation_id != my_nat) ||
                 (p_down  != pid && world.provinces[p_down].nation_id  != my_nat))) {
                continue;
            }

            const std::uint32_t cur = out_rgba32[idx];
            const graphics::Color base{
                static_cast<std::uint8_t>(cur & 0xFFU),
                static_cast<std::uint8_t>((cur >> 8U) & 0xFFU),
                static_cast<std::uint8_t>((cur >> 16U) & 0xFFU),
                255U
            };
            graphics::Color out_c = base;
            if (ch == 'O') {
                out_c = blend_shade(base, -18);
            } else if (ch == 'S') {
                out_c = blend_shade(base, -12);
            } else if (ch == 'L') {
                out_c = blend_shade(base, 11);
            } else if (ch == 'N') {
                out_c = blend_shade(base, m.high_peak ? 18 : 12);
            }
            out_rgba32[idx] = graphics::pack_rgba32(out_c);
        }
    }
}

/// Paleta sobria de atlas militar de principios del siglo XX (entidades históricas).
graphics::Color nation_palette_color(std::size_t idx) noexcept {
    static constexpr graphics::Color kPalette[30] = {
        {108, 124, 138, 255}, // 0  Imperio alemán (gris azulado prusiano)
        {182, 162, 108, 255}, // 1  Imperio austrohúngaro (ocre dorado Habsburgo)
        {118, 146, 118, 255}, // 2  Imperio ruso (verde oliva salvia)
        {166, 106, 100, 255}, // 3  Imperio otomano (terracota carmesí antiguo)
        {102, 128, 162, 255}, // 4  República francesa (azul pizarra)
        {172, 122, 126, 255}, // 5  Reino Unido (rosa imperial sobrio)
        {122, 154, 128, 255}, // 6  Reino de Italia (verde musgo)
        {188, 150, 96,  255}, // 7  Reino de España (ámbar apagado)
        {132, 148, 116, 255}, // 8  Reino de Portugal
        {168, 156, 122, 255}, // 9  Reino de Bélgica
        {184, 140, 104, 255}, // 10 Reino de los Países Bajos
        {152, 136, 128, 255}, // 11 Gran Ducado de Luxemburgo
        {156, 116, 112, 255}, // 12 Confederación Suiza
        {166, 138, 128, 255}, // 13 Reino de Dinamarca
        {136, 144, 166, 255}, // 14 Reino de Noruega
        {126, 154, 166, 255}, // 15 Reino de Suecia
        {138, 158, 142, 255}, // 16 Gran Ducado de Finlandia (autónomo)
        {146, 124, 138, 255}, // 17 Reino de Serbia
        {174, 152, 114, 255}, // 18 Reino de Rumanía
        {136, 126, 114, 255}, // 19 Principado de Montenegro
        {118, 142, 164, 255}, // 20 Reino de Grecia
        {144, 154, 112, 255}, // 21 Principado de Bulgaria (autónomo)
        {164, 144, 112, 255}, // 22 Bosnia y Herzegovina (ocup. AH)
        {120, 138, 168, 255}, // 23 Argelia francesa
        {126, 146, 170, 255}, // 24 Protectorado de Túnez
        {178, 142, 110, 255}, // 25 Sultanato de Marruecos
        {176, 134, 122, 255}, // 26 Jedivato de Egipto (ocup. británica)
        {162, 122, 120, 255}, // 27 Chipre (adm. británica)
        {148, 142, 116, 255}, // 28 Estado de Creta (autónomo)
        {150, 146, 132, 255}, // 29 Otros
    };
    return kPalette[idx % 30U];
}

void draw_line_on_mask(
    int x0, int y0, int x1, int y1,
    int width, int height,
    std::vector<std::uint8_t>& mask) noexcept {
    int dx = std::abs(x1 - x0);
    int sx = (x0 < x1) ? 1 : -1;
    int dy = -std::abs(y1 - y0);
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;
    while (true) {
        if (x0 >= 0 && x0 < width && y0 >= 0 && y0 < height) {
            mask[static_cast<std::size_t>(y0) * static_cast<std::size_t>(width) +
                 static_cast<std::size_t>(x0)] = 1U;
        }
        if (x0 == x1 && y0 == y1) {
            break;
        }
        const int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

/// Rasteriza un PolySet en una máscara/grilla usando relleno par-impar por línea de barrido
/// (respeta anillos exteriores y huecos interiores).
template <typename Setter>
void rasterize_polyset(
    const PolySet& polyset,
    const GeoProjection& proj,
    int width,
    int height,
    Setter&& set_pixel) noexcept {
    std::vector<float> intersections;
    for (const GeoPolygon& poly : polyset.polygons) {
        if (poly.rings.empty()) {
            continue;
        }
        // Precalcular anillos proyectados y caja delimitadora Y
        struct ProjRing {
            std::vector<std::pair<float, float>> pts;
        };
        std::vector<ProjRing> rings(poly.rings.size());
        float min_y = static_cast<float>(height);
        float max_y = -1.0f;
        for (std::size_t ri = 0; ri < poly.rings.size(); ++ri) {
            const auto& src = poly.rings[ri].points;
            rings[ri].pts.resize(src.size());
            for (std::size_t pi = 0; pi < src.size(); ++pi) {
                float px = 0.0f, py = 0.0f;
                proj.lonlat_to_map(src[pi].lon_deg(), src[pi].lat_deg(), px, py);
                rings[ri].pts[pi] = {px, py};
                if (ri == 0) {
                    min_y = std::min(min_y, py);
                    max_y = std::max(max_y, py);
                }
            }
        }

        const int y_start = std::max(0, static_cast<int>(std::floor(min_y)));
        const int y_end = std::min(height - 1, static_cast<int>(std::ceil(max_y)));

        for (int y = y_start; y <= y_end; ++y) {
            const float sy = static_cast<float>(y) + 0.5f;
            intersections.clear();
            for (const ProjRing& r : rings) {
                const std::size_t n = r.pts.size();
                if (n < 3U) continue;
                for (std::size_t i = 0, j = n - 1U; i < n; j = i++) {
                    const float x0 = r.pts[j].first;
                    const float y0 = r.pts[j].second;
                    const float x1 = r.pts[i].first;
                    const float y1 = r.pts[i].second;
                    if ((y0 <= sy && y1 > sy) || (y1 <= sy && y0 > sy)) {
                        const float t = (sy - y0) / (y1 - y0);
                        intersections.push_back(x0 + t * (x1 - x0));
                    }
                }
            }
            std::sort(intersections.begin(), intersections.end());
            for (std::size_t k = 0; k + 1U < intersections.size(); k += 2U) {
                const int x_start = std::max(0, static_cast<int>(std::ceil(intersections[k] - 0.5f)));
                const int x_end = std::min(width - 1, static_cast<int>(std::floor(intersections[k + 1U] - 0.5f)));
                for (int x = x_start; x <= x_end; ++x) {
                    set_pixel(x, y);
                }
            }
        }
    }
}

void draw_polyset_outline_mask(
    const PolySet& polyset,
    const GeoProjection& proj,
    int width,
    int height,
    std::vector<std::uint8_t>& mask) noexcept {
    for (const GeoPolygon& poly : polyset.polygons) {
        for (const GeoRing& ring : poly.rings) {
            if (ring.points.size() < 2U) continue;
            for (std::size_t i = 1; i < ring.points.size(); ++i) {
                float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
                proj.lonlat_to_map(ring.points[i - 1U].lon_deg(), ring.points[i - 1U].lat_deg(), x0, y0);
                proj.lonlat_to_map(ring.points[i].lon_deg(), ring.points[i].lat_deg(), x1, y1);
                draw_line_on_mask(
                    static_cast<int>(std::lround(x0)),
                    static_cast<int>(std::lround(y0)),
                    static_cast<int>(std::lround(x1)),
                    static_cast<int>(std::lround(y1)),
                    width,
                    height,
                    mask);
            }
        }
    }
}

bool point_in_ring(float lon, float lat, const GeoRing& ring) noexcept {
    bool inside = false;
    const std::size_t n = ring.points.size();
    if (n < 3U) return false;
    for (std::size_t i = 0, j = n - 1U; i < n; j = i++) {
        const float xi = ring.points[i].lon_deg();
        const float yi = ring.points[i].lat_deg();
        const float xj = ring.points[j].lon_deg();
        const float yj = ring.points[j].lat_deg();
        if (((yi > lat) != (yj > lat)) &&
            (lon < (xj - xi) * (lat - yi) / ((std::fabs(yj - yi) > 1e-6f) ? (yj - yi) : 1e-6f) + xi)) {
            inside = !inside;
        }
    }
    return inside;
}

} // namespace

void GeoProjection::fit_bounds(
    float bbox_min_lon,
    float bbox_min_lat,
    float bbox_max_lon,
    float bbox_max_lat,
    int map_width,
    int map_height,
    float margin_ratio) noexcept {
    min_lon = bbox_min_lon;
    min_lat = bbox_min_lat;
    max_lon = bbox_max_lon;
    max_lat = bbox_max_lat;
    width = std::max(1, map_width);
    height = std::max(1, map_height);

    const float mid_lat_rad = 0.5f * (min_lat + max_lat) * (kPi / 180.0f);
    cos_mid_lat = std::max(0.2f, std::cos(mid_lat_rad));

    const float span_x = std::max(0.1f, (max_lon - min_lon) * cos_mid_lat);
    const float span_y = std::max(0.1f, max_lat - min_lat);

    const float avail_w = static_cast<float>(width) * (1.0f - 2.0f * margin_ratio);
    const float avail_h = static_cast<float>(height) * (1.0f - 2.0f * margin_ratio);
    pixels_per_deg = std::min(avail_w / span_x, avail_h / span_y);

    const float mid_lon = 0.5f * (min_lon + max_lon);
    const float mid_lat = 0.5f * (min_lat + max_lat);
    offset_x = static_cast<float>(width) * 0.5f - mid_lon * cos_mid_lat * pixels_per_deg;
    offset_y = static_cast<float>(height) * 0.5f + mid_lat * pixels_per_deg;
}

void GeoProjection::lonlat_to_map(float lon, float lat, float& out_x, float& out_y) const noexcept {
    out_x = lon * cos_mid_lat * pixels_per_deg + offset_x;
    out_y = offset_y - lat * pixels_per_deg;
}

void GeoProjection::map_to_lonlat(float mx, float my, float& out_lon, float& out_lat) const noexcept {
    const float safe_ppd = (pixels_per_deg > 1e-4f) ? pixels_per_deg : 1.0f;
    out_lon = (mx - offset_x) / (cos_mid_lat * safe_ppd);
    out_lat = (offset_y - my) / safe_ppd;
}

bool point_in_polyset(float lon, float lat, const PolySet& polys) noexcept {
    for (const GeoPolygon& poly : polys.polygons) {
        if (poly.rings.empty()) continue;
        if (!point_in_ring(lon, lat, poly.rings[0])) {
            continue;
        }
        bool in_hole = false;
        for (std::size_t ri = 1U; ri < poly.rings.size(); ++ri) {
            if (point_in_ring(lon, lat, poly.rings[ri])) {
                in_hole = true;
                break;
            }
        }
        if (!in_hole) {
            return true;
        }
    }
    return false;
}

core::Error build_real_world_map(
    const RealScenarioPeriod& period,
    AdminDetailLevel requested_level,
    bool use_original_geometry,
    int map_width,
    int map_height,
    world::WorldMap& out_world,
    RealMapContext& out_ctx) noexcept {
    if (map_width <= 0 || map_height <= 0 || period.regions.empty()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Escenario geográfico o dimensiones inválidas");
    }

    AdminDetailLevel effective_level = requested_level;
    if (!period.supports_level(effective_level)) {
        effective_level = period.default_level;
    }

    const AdminDetailLevel source_level =
        (effective_level == AdminDetailLevel::SubdividedApprox) ? AdminDetailLevel::Admin1 : effective_level;

    std::vector<const GeoRegion*> active_regions;
    std::vector<const GeoRegion*> nation_groups;
    std::vector<const GeoRegion*> country_regions;
    for (const GeoRegion& r : period.regions) {
        if (r.detail_level == source_level) {
            active_regions.push_back(&r);
        }
        if (r.detail_level == AdminDetailLevel::Country) {
            country_regions.push_back(&r);
        }
        if (period.is_multi_country) {
            if (r.detail_level == AdminDetailLevel::Country) {
                nation_groups.push_back(&r);
            }
        } else {
            if (r.detail_level == AdminDetailLevel::Admin1) {
                nation_groups.push_back(&r);
            }
        }
    }
    if (nation_groups.empty()) {
        for (const GeoRegion& r : period.regions) {
            if (r.detail_level == AdminDetailLevel::Country) {
                nation_groups.push_back(&r);
            }
        }
    }
    if (active_regions.empty()) {
        for (const GeoRegion& r : period.regions) {
            active_regions.push_back(&r);
        }
    }

    out_world = world::WorldMap{};
    out_world.width = map_width;
    out_world.height = map_height;
    out_world.params.width = map_width;
    out_world.params.height = map_height;
    out_world.params.seed = static_cast<std::uint64_t>(period.year);
    const std::size_t px_count = static_cast<std::size_t>(map_width) * static_cast<std::size_t>(map_height);
    out_world.elevation.assign(px_count, 0.25f);
    out_world.land_mask.assign(px_count, 0U);
    out_world.landmass_id.assign(px_count, 0U);
    out_world.water_distance.assign(px_count, 255U);
    out_world.province_map.assign(px_count, world::kNoProvince);

    out_ctx = RealMapContext{};
    out_ctx.year = period.year;
    out_ctx.detail_level = effective_level;
    out_ctx.projection.fit_bounds(period.min_lon, period.min_lat, period.max_lon, period.max_lat,
                                  map_width, map_height, 0.055f);
    out_ctx.neighbor_land_mask.assign(px_count, 0U);
    out_ctx.neighbor_border_mask.assign(px_count, 0U);

    // 1. Países vecinos de contexto (si existen en esta época)
    for (const ContextPolygon& cp : period.context_countries) {
        rasterize_polyset(
            cp.simplified_geom, out_ctx.projection, map_width, map_height,
            [&](int x, int y) {
                out_ctx.neighbor_land_mask[static_cast<std::size_t>(y) * static_cast<std::size_t>(map_width) +
                                           static_cast<std::size_t>(x)] = 1U;
            });
        draw_polyset_outline_mask(
            cp.simplified_geom, out_ctx.projection, map_width, map_height,
            out_ctx.neighbor_border_mask);
    }

    // 2. Naciones / Estados superiores para agrupación cromática y económica
    std::unordered_map<std::uint32_t, std::uint8_t> region_id_to_nation_idx;
    out_world.nations.reserve(nation_groups.size());
    for (std::size_t ni = 0; ni < nation_groups.size() && ni < 254U; ++ni) {
        const GeoRegion* nr = nation_groups[ni];
        world::Nation wn;
        wn.id = static_cast<std::uint8_t>(ni);
        wn.name = nr->name;
        wn.color = nation_palette_color(ni);
        wn.accent_color = blend_shade(wn.color, 26);
        out_ctx.projection.lonlat_to_map(nr->centroid_lon, nr->centroid_lat, wn.center_x, wn.center_y);
        region_id_to_nation_idx[nr->id] = wn.id;
        out_world.nations.push_back(std::move(wn));
    }
    if (out_world.nations.empty()) {
        world::Nation wn;
        wn.id = 0;
        wn.name = period.title_es;
        wn.color = nation_palette_color(0);
        out_world.nations.push_back(std::move(wn));
    }

    auto resolve_nation_id = [&](const GeoRegion* r) -> std::uint8_t {
        auto it = region_id_to_nation_idx.find(r->id);
        if (it != region_id_to_nation_idx.end()) return it->second;
        auto itp = region_id_to_nation_idx.find(r->parent_id);
        if (itp != region_id_to_nation_idx.end()) return itp->second;
        return 0U;
    };

    // 3. Rasterizar regiones activas (con recorte autoritativo a fronteras nacionales en mapas multinacionales)
    if (effective_level != AdminDetailLevel::SubdividedApprox) {
        const bool constrain_to_country =
            period.is_multi_country &&
            effective_level != AdminDetailLevel::Country &&
            !country_regions.empty();
        std::vector<std::uint32_t> parent_country_mask;
        if (constrain_to_country) {
            parent_country_mask.assign(px_count, kInvalidGeoId);
            for (const GeoRegion* creg : country_regions) {
                const PolySet& cgeom = (use_original_geometry && !creg->original_geom.polygons.empty())
                    ? creg->original_geom
                    : creg->simplified_geom;
                rasterize_polyset(
                    cgeom, out_ctx.projection, map_width, map_height,
                    [&](int x, int y) {
                        const std::size_t idx = static_cast<std::size_t>(y) * static_cast<std::size_t>(map_width) +
                                                static_cast<std::size_t>(x);
                        parent_country_mask[idx] = creg->id;
                        out_world.land_mask[idx] = 1U;
                        out_world.landmass_id[idx] = 1U;
                        float rlon = 0.0f;
                        float rlat = 0.0f;
                        out_ctx.projection.map_to_lonlat(
                            static_cast<float>(x) + 0.5f,
                            static_cast<float>(y) + 0.5f,
                            rlon, rlat);
                        out_world.elevation[idx] = compute_historical_elevation(rlon, rlat);
                    });
            }
        }

        std::vector<std::uint32_t> prov_parent_id(active_regions.size(), kInvalidGeoId);
        std::vector<double> prov_sum_x(active_regions.size(), 0.0);
        std::vector<double> prov_sum_y(active_regions.size(), 0.0);
        out_world.provinces.reserve(active_regions.size());
        out_ctx.province_bindings.reserve(active_regions.size());
        for (std::size_t i = 0; i < active_regions.size(); ++i) {
            const GeoRegion* reg = active_regions[i];
            const auto pid = static_cast<std::uint16_t>(i);
            const std::uint8_t nid = resolve_nation_id(reg);
            prov_parent_id[i] = constrain_to_country ? reg->parent_id : kInvalidGeoId;

            world::Province wp;
            wp.id = pid;
            wp.name = reg->name;
            wp.nation_id = nid;
            wp.landmass_id = 1U;
            wp.is_coastal = false;
            wp.shade_variant = static_cast<std::int8_t>((static_cast<int>(i) % 3) - 1);
            wp.min_x = map_width;
            wp.min_y = map_height;
            wp.max_x = -1;
            wp.max_y = -1;

            const PolySet& geom = (use_original_geometry && !reg->original_geom.polygons.empty())
                ? reg->original_geom
                : reg->simplified_geom;

            rasterize_polyset(
                geom, out_ctx.projection, map_width, map_height,
                [&](int x, int y) {
                    const std::size_t idx = static_cast<std::size_t>(y) * static_cast<std::size_t>(map_width) +
                                            static_cast<std::size_t>(x);
                    if (constrain_to_country) {
                        // Garantía topológica: ninguna provincia auxiliar o histórica puede invadir otro país de 1908.
                        if (parent_country_mask[idx] != reg->parent_id) {
                            return;
                        }
                        if (out_world.province_map[idx] != world::kNoProvince &&
                            !active_regions[out_world.province_map[idx]]->is_auxiliary &&
                            reg->is_auxiliary) {
                            return;
                        }
                    }
                    out_world.land_mask[idx] = 1U;
                    out_world.landmass_id[idx] = 1U;
                    out_world.province_map[idx] = pid;
                    float rlon = 0.0f;
                    float rlat = 0.0f;
                    out_ctx.projection.map_to_lonlat(
                        static_cast<float>(x) + 0.5f,
                        static_cast<float>(y) + 0.5f,
                        rlon, rlat);
                    out_world.elevation[idx] = compute_historical_elevation(rlon, rlat);
                });

            out_world.provinces.push_back(std::move(wp));
            out_ctx.province_bindings.push_back(RealProvinceBinding{
                pid,
                reg->id,
                reg->is_approximation,
                reg->is_auxiliary,
                reg->quality_category,
                reg->political_status,
                reg->source_idx,
                reg->suzerain_name,
                reg->approx_method_es,
                reg->provenance_note_es
            });
        }

        // Si hay píxeles dentro de una frontera nacional de 1908 sin provincia asignada
        // (p. ej. franjas estrechas donde la cartografía moderna difería del límite histórico),
        // asignarlos mediante inundación BFS a la provincia vecina más cercana DEL MISMO PAÍS.
        if (constrain_to_country) {
            std::vector<std::uint32_t> bfs_queue;
            bfs_queue.reserve(px_count / 4U);
            for (std::size_t idx = 0; idx < px_count; ++idx) {
                if (out_world.province_map[idx] != world::kNoProvince) {
                    bfs_queue.push_back(static_cast<std::uint32_t>(idx));
                }
            }
            for (std::size_t qh = 0; qh < bfs_queue.size(); ++qh) {
                const std::uint32_t cur = bfs_queue[qh];
                const int cx = static_cast<int>(cur % static_cast<std::uint32_t>(map_width));
                const int cy = static_cast<int>(cur / static_cast<std::uint32_t>(map_width));
                const std::uint16_t cpid = out_world.province_map[cur];
                const std::uint32_t cparent = parent_country_mask[cur];
                if (cparent == kInvalidGeoId) continue;
                static constexpr int kDx[4] = {-1, 1, 0, 0};
                static constexpr int kDy[4] = {0, 0, -1, 1};
                for (int d = 0; d < 4; ++d) {
                    const int nx = cx + kDx[d];
                    const int ny = cy + kDy[d];
                    if (nx < 0 || ny < 0 || nx >= map_width || ny >= map_height) continue;
                    const std::size_t nidx = static_cast<std::size_t>(ny) * static_cast<std::size_t>(map_width) +
                                             static_cast<std::size_t>(nx);
                    if (parent_country_mask[nidx] == cparent &&
                        out_world.province_map[nidx] == world::kNoProvince) {
                        out_world.province_map[nidx] = cpid;
                        bfs_queue.push_back(static_cast<std::uint32_t>(nidx));
                    }
                }
            }

            // Respaldo para islas/enclaves de un país que no quedaron tocadas por la BFS
            std::unordered_map<std::uint32_t, std::vector<std::uint16_t>> provs_by_parent;
            for (std::size_t i = 0; i < active_regions.size(); ++i) {
                provs_by_parent[active_regions[i]->parent_id].push_back(static_cast<std::uint16_t>(i));
            }
            for (int y = 0; y < map_height; ++y) {
                for (int x = 0; x < map_width; ++x) {
                    const std::size_t idx = static_cast<std::size_t>(y) * static_cast<std::size_t>(map_width) +
                                            static_cast<std::size_t>(x);
                    const std::uint32_t cparent = parent_country_mask[idx];
                    if (cparent == kInvalidGeoId || out_world.province_map[idx] != world::kNoProvince) {
                        continue;
                    }
                    const auto pit = provs_by_parent.find(cparent);
                    if (pit == provs_by_parent.end() || pit->second.empty()) continue;
                    float px_lon = 0.0f, px_lat = 0.0f;
                    out_ctx.projection.map_to_lonlat(static_cast<float>(x), static_cast<float>(y), px_lon, px_lat);
                    std::uint16_t best_pid = pit->second[0];
                    float best_d2 = 1e30f;
                    for (std::uint16_t cand_pid : pit->second) {
                        const GeoRegion* cr = active_regions[cand_pid];
                        const float dx = cr->centroid_lon - px_lon;
                        const float dy = cr->centroid_lat - px_lat;
                        const float d2 = dx * dx + dy * dy;
                        if (d2 < best_d2) {
                            best_d2 = d2;
                            best_pid = cand_pid;
                        }
                    }
                    out_world.province_map[idx] = best_pid;
                }
            }

            // Limpieza topológica de micro-fragmentos terrestres aislados (<= 6 px) por aliasado de borde:
            // nunca absorbe islas rodeadas de agua ni micro-estados soberanos cuyo núcleo total sea <= 6 px.
            std::vector<std::uint32_t> raw_px(active_regions.size(), 0U);
            for (std::size_t idx = 0; idx < px_count; ++idx) {
                const std::uint16_t pid = out_world.province_map[idx];
                if (pid != world::kNoProvince && pid < active_regions.size()) {
                    ++raw_px[pid];
                }
            }
            std::vector<std::uint8_t> comp_vis(px_count, 0U);
            std::vector<std::uint32_t> comp_cells;
            std::vector<std::uint32_t> comp_queue;
            std::unordered_map<std::uint16_t, std::uint32_t> nb_edge_len;
            for (int y = 0; y < map_height; ++y) {
                for (int x = 0; x < map_width; ++x) {
                    const std::size_t start_idx = static_cast<std::size_t>(y) * static_cast<std::size_t>(map_width) +
                                                  static_cast<std::size_t>(x);
                    const std::uint16_t pid = out_world.province_map[start_idx];
                    if (pid == world::kNoProvince || pid >= active_regions.size() || comp_vis[start_idx] != 0U) {
                        continue;
                    }
                    comp_cells.clear();
                    comp_queue.clear();
                    nb_edge_len.clear();
                    comp_vis[start_idx] = 1U;
                    comp_queue.push_back(static_cast<std::uint32_t>(start_idx));
                    for (std::size_t qh = 0; qh < comp_queue.size(); ++qh) {
                        const std::uint32_t u = comp_queue[qh];
                        comp_cells.push_back(u);
                        const int ux = static_cast<int>(u % static_cast<std::uint32_t>(map_width));
                        const int uy = static_cast<int>(u / static_cast<std::uint32_t>(map_width));
                        for (int dy = -1; dy <= 1; ++dy) {
                            for (int dx = -1; dx <= 1; ++dx) {
                                if (dx == 0 && dy == 0) continue;
                                const int nx = ux + dx;
                                const int ny = uy + dy;
                                if (nx < 0 || ny < 0 || nx >= map_width || ny >= map_height) continue;
                                const std::size_t v = static_cast<std::size_t>(ny) * static_cast<std::size_t>(map_width) +
                                                      static_cast<std::size_t>(nx);
                                const std::uint16_t vp = out_world.province_map[v];
                                if (vp == pid) {
                                    if (comp_vis[v] == 0U) {
                                        comp_vis[v] = 1U;
                                        comp_queue.push_back(static_cast<std::uint32_t>(v));
                                    }
                                } else if (vp != world::kNoProvince && vp < active_regions.size() &&
                                           (std::abs(dx) + std::abs(dy) == 1)) {
                                    ++nb_edge_len[vp];
                                }
                            }
                        }
                    }
                    if (comp_cells.size() <= 6U && raw_px[pid] > 6U && !nb_edge_len.empty()) {
                        std::uint16_t best_nb = world::kNoProvince;
                        bool best_same_nat = false;
                        std::uint32_t best_len = 0U;
                        const std::uint8_t my_nid = out_world.provinces[pid].nation_id;
                        for (const auto& kv : nb_edge_len) {
                            const bool same_nat = (out_world.provinces[kv.first].nation_id == my_nid);
                            if (best_nb == world::kNoProvince ||
                                (same_nat && !best_same_nat) ||
                                (same_nat == best_same_nat && kv.second > best_len)) {
                                best_nb = kv.first;
                                best_same_nat = same_nat;
                                best_len = kv.second;
                            }
                        }
                        if (best_nb != world::kNoProvince) {
                            for (std::uint32_t u : comp_cells) {
                                out_world.province_map[u] = best_nb;
                            }
                        }
                    }
                }
            }
        }

        // Cerrar micro-rendijas interiores (<= 16 px) entre países jugables y territorios de contexto
        // causadas por simplificación independiente de polígonos, y clasificar cuencas de agua reales.
        std::vector<std::uint32_t> water_comp_id(px_count, 0U);
        std::vector<std::uint8_t> comp_is_real_sea(1U, 0U);
        {
            std::vector<std::uint32_t> w_queue;
            w_queue.reserve(1024U);
            static constexpr int kWdx[4] = {-1, 1, 0, 0};
            static constexpr int kWdy[4] = {0, 0, -1, 1};
            std::uint32_t next_wc = 1U;
            for (int y = 0; y < map_height; ++y) {
                for (int x = 0; x < map_width; ++x) {
                    const std::size_t start_idx = static_cast<std::size_t>(y) * static_cast<std::size_t>(map_width) +
                                                  static_cast<std::size_t>(x);
                    if (out_world.land_mask[start_idx] != 0U ||
                        out_ctx.neighbor_land_mask[start_idx] != 0U ||
                        water_comp_id[start_idx] != 0U) {
                        continue;
                    }
                    w_queue.clear();
                    water_comp_id[start_idx] = next_wc;
                    w_queue.push_back(static_cast<std::uint32_t>(start_idx));
                    bool touches_edge = false;
                    bool touches_nb = false;
                    for (std::size_t qh = 0; qh < w_queue.size(); ++qh) {
                        const std::uint32_t u = w_queue[qh];
                        const int ux = static_cast<int>(u % static_cast<std::uint32_t>(map_width));
                        const int uy = static_cast<int>(u / static_cast<std::uint32_t>(map_width));
                        if (ux == 0 || uy == 0 || ux + 1 == map_width || uy + 1 == map_height) {
                            touches_edge = true;
                        }
                        for (int d = 0; d < 4; ++d) {
                            const int nx = ux + kWdx[d];
                            const int ny = uy + kWdy[d];
                            if (nx < 0 || ny < 0 || nx >= map_width || ny >= map_height) continue;
                            const std::size_t v = static_cast<std::size_t>(ny) * static_cast<std::size_t>(map_width) +
                                                  static_cast<std::size_t>(nx);
                            if (out_ctx.neighbor_land_mask[v] != 0U) {
                                touches_nb = true;
                            }
                            if (out_world.land_mask[v] == 0U &&
                                out_ctx.neighbor_land_mask[v] == 0U &&
                                water_comp_id[v] == 0U) {
                                water_comp_id[v] = next_wc;
                                w_queue.push_back(static_cast<std::uint32_t>(v));
                            }
                        }
                    }
                    if (!touches_edge && w_queue.size() <= 16U && touches_nb) {
                        for (std::uint32_t u : w_queue) {
                            out_ctx.neighbor_land_mask[u] = 1U;
                            water_comp_id[u] = 0U;
                        }
                        comp_is_real_sea.push_back(0U);
                    } else {
                        const bool real_sea = touches_edge || (w_queue.size() >= 25U);
                        comp_is_real_sea.push_back(real_sea ? 1U : 0U);
                    }
                    ++next_wc;
                }
            }
        }

        // Recalcular áreas, centroides, bboxes, costas y anclas de nación desde el mapa final libre de solapamientos
        for (int y = 0; y < map_height; ++y) {
            for (int x = 0; x < map_width; ++x) {
                const std::size_t idx = static_cast<std::size_t>(y) * static_cast<std::size_t>(map_width) +
                                        static_cast<std::size_t>(x);
                const std::uint16_t pid = out_world.province_map[idx];
                if (pid == world::kNoProvince || pid >= out_world.provinces.size()) continue;
                world::Province& wp = out_world.provinces[pid];
                ++wp.area_pixels;
                prov_sum_x[pid] += static_cast<double>(x);
                prov_sum_y[pid] += static_cast<double>(y);
                wp.min_x = std::min(wp.min_x, x);
                wp.min_y = std::min(wp.min_y, y);
                wp.max_x = std::max(wp.max_x, x);
                wp.max_y = std::max(wp.max_y, y);
                if (!wp.is_coastal) {
                    const auto is_sea_at = [&](std::size_t nidx) noexcept -> bool {
                        const std::uint32_t wc = water_comp_id[nidx];
                        return wc != 0U && wc < comp_is_real_sea.size() && comp_is_real_sea[wc] != 0U;
                    };
                    const bool sea_l = (x > 0) && is_sea_at(idx - 1U);
                    const bool sea_r = (x + 1 < map_width) && is_sea_at(idx + 1U);
                    const bool sea_u = (y > 0) && is_sea_at(idx - static_cast<std::size_t>(map_width));
                    const bool sea_d = (y + 1 < map_height) && is_sea_at(idx + static_cast<std::size_t>(map_width));
                    if (sea_l || sea_r || sea_u || sea_d) {
                        wp.is_coastal = true;
                    }
                }
            }
        }

        for (std::size_t i = 0; i < active_regions.size(); ++i) {
            const GeoRegion* reg = active_regions[i];
            world::Province& wp = out_world.provinces[i];
            if (wp.area_pixels == 0U) {
                wp.is_coastal = reg->is_coastal;
                float cx = 0.0f, cy = 0.0f;
                out_ctx.projection.lonlat_to_map(reg->centroid_lon, reg->centroid_lat, cx, cy);
                const int px = std::clamp(static_cast<int>(std::lround(cx)), 0, map_width - 1);
                const int py = std::clamp(static_cast<int>(std::lround(cy)), 0, map_height - 1);
                const std::size_t idx = static_cast<std::size_t>(py) * static_cast<std::size_t>(map_width) +
                                        static_cast<std::size_t>(px);
                if (!constrain_to_country || out_world.province_map[idx] == world::kNoProvince) {
                    out_world.land_mask[idx] = 1U;
                    out_world.landmass_id[idx] = 1U;
                    out_world.province_map[idx] = wp.id;
                    wp.area_pixels = 1U;
                }
                wp.min_x = wp.max_x = px;
                wp.min_y = wp.max_y = py;
                wp.center_x = static_cast<float>(px);
                wp.center_y = static_cast<float>(py);
            } else {
                wp.center_x = static_cast<float>(prov_sum_x[i] / static_cast<double>(wp.area_pixels));
                wp.center_y = static_cast<float>(prov_sum_y[i] / static_cast<double>(wp.area_pixels));
            }

            if (wp.nation_id < out_world.nations.size()) {
                world::Nation& wn = out_world.nations[wp.nation_id];
                wn.provinces.push_back(wp.id);
                wn.total_area += wp.area_pixels;
                if (wn.anchor_province_id == world::kNoProvince ||
                    wp.area_pixels > out_world.provinces[wn.anchor_province_id].area_pixels) {
                    wn.anchor_province_id = wp.id;
                }
            }
        }
    } else {
        // Subdivisión adicional derivada: divide cada Land amplio en sectores internos regulares
        // dentro de sus límites reales y marca explícitamente cada celda como aproximación.
        std::vector<std::uint32_t> parent_mask(px_count, kInvalidGeoId);
        std::unordered_map<std::uint32_t, const GeoRegion*> by_id;
        for (const GeoRegion* reg : active_regions) {
            by_id[reg->id] = reg;
            const PolySet& geom = (use_original_geometry && !reg->original_geom.polygons.empty())
                ? reg->original_geom
                : reg->simplified_geom;
            rasterize_polyset(
                geom, out_ctx.projection, map_width, map_height,
                [&](int x, int y) {
                    const std::size_t idx = static_cast<std::size_t>(y) * static_cast<std::size_t>(map_width) +
                                            static_cast<std::size_t>(x);
                    parent_mask[idx] = reg->id;
                    out_world.land_mask[idx] = 1U;
                    out_world.landmass_id[idx] = 1U;
                    float rlon = 0.0f;
                    float rlat = 0.0f;
                    out_ctx.projection.map_to_lonlat(
                        static_cast<float>(x) + 0.5f,
                        static_cast<float>(y) + 0.5f,
                        rlon, rlat);
                    out_world.elevation[idx] = compute_historical_elevation(rlon, rlat);
                });
        }

        // Agrupar píxeles por Land y subdividir los más grandes en subsectores ~3x3 (o ~2x2)
        struct BBoxI { int minx = 9999, miny = 9999, maxx = -1, maxy = -1; int count = 0; };
        std::unordered_map<std::uint32_t, BBoxI> land_boxes;
        for (int y = 0; y < map_height; ++y) {
            for (int x = 0; x < map_width; ++x) {
                const std::uint32_t rid = parent_mask[static_cast<std::size_t>(y) * static_cast<std::size_t>(map_width) +
                                                      static_cast<std::size_t>(x)];
                if (rid == kInvalidGeoId) continue;
                BBoxI& b = land_boxes[rid];
                b.minx = std::min(b.minx, x);
                b.miny = std::min(b.miny, y);
                b.maxx = std::max(b.maxx, x);
                b.maxy = std::max(b.maxy, y);
                ++b.count;
            }
        }

        for (const GeoRegion* reg : active_regions) {
            const auto bit = land_boxes.find(reg->id);
            if (bit == land_boxes.end() || bit->second.count == 0) continue;
            const BBoxI& bb = bit->second;
            const int gx = (bb.count > 2400) ? 3 : ((bb.count > 550) ? 2 : 1);
            const int gy = (bb.count > 2400) ? 3 : ((bb.count > 550) ? 2 : 1);
            const int span_x = std::max(1, bb.maxx - bb.minx + 1);
            const int span_y = std::max(1, bb.maxy - bb.miny + 1);

            for (int sy = 0; sy < gy; ++sy) {
                for (int sx = 0; sx < gx; ++sx) {
                    const int x0 = bb.minx + (sx * span_x) / gx;
                    const int x1 = bb.minx + ((sx + 1) * span_x) / gx;
                    const int y0 = bb.miny + (sy * span_y) / gy;
                    const int y1 = bb.miny + ((sy + 1) * span_y) / gy;

                    std::uint32_t cell_px = 0;
                    double sumx = 0.0, sumy = 0.0;
                    int pminx = map_width, pminy = map_height, pmaxx = -1, pmaxy = -1;
                    const auto pid = static_cast<std::uint16_t>(out_world.provinces.size());
                    for (int y = y0; y < y1; ++y) {
                        for (int x = x0; x < x1; ++x) {
                            const std::size_t idx = static_cast<std::size_t>(y) * static_cast<std::size_t>(map_width) +
                                                    static_cast<std::size_t>(x);
                            if (parent_mask[idx] != reg->id) continue;
                            out_world.province_map[idx] = pid;
                            ++cell_px;
                            sumx += static_cast<double>(x);
                            sumy += static_cast<double>(y);
                            pminx = std::min(pminx, x);
                            pminy = std::min(pminy, y);
                            pmaxx = std::max(pmaxx, x);
                            pmaxy = std::max(pmaxy, y);
                        }
                    }
                    if (cell_px == 0U) continue;
                    const std::uint8_t nid = resolve_nation_id(reg);
                    world::Province wp;
                    wp.id = pid;
                    char subname[96];
                    if (gx == 1 && gy == 1) {
                        std::snprintf(subname, sizeof(subname), "%s", reg->name.c_str());
                    } else {
                        std::snprintf(subname, sizeof(subname), "%s (Sector %d-%d aprox.)",
                                      reg->name.c_str(), sy + 1, sx + 1);
                    }
                    wp.name = subname;
                    wp.nation_id = nid;
                    wp.landmass_id = 1U;
                    wp.area_pixels = cell_px;
                    wp.center_x = static_cast<float>(sumx / static_cast<double>(cell_px));
                    wp.center_y = static_cast<float>(sumy / static_cast<double>(cell_px));
                    wp.min_x = pminx;
                    wp.min_y = pminy;
                    wp.max_x = pmaxx;
                    wp.max_y = pmaxy;
                    wp.is_coastal = reg->is_coastal;
                    wp.shade_variant = static_cast<std::int8_t>(((sx + sy) % 3) - 1);
                    if (nid < out_world.nations.size()) {
                        out_world.nations[nid].provinces.push_back(pid);
                        out_world.nations[nid].total_area += cell_px;
                    }
                    out_world.provinces.push_back(std::move(wp));
                    out_ctx.province_bindings.push_back(RealProvinceBinding{
                        pid,
                        reg->id,
                        (gx > 1 || gy > 1),
                        (gx > 1 || gy > 1),
                        (gx > 1 || gy > 1) ? BoundaryQuality::ApproximateAuxiliary : reg->quality_category,
                        reg->political_status,
                        reg->source_idx,
                        reg->suzerain_name,
                        (gx > 1 || gy > 1)
                            ? "Subdivisión aproximada en cuadrícula dentro del contorno oficial del Land"
                            : "",
                        reg->provenance_note_es
                    });
                }
            }
        }
    }

    // 3b. Abrir estrechos navegables históricos (Bósforo, Mármara, Dardanelos) cuando el escenario
    //     cubre el Mar Negro y el Egeo, evitando que el rasterizado de baja resolución los selle.
    if (period.min_lon <= 25.5 && period.max_lon >= 30.0 &&
        period.min_lat <= 39.5 && period.max_lat >= 41.8) {
        auto carve_water_pixel = [&](int px, int py) {
            if (px < 0 || py < 0 || px >= map_width || py >= map_height) return;
            const std::size_t idx = static_cast<std::size_t>(py) * static_cast<std::size_t>(map_width) +
                                    static_cast<std::size_t>(px);
            out_world.land_mask[idx] = 0U;
            out_world.landmass_id[idx] = 0U;
            out_world.province_map[idx] = world::kNoProvince;
            out_ctx.neighbor_land_mask[idx] = 0U;
            out_ctx.neighbor_border_mask[idx] = 0U;
        };
        auto carve_strait_segment = [&](float lon0, float lat0, float lon1, float lat1, int radius) {
            float fx0 = 0.0f, fy0 = 0.0f, fx1 = 0.0f, fy1 = 0.0f;
            out_ctx.projection.lonlat_to_map(lon0, lat0, fx0, fy0);
            out_ctx.projection.lonlat_to_map(lon1, lat1, fx1, fy1);
            int x0 = static_cast<int>(std::lround(fx0));
            int y0 = static_cast<int>(std::lround(fy0));
            const int x1 = static_cast<int>(std::lround(fx1));
            const int y1 = static_cast<int>(std::lround(fy1));
            const int dx = std::abs(x1 - x0);
            const int dy = std::abs(y1 - y0);
            const int sx = (x0 < x1) ? 1 : -1;
            const int sy = (y0 < y1) ? 1 : -1;
            int err = dx - dy;
            while (true) {
                for (int oy = -radius; oy <= radius; ++oy) {
                    for (int ox = -radius; ox <= radius; ++ox) {
                        if (std::abs(ox) + std::abs(oy) <= radius) {
                            carve_water_pixel(x0 + ox, y0 + oy);
                        }
                    }
                }
                if (x0 == x1 && y0 == y1) break;
                const int e2 = err * 2;
                if (e2 > -dy) {
                    err -= dy;
                    // Garantizar 4-conectividad ortogonal al dar paso diagonal
                    if (e2 < dx) {
                        carve_water_pixel(x0 + sx, y0);
                        carve_water_pixel(x0, y0 + sy);
                    }
                    x0 += sx;
                }
                if (e2 < dx) {
                    err += dx;
                    y0 += sy;
                }
            }
        };
        // Bósforo (Mar Negro -> Mármara)
        carve_strait_segment(29.15f, 41.32f, 29.06f, 41.10f, 1);
        carve_strait_segment(29.06f, 41.10f, 28.98f, 40.98f, 1);
        carve_strait_segment(28.98f, 40.98f, 28.88f, 40.82f, 1);
        // Tránsito abierto por el Mar de Mármara
        carve_strait_segment(28.88f, 40.82f, 27.60f, 40.66f, 1);
        carve_strait_segment(27.60f, 40.66f, 26.82f, 40.46f, 1);
        // Dardanelos (Mármara -> Egeo)
        carve_strait_segment(26.82f, 40.46f, 26.44f, 40.18f, 1);
        carve_strait_segment(26.44f, 40.18f, 26.14f, 39.96f, 1);
        carve_strait_segment(26.14f, 39.96f, 25.75f, 39.88f, 1);
    }

    // 3c. Calcular `landmass_id` real por 4-conectividad (continente vs islas como
    //     Gran Bretaña, Irlanda, Cerdeña, Sicilia, Córcega, Creta, Chipre, Malta, Gotland).
    {
        out_world.landmass_id.assign(px_count, 0U);
        std::vector<std::uint32_t> bfs_q;
        bfs_q.reserve(px_count / 2U + 16U);
        std::uint16_t next_lm = 1U;
        constexpr int kDx4[4] = {1, -1, 0, 0};
        constexpr int kDy4[4] = {0, 0, 1, -1};
        for (int y = 0; y < map_height; ++y) {
            for (int x = 0; x < map_width; ++x) {
                const std::size_t idx = static_cast<std::size_t>(y) * static_cast<std::size_t>(map_width) +
                                        static_cast<std::size_t>(x);
                const bool is_land = (out_world.land_mask[idx] != 0U || out_ctx.neighbor_land_mask[idx] != 0U);
                if (!is_land || out_world.landmass_id[idx] != 0U) continue;
                const std::uint16_t lm = next_lm;
                if (next_lm < 65534U) ++next_lm;
                bfs_q.clear();
                bfs_q.push_back(static_cast<std::uint32_t>(idx));
                out_world.landmass_id[idx] = lm;
                std::size_t head = 0U;
                while (head < bfs_q.size()) {
                    const std::uint32_t cur = bfs_q[head++];
                    const int cx = static_cast<int>(cur % static_cast<std::uint32_t>(map_width));
                    const int cy = static_cast<int>(cur / static_cast<std::uint32_t>(map_width));
                    for (int d = 0; d < 4; ++d) {
                        const int nx = cx + kDx4[d];
                        const int ny = cy + kDy4[d];
                        if (nx < 0 || ny < 0 || nx >= map_width || ny >= map_height) continue;
                        const std::size_t nidx = static_cast<std::size_t>(ny) * static_cast<std::size_t>(map_width) +
                                                 static_cast<std::size_t>(nx);
                        if (out_world.landmass_id[nidx] != 0U) continue;
                        if (out_world.land_mask[nidx] != 0U || out_ctx.neighbor_land_mask[nidx] != 0U) {
                            out_world.landmass_id[nidx] = lm;
                            bfs_q.push_back(static_cast<std::uint32_t>(nidx));
                        }
                    }
                }
            }
        }
        std::vector<std::unordered_map<std::uint16_t, std::uint32_t>> prov_lm_votes(out_world.provinces.size());
        for (std::size_t i = 0; i < px_count; ++i) {
            const std::uint16_t pid = out_world.province_map[i];
            const std::uint16_t lm = out_world.landmass_id[i];
            if (pid < out_world.provinces.size() && lm != 0U) {
                ++prov_lm_votes[pid][lm];
            }
        }
        for (std::size_t pi = 0; pi < out_world.provinces.size(); ++pi) {
            std::uint16_t best_lm = out_world.provinces[pi].landmass_id;
            std::uint32_t best_votes = 0U;
            for (const auto& kv : prov_lm_votes[pi]) {
                if (kv.second > best_votes) {
                    best_votes = kv.second;
                    best_lm = kv.first;
                }
            }
            if (best_votes > 0U) {
                out_world.provinces[pi].landmass_id = best_lm;
            }
        }
    }

    // 4. Bandas costeras rápidas sobre agua alrededor de tierra jugable y de contexto
    for (int y = 0; y < map_height; ++y) {
        for (int x = 0; x < map_width; ++x) {
            const std::size_t idx = static_cast<std::size_t>(y) * static_cast<std::size_t>(map_width) +
                                    static_cast<std::size_t>(x);
            if (out_world.land_mask[idx] != 0U || out_ctx.neighbor_land_mask[idx] != 0U) {
                out_world.water_distance[idx] = 0U;
                continue;
            }
            bool near1 = false, near3 = false;
            for (int dy = -3; dy <= 3 && !near1; ++dy) {
                const int ny = y + dy;
                if (ny < 0 || ny >= map_height) continue;
                for (int dx = -3; dx <= 3; ++dx) {
                    const int nx = x + dx;
                    if (nx < 0 || nx >= map_width) continue;
                    const std::size_t nidx = static_cast<std::size_t>(ny) * static_cast<std::size_t>(map_width) +
                                             static_cast<std::size_t>(nx);
                    if (out_world.land_mask[nidx] != 0U || out_ctx.neighbor_land_mask[nidx] != 0U) {
                        if (std::abs(dx) <= 1 && std::abs(dy) <= 1) {
                            near1 = true;
                        }
                        near3 = true;
                    }
                }
            }
            out_world.water_distance[idx] = near1 ? 1U : (near3 ? 3U : 12U);
        }
    }

    // 5. Recalcular vecinos de píxeles en WorldMap + puntos de cruce fronterizo
    struct EdgeAccum {
        std::uint32_t len = 0U;
        double sum_x = 0.0;
        double sum_y = 0.0;
    };
    std::unordered_map<std::uint32_t, EdgeAccum> edge_accum;
    for (int y = 0; y < map_height; ++y) {
        for (int x = 0; x < map_width; ++x) {
            const std::uint16_t a = out_world.province_at(x, y);
            if (a == world::kNoProvince) continue;
            if (x + 1 < map_width) {
                const std::uint16_t b = out_world.province_at(x + 1, y);
                if (b != world::kNoProvince && b != a) {
                    const std::uint16_t lo = std::min(a, b);
                    const std::uint16_t hi = std::max(a, b);
                    EdgeAccum& ea = edge_accum[(static_cast<std::uint32_t>(lo) << 16U) | static_cast<std::uint32_t>(hi)];
                    ++ea.len;
                    ea.sum_x += static_cast<double>(x) + 0.5;
                    ea.sum_y += static_cast<double>(y);
                }
            }
            if (y + 1 < map_height) {
                const std::uint16_t b = out_world.province_at(x, y + 1);
                if (b != world::kNoProvince && b != a) {
                    const std::uint16_t lo = std::min(a, b);
                    const std::uint16_t hi = std::max(a, b);
                    EdgeAccum& ea = edge_accum[(static_cast<std::uint32_t>(lo) << 16U) | static_cast<std::uint32_t>(hi)];
                    ++ea.len;
                    ea.sum_x += static_cast<double>(x);
                    ea.sum_y += static_cast<double>(y) + 0.5;
                }
            }
        }
    }
    for (const auto& kv : edge_accum) {
        const auto a = static_cast<std::uint16_t>(kv.first >> 16U);
        const auto b = static_cast<std::uint16_t>(kv.first & 0xFFFFU);
        if (a < out_world.provinces.size() && b < out_world.provinces.size()) {
            const float bx = static_cast<float>(kv.second.sum_x / static_cast<double>(std::max(1U, kv.second.len)));
            const float by = static_cast<float>(kv.second.sum_y / static_cast<double>(std::max(1U, kv.second.len)));
            out_world.provinces[a].neighbors.push_back(world::ProvinceNeighbor{b, kv.second.len, bx, by, true});
            out_world.provinces[b].neighbors.push_back(world::ProvinceNeighbor{a, kv.second.len, bx, by, true});
        }
    }

    // 6. Proyectar ríos, ciudades y marcadores de recursos naturales
    out_ctx.rivers.reserve(period.rivers.size());
    for (const GeoRiver& rv : period.rivers) {
        for (const auto& line : rv.lines) {
            ProjectedRiverLine pl;
            pl.name = rv.name;
            pl.importance = rv.importance;
            pl.points.reserve(line.size());
            for (const GeoCoordMicro& pt : line) {
                float sx = 0.0f, sy = 0.0f;
                out_ctx.projection.lonlat_to_map(pt.lon_deg(), pt.lat_deg(), sx, sy);
                pl.points.emplace_back(static_cast<int>(std::lround(sx)), static_cast<int>(std::lround(sy)));
            }
            if (pl.points.size() >= 2U) {
                out_ctx.rivers.push_back(std::move(pl));
            }
        }
    }

    out_ctx.cities.reserve(period.cities.size());
    for (std::uint32_t ci = 0; ci < period.cities.size(); ++ci) {
        float sx = 0.0f, sy = 0.0f;
        out_ctx.projection.lonlat_to_map(period.cities[ci].lon, period.cities[ci].lat, sx, sy);
        const int mx = static_cast<int>(std::lround(sx));
        const int my = static_cast<int>(std::lround(sy));
        if (mx >= -10 && mx < map_width + 10 && my >= -10 && my < map_height + 10) {
            out_ctx.cities.push_back(ProjectedCityMarker{ci, mx, my});
        }
    }

    out_ctx.resources.reserve(period.resources.size());
    for (std::uint32_t ri = 0; ri < period.resources.size(); ++ri) {
        float sx = 0.0f, sy = 0.0f;
        out_ctx.projection.lonlat_to_map(period.resources[ri].lon, period.resources[ri].lat, sx, sy);
        const int mx = static_cast<int>(std::lround(sx));
        const int my = static_cast<int>(std::lround(sy));
        if (mx >= 0 && mx < map_width && my >= 0 && my < map_height) {
            out_ctx.resources.push_back(ProjectedResourceMarker{ri, mx, my});
        }
    }

    // Cachear máscara de ríos una sola vez para no re-rasterizar en cada redibujo.
    out_ctx.river_mask.assign(px_count, 0U);
    for (const ProjectedRiverLine& rl : out_ctx.rivers) {
        for (std::size_t i = 1U; i < rl.points.size(); ++i) {
            draw_line_on_mask(
                rl.points[i - 1U].first, rl.points[i - 1U].second,
                rl.points[i].first, rl.points[i].second,
                map_width, map_height, out_ctx.river_mask);
        }
    }

    // Generar posiciones deterministas de sprites decorativos de montaña en zonas elevadas.
    out_ctx.mountain_sprites.clear();
    out_ctx.mountain_sprites.reserve(512U);
    constexpr int kStepX = 14;
    constexpr int kStepY = 10;
    for (int gy = 5; gy < map_height - 5; gy += kStepY) {
        const int row_shift = ((gy / kStepY) & 1) * (kStepX / 2);
        for (int gx = 6 + row_shift; gx < map_width - 6; gx += kStepX) {
            const std::uint32_t h = hash_2d(gx, gy);
            const int jx = gx + static_cast<int>(h % 5U) - 2;
            const int jy = gy + static_cast<int>((h >> 3U) % 5U) - 2;
            if (jx < 4 || jx >= map_width - 4 || jy < 4 || jy >= map_height - 4) continue;
            const std::size_t idx = static_cast<std::size_t>(jy) * static_cast<std::size_t>(map_width) +
                                    static_cast<std::size_t>(jx);
            const std::uint16_t pid = out_world.province_map[idx];
            if (pid == world::kNoProvince || pid >= out_world.provinces.size()) continue;
            if (out_ctx.river_mask[idx] != 0U) continue;
            const float elev = out_world.elevation[idx];
            if (elev < 0.69f) continue;

            // Evitar solapar costas o capitales nacionales
            if (out_world.province_map[idx - 2U] == world::kNoProvince ||
                out_world.province_map[idx + 2U] == world::kNoProvince ||
                out_world.province_map[idx - static_cast<std::size_t>(map_width) * 2U] == world::kNoProvince ||
                out_world.province_map[idx + static_cast<std::size_t>(map_width) * 2U] == world::kNoProvince) {
                continue;
            }
            bool near_capital = false;
            for (const auto& cm : out_ctx.cities) {
                if (cm.city_idx < period.cities.size() && period.cities[cm.city_idx].is_national_capital) {
                    if (std::abs(cm.mx - jx) <= 7 && std::abs(cm.my - jy) <= 6) {
                        near_capital = true;
                        break;
                    }
                }
            }
            if (near_capital) continue;

            MountainSpriteMarker mm;
            mm.mx = jx;
            mm.my = jy;
            mm.variant = static_cast<std::uint8_t>((h >> 7U) % 3U);
            mm.high_peak = (elev >= 0.78f);
            out_ctx.mountain_sprites.push_back(mm);
        }
    }

    // Provincias con cuenca marítima AISLADA: se fuerzan como NO costeras.
    // Su puerto cae en un cuerpo de agua sin ruta hacia las masas marítimas
    // principales (Báltico, Atlántico, Mediterráneo, Mar Negro, Canal de
    // Suez), por lo que no pueden ser costeras funcionales: ni construir
    // puerto ni spawnear buques útiles. Análisis NavalGraph Europa 1908:
    //   - id 53  Moscovia central (auxiliar)          -> cuenca 6 (mar cerrado)
    //   - id 72  Mesopotamia / Frontera árabe (aux.)   -> cuenca 31
    //   - id 143 Hiyaz septentrional (auxiliar)        -> cuenca 32
    for (world::Province& wp : out_world.provinces) {
        if (wp.id == 53U || wp.id == 72U || wp.id == 143U) {
            wp.is_coastal = false;
        }
    }

    // Llenar informe resumido del WorldMap
    out_world.report.valid = !out_world.provinces.empty();
    out_world.report.province_count = static_cast<int>(out_world.provinces.size());
    out_world.report.nation_count = static_cast<int>(out_world.nations.size());
    out_world.report.landmass_count = 1;
    std::uint32_t land_px = 0;
    for (std::uint8_t m : out_world.land_mask) {
        if (m != 0U) ++land_px;
    }
    out_world.report.land_ratio = static_cast<float>(land_px) / static_cast<float>(px_count);

    return core::Error::ok();
}

core::Error bake_real_world_map_buffer(
    const world::WorldMap& world,
    const RealMapContext& ctx,
    const RealMapLayerOptions& layers,
    std::uint16_t hovered_province,
    std::uint16_t selected_province,
    std::vector<std::uint32_t>& out_rgba32) noexcept {
    if (world.width <= 0 || world.height <= 0) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Mapa vacío");
    }
    const int w = world.width;
    const int h = world.height;
    const std::size_t total = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    out_rgba32.resize(total);

    using graphics::Color;
    constexpr Color kDeepSea{26, 44, 60, 255};
    constexpr Color kMidSea{32, 54, 72, 255};
    constexpr Color kShallowSea{42, 68, 88, 255};
    constexpr Color kNeighborLand{50, 56, 58, 255};
    constexpr Color kNeighborBorder{68, 76, 78, 255};
    constexpr Color kCoastInk{24, 30, 32, 255};
    constexpr Color kBorderCountry{28, 30, 30, 255};
    constexpr Color kRiverBlue{64, 108, 138, 255};

    // 1. Base de océanos, contexto vecino y regiones reales
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const std::size_t idx = static_cast<std::size_t>(y) * static_cast<std::size_t>(w) +
                                    static_cast<std::size_t>(x);
            const std::uint16_t pid = world.province_map[idx];
            if (pid == world::kNoProvince || pid >= world.provinces.size()) {
                if (layers.show_neighbor_context &&
                    idx < ctx.neighbor_land_mask.size() &&
                    ctx.neighbor_land_mask[idx] != 0U) {
                    const bool nb = (idx < ctx.neighbor_border_mask.size() && ctx.neighbor_border_mask[idx] != 0U);
                    out_rgba32[idx] = graphics::pack_rgba32(nb ? kNeighborBorder : kNeighborLand);
                } else {
                    const std::uint8_t wd = world.water_distance[idx];
                    const Color c = (wd <= 1U) ? kShallowSea : ((wd <= 3U) ? kMidSea : kDeepSea);
                    out_rgba32[idx] = graphics::pack_rgba32(c);
                }
                continue;
            }

            const world::Province& wp = world.provinces[pid];
            Color base = (wp.nation_id < world.nations.size())
                ? world.nations[wp.nation_id].color
                : nation_palette_color(0);
            if (!layers.lod4_clean_political) {
                base = blend_shade(base, static_cast<int>(wp.shade_variant) * 7);
            }

            const bool is_sel = (pid == selected_province);
            const bool is_hov = (pid == hovered_province);
            const bool is_sel_nat = (selected_province < world.provinces.size()) &&
                                    (world.provinces[selected_province].nation_id == wp.nation_id);
            const bool is_hov_nat = (hovered_province < world.provinces.size()) &&
                                    (world.provinces[hovered_province].nation_id == wp.nation_id);
            if (layers.lod4_clean_political) {
                if (is_sel_nat) {
                    base = blend_shade(base, 14);
                } else if (is_hov_nat) {
                    base = blend_shade(base, 8);
                }
            } else {
                if (is_sel) {
                    base = blend_shade(base, 26);
                } else if (is_hov) {
                    base = blend_shade(base, 14);
                }
            }

            const std::uint16_t p_left  = (x > 0)     ? world.province_map[idx - 1U] : world::kNoProvince;
            const std::uint16_t p_right = (x + 1 < w) ? world.province_map[idx + 1U] : world::kNoProvince;
            const std::uint16_t p_up    = (y > 0)     ? world.province_map[idx - static_cast<std::size_t>(w)] : world::kNoProvince;
            const std::uint16_t p_down  = (y + 1 < h) ? world.province_map[idx + static_cast<std::size_t>(w)] : world::kNoProvince;

            const auto is_ctx_at = [&](int nx, int ny) noexcept -> bool {
                if (!layers.show_neighbor_context || nx < 0 || ny < 0 || nx >= w || ny >= h) {
                    return false;
                }
                const std::size_t nidx = static_cast<std::size_t>(ny) * static_cast<std::size_t>(w) +
                                         static_cast<std::size_t>(nx);
                return world.province_map[nidx] == world::kNoProvince &&
                       nidx < ctx.neighbor_land_mask.size() &&
                       ctx.neighbor_land_mask[nidx] != 0U;
            };
            const bool touches_sea_ext =
                (p_left  == world::kNoProvince && !is_ctx_at(x - 1, y)) ||
                (p_right == world::kNoProvince && !is_ctx_at(x + 1, y)) ||
                (p_up    == world::kNoProvince && !is_ctx_at(x, y - 1)) ||
                (p_down  == world::kNoProvince && !is_ctx_at(x, y + 1));
            const bool touches_ctx_ext =
                (p_left  == world::kNoProvince && is_ctx_at(x - 1, y)) ||
                (p_right == world::kNoProvince && is_ctx_at(x + 1, y)) ||
                (p_up    == world::kNoProvince && is_ctx_at(x, y - 1)) ||
                (p_down  == world::kNoProvince && is_ctx_at(x, y + 1));
            const bool touches_diff_prov =
                (p_left != pid || p_right != pid || p_up != pid || p_down != pid);

            // Fronteras estrictas de 1 px (solo derecha/abajo) para evitar muros dobles.
            const auto diff_nat_at = [&](std::uint16_t op) noexcept -> bool {
                return op != world::kNoProvince && op < world.provinces.size() &&
                       world.provinces[op].nation_id != wp.nation_id;
            };
            const bool nation_edge_1px =
                (p_right != pid && diff_nat_at(p_right)) ||
                (p_down  != pid && diff_nat_at(p_down)) ||
                touches_ctx_ext;
            const bool nation_edge_lod4 =
                nation_edge_1px ||
                (p_left != pid && diff_nat_at(p_left)) ||
                (p_up   != pid && diff_nat_at(p_up));
            const bool prov_edge_1px =
                (p_right != pid && p_right != world::kNoProvince) ||
                (p_down  != pid && p_down  != world::kNoProvince);

            if (layers.lod4_clean_political) {
                if (touches_sea_ext && layers.show_country_borders) {
                    out_rgba32[idx] = graphics::pack_rgba32(kCoastInk);
                } else if (nation_edge_lod4 && layers.show_country_borders) {
                    out_rgba32[idx] = graphics::pack_rgba32(
                        is_sel_nat ? Color{228, 194, 96, 255} : kBorderCountry);
                } else {
                    out_rgba32[idx] = graphics::pack_rgba32(base);
                }
            } else if (is_sel && touches_diff_prov) {
                out_rgba32[idx] = graphics::pack_rgba32(Color{236, 202, 102, 255});
            } else if (touches_sea_ext && layers.show_country_borders) {
                out_rgba32[idx] = graphics::pack_rgba32(kCoastInk);
            } else if (nation_edge_1px && layers.show_country_borders) {
                out_rgba32[idx] = graphics::pack_rgba32(blend_shade(base, -78));
            } else if (prov_edge_1px && layers.show_regional_borders) {
                out_rgba32[idx] = graphics::pack_rgba32(blend_shade(base, -14));
            } else {
                out_rgba32[idx] = graphics::pack_rgba32(base);
            }
        }
    }

    // 2. Ríos principales sobre el búfer horneado, mezclados suavemente con el terreno (omitidos en LOD4 limpio)
    if (layers.show_rivers && !layers.lod4_clean_political) {
        auto blend_river = [&](std::size_t idx) {
            const std::uint32_t cur = out_rgba32[idx];
            const std::uint8_t cr = static_cast<std::uint8_t>(cur & 0xFFU);
            const std::uint8_t cg = static_cast<std::uint8_t>((cur >> 8U) & 0xFFU);
            const std::uint8_t cb = static_cast<std::uint8_t>((cur >> 16U) & 0xFFU);
            const Color rc{
                static_cast<std::uint8_t>((static_cast<int>(kRiverBlue.r) * 140 + static_cast<int>(cr) * 115) / 255),
                static_cast<std::uint8_t>((static_cast<int>(kRiverBlue.g) * 140 + static_cast<int>(cg) * 115) / 255),
                static_cast<std::uint8_t>((static_cast<int>(kRiverBlue.b) * 140 + static_cast<int>(cb) * 115) / 255),
                255U
            };
            out_rgba32[idx] = graphics::pack_rgba32(rc);
        };
        if (ctx.river_mask.size() == total) {
            for (std::size_t i = 0; i < total; ++i) {
                if (ctx.river_mask[i] != 0U && world.land_mask[i] != 0U) {
                    blend_river(i);
                }
            }
        } else {
            std::vector<std::uint8_t> temp_river_mask(total, 0U);
            for (const ProjectedRiverLine& rl : ctx.rivers) {
                for (std::size_t i = 1U; i < rl.points.size(); ++i) {
                    draw_line_on_mask(
                        rl.points[i - 1U].first, rl.points[i - 1U].second,
                        rl.points[i].first, rl.points[i].second,
                        w, h, temp_river_mask);
                }
            }
            for (std::size_t i = 0; i < total; ++i) {
                if (temp_river_mask[i] != 0U && world.land_mask[i] != 0U) {
                    blend_river(i);
                }
            }
        }
    }

    // 3. Sprites decorativos de montaña en regiones elevadas (omitidos en LOD4 limpio)
    if (!layers.lod4_clean_political) {
        for (const MountainSpriteMarker& mm : ctx.mountain_sprites) {
            stamp_mountain_sprite(world, ctx, layers, mm, out_rgba32);
        }
    }

    return core::Error::ok();
}

namespace {

template <typename Setter>
void rasterize_polyset_clipped(
    const PolySet& polyset,
    const GeoProjection& proj,
    int width,
    int height,
    Setter&& set_pixel) noexcept {
    std::vector<float> intersections;
    for (const GeoPolygon& poly : polyset.polygons) {
        if (poly.rings.empty()) continue;
        struct ProjRing {
            std::vector<std::pair<float, float>> pts;
        };
        std::vector<ProjRing> rings(poly.rings.size());
        float min_x = static_cast<float>(width);
        float max_x = -1.0f;
        float min_y = static_cast<float>(height);
        float max_y = -1.0f;
        for (std::size_t ri = 0; ri < poly.rings.size(); ++ri) {
            const auto& src = poly.rings[ri].points;
            rings[ri].pts.resize(src.size());
            for (std::size_t pi = 0; pi < src.size(); ++pi) {
                float px = 0.0f, py = 0.0f;
                proj.lonlat_to_map(src[pi].lon_deg(), src[pi].lat_deg(), px, py);
                rings[ri].pts[pi] = {px, py};
                if (ri == 0) {
                    min_x = std::min(min_x, px);
                    max_x = std::max(max_x, px);
                    min_y = std::min(min_y, py);
                    max_y = std::max(max_y, py);
                }
            }
        }
        if (max_x < 0.0f || min_x >= static_cast<float>(width) ||
            max_y < 0.0f || min_y >= static_cast<float>(height)) {
            continue;
        }
        const int y_start = std::max(0, static_cast<int>(std::floor(min_y)));
        const int y_end = std::min(height - 1, static_cast<int>(std::ceil(max_y)));
        for (int y = y_start; y <= y_end; ++y) {
            const float sy = static_cast<float>(y) + 0.5f;
            intersections.clear();
            for (const ProjRing& r : rings) {
                const std::size_t n = r.pts.size();
                if (n < 3U) continue;
                for (std::size_t i = 0, j = n - 1U; i < n; j = i++) {
                    const float x0 = r.pts[j].first;
                    const float y0 = r.pts[j].second;
                    const float x1 = r.pts[i].first;
                    const float y1 = r.pts[i].second;
                    if ((y0 <= sy && y1 > sy) || (y1 <= sy && y0 > sy)) {
                        const float t = (sy - y0) / (y1 - y0);
                        intersections.push_back(x0 + t * (x1 - x0));
                    }
                }
            }
            std::sort(intersections.begin(), intersections.end());
            for (std::size_t k = 0; k + 1U < intersections.size(); k += 2U) {
                const int x_start = std::max(0, static_cast<int>(std::ceil(intersections[k] - 0.5f)));
                const int x_end = std::min(width - 1, static_cast<int>(std::floor(intersections[k + 1U] - 0.5f)));
                for (int x = x_start; x <= x_end; ++x) {
                    set_pixel(x, y);
                }
            }
        }
    }
}

void draw_clipped_line_rgba(
    int x0, int y0, int x1, int y1,
    int w, int h,
    std::uint32_t col,
    const std::vector<std::uint16_t>& pid_mask,
    std::vector<std::uint32_t>& out_rgba32,
    bool require_land) noexcept {
    const int minx = std::min(x0, x1);
    const int maxx = std::max(x0, x1);
    const int miny = std::min(y0, y1);
    const int maxy = std::max(y0, y1);
    if (maxx < 0 || minx >= w || maxy < 0 || miny >= h) return;

    int dx = std::abs(x1 - x0);
    int sx = (x0 < x1) ? 1 : -1;
    int dy = -std::abs(y1 - y0);
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;
    while (true) {
        if (x0 >= 0 && x0 < w && y0 >= 0 && y0 < h) {
            const std::size_t idx = static_cast<std::size_t>(y0) * static_cast<std::size_t>(w) +
                                    static_cast<std::size_t>(x0);
            if (!require_land || pid_mask[idx] != world::kNoProvince) {
                out_rgba32[idx] = col;
            }
        }
        if (x0 == x1 && y0 == y1) break;
        const int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

} // namespace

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
    std::vector<std::uint8_t>& scratch_neighbor) noexcept {
    if (view_w <= 0 || view_h <= 0 || zoom <= 0) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Viewport vacío");
    }
    const std::size_t total = static_cast<std::size_t>(view_w) * static_cast<std::size_t>(view_h);
    out_rgba32.resize(total);
    scratch_pid.assign(total, world::kNoProvince);

    const float fz = static_cast<float>(zoom);
    const float inv_z = 1.0f / fz;
    const float half_w = static_cast<float>(view_w) * 0.5f;
    const float half_h = static_cast<float>(view_h) * 0.5f;

    GeoProjection vp_proj = ctx.projection;
    vp_proj.width = view_w;
    vp_proj.height = view_h;
    vp_proj.pixels_per_deg = ctx.projection.pixels_per_deg * fz;
    vp_proj.offset_x = (ctx.projection.offset_x - cam_x) * fz + half_w;
    vp_proj.offset_y = (ctx.projection.offset_y - cam_y) * fz + half_h;

    const bool use_orig = layers.use_original_geometry;

    if (layers.show_neighbor_context && !period.context_countries.empty()) {
        scratch_neighbor.assign(total, 0U);
        for (const ContextPolygon& cp : period.context_countries) {
            rasterize_polyset_clipped(
                cp.simplified_geom, vp_proj, view_w, view_h,
                [&](int x, int y) {
                    scratch_neighbor[static_cast<std::size_t>(y) * static_cast<std::size_t>(view_w) +
                                     static_cast<std::size_t>(x)] = 1U;
                });
        }
    } else {
        scratch_neighbor.clear();
    }

    std::unordered_map<std::uint32_t, const GeoRegion*> reg_by_id;
    reg_by_id.reserve(period.regions.size());
    std::vector<const GeoRegion*> country_regions;
    for (const GeoRegion& r : period.regions) {
        reg_by_id[r.id] = &r;
        if (r.detail_level == AdminDetailLevel::Country) {
            country_regions.push_back(&r);
        }
    }

    const bool constrain_to_country =
        period.is_multi_country &&
        ctx.detail_level != AdminDetailLevel::Country &&
        !country_regions.empty();
    if (constrain_to_country) {
        scratch_country.assign(total, kInvalidGeoId);
        for (const GeoRegion* creg : country_regions) {
            const PolySet& cgeom = (use_orig && !creg->original_geom.polygons.empty())
                ? creg->original_geom
                : creg->simplified_geom;
            rasterize_polyset_clipped(
                cgeom, vp_proj, view_w, view_h,
                [&](int x, int y) {
                    scratch_country[static_cast<std::size_t>(y) * static_cast<std::size_t>(view_w) +
                                    static_cast<std::size_t>(x)] = creg->id;
                });
        }
    } else {
        scratch_country.clear();
    }

    for (const RealProvinceBinding& bind : ctx.province_bindings) {
        if (bind.world_province_id >= world.provinces.size()) continue;
        auto it = reg_by_id.find(bind.source_region_id);
        if (it == reg_by_id.end()) continue;
        const GeoRegion* reg = it->second;
        const PolySet& geom = (use_orig && !reg->original_geom.polygons.empty())
            ? reg->original_geom
            : reg->simplified_geom;
        const std::uint16_t pid = bind.world_province_id;
        const std::uint32_t parent_id = reg->parent_id;
        const bool is_aux = reg->is_auxiliary;
        rasterize_polyset_clipped(
            geom, vp_proj, view_w, view_h,
            [&](int x, int y) {
                const std::size_t idx = static_cast<std::size_t>(y) * static_cast<std::size_t>(view_w) +
                                        static_cast<std::size_t>(x);
                if (constrain_to_country) {
                    if (scratch_country[idx] != parent_id) return;
                    const std::uint16_t prev = scratch_pid[idx];
                    if (prev != world::kNoProvince && is_aux &&
                        prev < ctx.province_bindings.size() &&
                        !ctx.province_bindings[prev].is_auxiliary) {
                        return;
                    }
                }
                scratch_pid[idx] = pid;
            });
    }

    if (constrain_to_country) {
        for (int y = 0; y < view_h; ++y) {
            const float wy = (static_cast<float>(y) + 0.5f - half_h) * inv_z + cam_y;
            const int by = std::clamp(static_cast<int>(std::floor(wy)), 0, world.height - 1);
            const std::size_t row = static_cast<std::size_t>(y) * static_cast<std::size_t>(view_w);
            for (int x = 0; x < view_w; ++x) {
                const std::size_t idx = row + static_cast<std::size_t>(x);
                if (scratch_pid[idx] != world::kNoProvince || scratch_country[idx] == kInvalidGeoId) {
                    continue;
                }
                const float wx = (static_cast<float>(x) + 0.5f - half_w) * inv_z + cam_x;
                const int bx = std::clamp(static_cast<int>(std::floor(wx)), 0, world.width - 1);
                const std::uint16_t bpid = world.province_at(bx, by);
                if (bpid != world::kNoProvince && bpid < ctx.province_bindings.size()) {
                    const auto it_reg = reg_by_id.find(ctx.province_bindings[bpid].source_region_id);
                    if (it_reg != reg_by_id.end() && it_reg->second->parent_id == scratch_country[idx]) {
                        scratch_pid[idx] = bpid;
                    }
                }
            }
        }
    }

    using graphics::Color;
    constexpr Color kDeepSea{24, 42, 58, 255};
    constexpr Color kShallowSea{38, 64, 84, 255};
    constexpr Color kNeighborLand{46, 52, 56, 255};
    constexpr Color kNeighborEdge{68, 76, 80, 255};
    constexpr Color kCoastInk{20, 26, 26, 255};
    constexpr Color kBorderCountry{22, 26, 24, 255};
    constexpr Color kSelGold{238, 204, 102, 255};
    constexpr Color kRiverBlue{58, 120, 168, 255};

    const std::uint32_t deep_px = graphics::pack_rgba32(kDeepSea);
    const std::uint32_t shallow_px = graphics::pack_rgba32(kShallowSea);
    const std::uint32_t nb_land_px = graphics::pack_rgba32(kNeighborLand);
    const std::uint32_t nb_edge_px = graphics::pack_rgba32(kNeighborEdge);
    const std::uint32_t coast_px = graphics::pack_rgba32(kCoastInk);
    const std::uint32_t country_px = graphics::pack_rgba32(kBorderCountry);
    const std::uint32_t sel_px = graphics::pack_rgba32(kSelGold);
    const bool has_nb = !scratch_neighbor.empty();

    for (int y = 0; y < view_h; ++y) {
        const std::size_t row = static_cast<std::size_t>(y) * static_cast<std::size_t>(view_w);
        for (int x = 0; x < view_w; ++x) {
            const std::size_t idx = row + static_cast<std::size_t>(x);
            const std::uint16_t pid = scratch_pid[idx];
            if (pid == world::kNoProvince || pid >= world.provinces.size()) {
                if (has_nb && scratch_neighbor[idx] != 0U) {
                    const bool nb_edge =
                        (x + 1 < view_w && scratch_neighbor[idx + 1U] == 0U) ||
                        (y + 1 < view_h && scratch_neighbor[idx + static_cast<std::size_t>(view_w)] == 0U);
                    out_rgba32[idx] = nb_edge ? nb_edge_px : nb_land_px;
                } else {
                    const bool near_land =
                        (x > 0 && (scratch_pid[idx - 1U] != world::kNoProvince || (has_nb && scratch_neighbor[idx - 1U] != 0U))) ||
                        (x + 1 < view_w && (scratch_pid[idx + 1U] != world::kNoProvince || (has_nb && scratch_neighbor[idx + 1U] != 0U))) ||
                        (y > 0 && (scratch_pid[idx - static_cast<std::size_t>(view_w)] != world::kNoProvince || (has_nb && scratch_neighbor[idx - static_cast<std::size_t>(view_w)] != 0U))) ||
                        (y + 1 < view_h && (scratch_pid[idx + static_cast<std::size_t>(view_w)] != world::kNoProvince || (has_nb && scratch_neighbor[idx + static_cast<std::size_t>(view_w)] != 0U)));
                    out_rgba32[idx] = near_land ? shallow_px : deep_px;
                }
                continue;
            }

            const world::Province& wp = world.provinces[pid];
            Color base = (wp.nation_id < world.nations.size())
                ? world.nations[wp.nation_id].color
                : nation_palette_color(0);
            base = blend_shade(base, static_cast<int>(wp.shade_variant) * 6);
            const bool is_sel = (pid == selected_province);
            const bool is_hov = (pid == hovered_province);
            if (is_sel) base = blend_shade(base, 26);
            else if (is_hov) base = blend_shade(base, 12);

            const std::uint16_t p_left  = (x > 0)          ? scratch_pid[idx - 1U] : world::kNoProvince;
            const std::uint16_t p_right = (x + 1 < view_w) ? scratch_pid[idx + 1U] : world::kNoProvince;
            const std::uint16_t p_up    = (y > 0)          ? scratch_pid[idx - static_cast<std::size_t>(view_w)] : world::kNoProvince;
            const std::uint16_t p_down  = (y + 1 < view_h) ? scratch_pid[idx + static_cast<std::size_t>(view_w)] : world::kNoProvince;

            const auto vp_ctx_at = [&](int nx, int ny) noexcept -> bool {
                if (!has_nb || nx < 0 || ny < 0 || nx >= view_w || ny >= view_h) return false;
                const std::size_t nidx = static_cast<std::size_t>(ny) * static_cast<std::size_t>(view_w) +
                                         static_cast<std::size_t>(nx);
                return scratch_pid[nidx] == world::kNoProvince && scratch_neighbor[nidx] != 0U;
            };
            const bool touches_sea_ext =
                (p_left  == world::kNoProvince && !vp_ctx_at(x - 1, y)) ||
                (p_right == world::kNoProvince && !vp_ctx_at(x + 1, y)) ||
                (p_up    == world::kNoProvince && !vp_ctx_at(x, y - 1)) ||
                (p_down  == world::kNoProvince && !vp_ctx_at(x, y + 1));
            const bool touches_ctx_ext =
                (p_left  == world::kNoProvince && vp_ctx_at(x - 1, y)) ||
                (p_right == world::kNoProvince && vp_ctx_at(x + 1, y)) ||
                (p_up    == world::kNoProvince && vp_ctx_at(x, y - 1)) ||
                (p_down  == world::kNoProvince && vp_ctx_at(x, y + 1));
            const bool touches_diff_prov =
                (p_left != pid || p_right != pid || p_up != pid || p_down != pid);

            const auto diff_nat_at = [&](std::uint16_t op) noexcept -> bool {
                return op != world::kNoProvince && op < world.provinces.size() &&
                       world.provinces[op].nation_id != wp.nation_id;
            };
            const bool nation_edge_1px =
                (p_right != pid && diff_nat_at(p_right)) ||
                (p_down  != pid && diff_nat_at(p_down)) ||
                touches_ctx_ext;
            const bool prov_edge_1px =
                (p_right != pid && p_right != world::kNoProvince) ||
                (p_down  != pid && p_down  != world::kNoProvince);

            if (is_sel && touches_diff_prov) {
                out_rgba32[idx] = sel_px;
            } else if (touches_sea_ext && layers.show_country_borders) {
                out_rgba32[idx] = coast_px;
            } else if (nation_edge_1px && layers.show_country_borders) {
                out_rgba32[idx] = country_px;
            } else if (prov_edge_1px && layers.show_regional_borders) {
                out_rgba32[idx] = graphics::pack_rgba32(blend_shade(base, -24));
            } else {
                out_rgba32[idx] = graphics::pack_rgba32(base);
            }
        }
    }

    if (layers.show_rivers) {
        const std::uint32_t river_px = graphics::pack_rgba32(kRiverBlue);
        for (const GeoRiver& rv : period.rivers) {
            for (const auto& line : rv.lines) {
                for (std::size_t i = 1U; i < line.size(); ++i) {
                    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
                    vp_proj.lonlat_to_map(line[i - 1U].lon_deg(), line[i - 1U].lat_deg(), x0, y0);
                    vp_proj.lonlat_to_map(line[i].lon_deg(), line[i].lat_deg(), x1, y1);
                    draw_clipped_line_rgba(
                        static_cast<int>(std::lround(x0)),
                        static_cast<int>(std::lround(y0)),
                        static_cast<int>(std::lround(x1)),
                        static_cast<int>(std::lround(y1)),
                        view_w, view_h, river_px, scratch_pid, out_rgba32, true);
                }
            }
        }
    }

    return core::Error::ok();
}

} // namespace engine::geo
