#include <algorithm>
#include <cstdio>

#include "engine/platform/platform.hpp"
#include "engine/world/world_generator.hpp"

int main() {
    engine::platform::initialize();

    static constexpr std::uint64_t kSeeds[10] = {
        1001ULL, 2024ULL, 3319ULL, 4217ULL, 5507ULL,
        6823ULL, 7789ULL, 8443ULL, 9103ULL, 9871ULL
    };
    static constexpr const char* kNationCodes = "AVDSOM";

    engine::world::GenerationParams params = {};
    params.width = 640;
    params.height = 304;
    params.target_provinces = 40;

    std::printf("Evaluando 10 semillas procedurales (%dx%d, objetivo=%d provincias)...\n\n",
                params.width, params.height, params.target_provinces);

    for (std::uint64_t seed : kSeeds) {
        params.seed = seed;
        engine::world::WorldMap world;
        const engine::core::Error err = engine::world::generate_world(params, world);
        if (err) {
            std::printf("SEMILLA %llu FALLÓ: %s\n",
                        static_cast<unsigned long long>(seed), err.message);
            continue;
        }

        int min_x = world.width, min_y = world.height, max_x = -1, max_y = -1;
        std::uint64_t land_px = 0;
        for (int y = 0; y < world.height; ++y) {
            for (int x = 0; x < world.width; ++x) {
                if (world.is_land(x, y)) {
                    min_x = std::min(min_x, x);
                    min_y = std::min(min_y, y);
                    max_x = std::max(max_x, x);
                    max_y = std::max(max_y, y);
                    ++land_px;
                }
            }
        }
        const int span_w = (max_x >= min_x) ? (max_x - min_x + 1) : 0;
        const int span_h = (max_y >= min_y) ? (max_y - min_y + 1) : 0;
        const double w_pct = 100.0 * static_cast<double>(span_w) / static_cast<double>(world.width);
        const double h_pct = 100.0 * static_cast<double>(span_h) / static_cast<double>(world.height);

        const auto& r = world.report;
        const double p2_over_a = (land_px > 0)
            ? (static_cast<double>(r.coastline_pixels) * static_cast<double>(r.coastline_pixels)) /
                  static_cast<double>(land_px)
            : 0.0;

        std::printf(
            "Semilla %llu | válida=%s | %.1f ms | prov=%d | masas=%d | tierra=%.1f%%\n"
            "  Encuadre: ancho=%.1f%% (%dpx, márgenes %d/%d) | alto=%.1f%% (%dpx, márgenes %d/%d) | P2/A=%.1f\n"
            "  Área mín=%u máx=%u media=%.0f prop=%.2fx | disc=%d/%d | vacías=%d/%d\n"
            "  Naciones: A=%d V=%d D=%d S=%d O=%d M=%d\n",
            static_cast<unsigned long long>(seed),
            r.valid ? "SÍ" : "NO",
            static_cast<double>(r.generation_time_us) / 1000.0,
            r.province_count,
            r.landmass_count,
            static_cast<double>(r.land_ratio) * 100.0,
            w_pct, span_w, min_x, (world.width - 1 - max_x),
            h_pct, span_h, min_y, (world.height - 1 - max_y),
            p2_over_a,
            r.min_province_area,
            r.max_province_area,
            static_cast<double>(r.mean_province_area),
            static_cast<double>(r.area_max_to_min_ratio),
            r.disconnected_provinces,
            r.disconnected_nations,
            r.empty_provinces,
            r.empty_nations,
            r.provinces_per_nation[0],
            r.provinces_per_nation[1],
            r.provinces_per_nation[2],
            r.provinces_per_nation[3],
            r.provinces_per_nation[4],
            r.provinces_per_nation[5]);

        // Silueta ASCII compacta (80x19) para inspeccionar costas, penínsulas e islas.
        for (int y = 0; y < world.height; y += 16) {
            std::printf("  ");
            for (int x = 0; x < world.width; x += 8) {
                const std::uint8_t nid = world.nation_at(x, y);
                std::putchar((nid < 6) ? kNationCodes[nid] : '.');
            }
            std::putchar('\n');
        }
        std::putchar('\n');
    }

    engine::platform::shutdown();
    return 0;
}
