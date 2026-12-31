#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "engine/economy/economy_system.hpp"
#include "engine/geo/geo_binary.hpp"
#include "engine/geo/geo_economy_bridge.hpp"
#include "engine/geo/geo_projector.hpp"
#include "engine/geo/geo_types.hpp"
#include "engine/geo/scenario_save.hpp"
#include "engine/military/military_system.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "tests/test_harness.hpp"

namespace engine::tests {

namespace {

std::size_t count_regions_at_level(
    const geo::RealScenarioPeriod& period,
    geo::AdminDetailLevel lvl) noexcept {
    std::size_t count = 0;
    for (const geo::GeoRegion& r : period.regions) {
        if (r.detail_level == lvl) {
            ++count;
        }
    }
    return count;
}

const geo::GeoRegion* find_region_by_name(
    const geo::RealScenarioPeriod& period,
    const char* name,
    geo::AdminDetailLevel lvl) noexcept {
    for (const geo::GeoRegion& r : period.regions) {
        if (r.detail_level == lvl && r.name == name) {
            return &r;
        }
    }
    return nullptr;
}

bool contains_u32(const std::vector<std::uint32_t>& vec, std::uint32_t v) noexcept {
    for (std::uint32_t x : vec) {
        if (x == v) return true;
    }
    return false;
}

bool read_raw_file(const char* path, std::vector<std::uint8_t>& out) noexcept {
    std::FILE* f = std::fopen(path, "rb");
    if (f == nullptr) return false;
    if (std::fseek(f, 0, SEEK_END) != 0) {
        std::fclose(f);
        return false;
    }
    const long sz = std::ftell(f);
    if (sz <= 0) {
        std::fclose(f);
        return false;
    }
    std::rewind(f);
    out.resize(static_cast<std::size_t>(sz));
    const std::size_t rd = std::fread(out.data(), 1U, out.size(), f);
    std::fclose(f);
    return rd == out.size();
}

} // namespace

void test_geo_system_and_integrity(TestContext& ctx) {
    // 1. Validación de errores y corrupción binaria / CRC32
    {
        const std::uint8_t bad_magic[36] = {'B', 'A', 'D', 'M', 'A', 'G', 'I', 'C'};
        geo::RealCountryPack tmp;
        CHECK(ctx, !geo::load_geopack_from_memory(bad_magic, sizeof(bad_magic), tmp).is_ok());

        const std::uint8_t tiny[8] = {'I', 'F', 'G', 'E', 'O', '0', '0', '1'};
        CHECK(ctx, !geo::load_geopack_from_memory(tiny, sizeof(tiny), tmp).is_ok());
    }

    // Buscar archivo germany.ifgeo relativo al CWD o padre
    const char* pack_path = "data/germany.ifgeo";
    std::vector<std::uint8_t> raw_bytes;
    if (!read_raw_file(pack_path, raw_bytes)) {
        pack_path = "../data/germany.ifgeo";
        CHECK(ctx, read_raw_file(pack_path, raw_bytes));
    }
    if (raw_bytes.empty()) {
        return;
    }

    // Flip de 1 bit en el payload debe fallar CRC32
    {
        std::vector<std::uint8_t> corrupted = raw_bytes;
        corrupted[corrupted.size() - 5U] ^= 0x01U;
        geo::RealCountryPack tmp;
        CHECK(ctx, !geo::load_geopack_from_memory(corrupted.data(), corrupted.size(), tmp).is_ok());
    }

    // 2. Carga sin conexión desde disco
    geo::RealCountryPack pack;
    const core::Error load_err = geo::load_geopack_from_file(pack_path, pack);
    CHECK(ctx, load_err.is_ok());
    CHECK_EQ(ctx, pack.version, 1U);
    CHECK_STREQ(ctx, pack.country.iso3.c_str(), "DEU");
    CHECK_STREQ(ctx, pack.country.name_es.c_str(), "Alemania");
    CHECK(ctx, pack.country.available);
    CHECK_EQ(ctx, pack.periods.size(), static_cast<std::size_t>(4U));
    CHECK(ctx, pack.sources.size() >= 6U);

    // 3. Verificar período 2026 (Actual): País, 16 Länder, 401 Kreise, sin datos inventados
    const geo::RealScenarioPeriod* p2026 = pack.find_period(2026);
    CHECK(ctx, p2026 != nullptr);
    if (p2026 != nullptr) {
        CHECK_EQ(ctx, count_regions_at_level(*p2026, geo::AdminDetailLevel::Country), static_cast<std::size_t>(1U));
        CHECK_EQ(ctx, count_regions_at_level(*p2026, geo::AdminDetailLevel::Admin1), static_cast<std::size_t>(16U));
        CHECK_EQ(ctx, count_regions_at_level(*p2026, geo::AdminDetailLevel::Admin2), static_cast<std::size_t>(401U));
        CHECK(ctx, p2026->supports_level(geo::AdminDetailLevel::Country));
        CHECK(ctx, p2026->supports_level(geo::AdminDetailLevel::Admin1));
        CHECK(ctx, p2026->supports_level(geo::AdminDetailLevel::Admin2));
        CHECK(ctx, !p2026->context_countries.empty());
        CHECK(ctx, !p2026->rivers.empty());
        CHECK(ctx, !p2026->cities.empty());
        CHECK(ctx, !p2026->resources.empty());

        const geo::GeoRegion* de_country = find_region_by_name(
            *p2026, "Alemania (República Federal)", geo::AdminDetailLevel::Country);
        CHECK(ctx, de_country != nullptr);
        if (de_country != nullptr) {
            const auto& pop = de_country->stat(geo::RegionalStatIndex::Population);
            const auto& area = de_country->stat(geo::RegionalStatIndex::AreaKm2);
            CHECK(ctx, pop.known);
            CHECK(ctx, pop.value > 80000000.0 && pop.value < 86000000.0);
            CHECK(ctx, area.known);
            CHECK(ctx, area.value > 350000.0 && area.value < 362000.0);
        }

        const geo::GeoRegion* bayern = find_region_by_name(*p2026, "Bayern", geo::AdminDetailLevel::Admin1);
        const geo::GeoRegion* berlin = find_region_by_name(*p2026, "Berlin", geo::AdminDetailLevel::Admin1);
        CHECK(ctx, bayern != nullptr);
        CHECK(ctx, berlin != nullptr);
        if (bayern != nullptr) {
            CHECK(ctx, bayern->stat(geo::RegionalStatIndex::Population).known);
            CHECK(ctx, bayern->stat(geo::RegionalStatIndex::GdpMioEur).known);
            CHECK(ctx, bayern->stat(geo::RegionalStatIndex::ForestKm2).known);
            CHECK(ctx, !bayern->original_geom.polygons.empty());
            CHECK(ctx, !bayern->simplified_geom.polygons.empty());
        }

        // Simetría de vecindad entre Länder
        for (const geo::GeoRegion& r : p2026->regions) {
            if (r.detail_level != geo::AdminDetailLevel::Admin1) continue;
            for (std::uint32_t nb_id : r.neighbors) {
                CHECK(ctx, nb_id < p2026->regions.size());
                if (nb_id < p2026->regions.size()) {
                    CHECK(ctx, contains_u32(p2026->regions[nb_id].neighbors, r.id));
                }
            }
        }

        // En Kreise (NUTS-3), la cobertura forestal/cultivo LUCAS NUTS-1/2 debe figurar como Desconocido (known == false)
        bool checked_kreis = false;
        for (const geo::GeoRegion& r : p2026->regions) {
            if (r.detail_level == geo::AdminDetailLevel::Admin2) {
                CHECK(ctx, r.stat(geo::RegionalStatIndex::Population).known);
                CHECK(ctx, r.stat(geo::RegionalStatIndex::GdpMioEur).known);
                CHECK(ctx, !r.stat(geo::RegionalStatIndex::ForestKm2).known);
                CHECK(ctx, !r.stat(geo::RegionalStatIndex::CroplandKm2).known);
                checked_kreis = true;
                break;
            }
        }
        CHECK(ctx, checked_kreis);

        // Verificar que Berlín figure como capital nacional
        bool found_berlin_cap = false;
        for (const geo::GeoCity& c : p2026->cities) {
            if (c.is_national_capital && c.name.find("Berl") != std::string::npos) {
                found_berlin_cap = true;
                break;
            }
        }
        CHECK(ctx, found_berlin_cap);

        // Verificar distinción entre explotación activa y yacimiento histórico/inactivo
        bool has_active = false;
        bool has_historical = false;
        for (const geo::GeoResourceFeature& rf : p2026->resources) {
            if (rf.nature == geo::ResourceDataNature::ActiveMine ||
                rf.nature == geo::ResourceDataNature::AnnualProduction) {
                has_active = true;
            }
            if (rf.nature == geo::ResourceDataNature::InactiveHistorical) {
                has_historical = true;
            }
        }
        CHECK(ctx, has_active);
        CHECK(ctx, has_historical);
    }

    // 4. Verificar épocas históricas (1989, 1936, 1914) y ausencia de vecinos anacrónicos
    const geo::RealScenarioPeriod* p1989 = pack.find_period(1989);
    const geo::RealScenarioPeriod* p1936 = pack.find_period(1936);
    const geo::RealScenarioPeriod* p1914 = pack.find_period(1914);
    CHECK(ctx, p1989 != nullptr);
    CHECK(ctx, p1936 != nullptr);
    CHECK(ctx, p1914 != nullptr);
    if (p1989 != nullptr) {
        CHECK_EQ(ctx, count_regions_at_level(*p1989, geo::AdminDetailLevel::Admin1), static_cast<std::size_t>(2U));
        CHECK(ctx, p1989->context_countries.empty());
    }
    if (p1914 != nullptr) {
        CHECK_EQ(ctx, count_regions_at_level(*p1914, geo::AdminDetailLevel::Country), static_cast<std::size_t>(1U));
        CHECK(ctx, p1914->context_countries.empty());
        const geo::GeoRegion& imp = p1914->regions[0];
        CHECK(ctx, imp.stat(geo::RegionalStatIndex::Population).known);
        CHECK(ctx, imp.stat(geo::RegionalStatIndex::Population).value > 64000000.0 &&
                   imp.stat(geo::RegionalStatIndex::Population).value < 66000000.0);
        // PIB moderno en 1914 no se inventa
        CHECK(ctx, !imp.stat(geo::RegionalStatIndex::GdpMioEur).known);
        CHECK(ctx, !imp.stat(geo::RegionalStatIndex::ForestKm2).known);
    }

    // 5. Proyección y rasterización en todos los niveles + Subdivisión aproximada marcada
    if (p2026 != nullptr) {
        world::WorldMap w_country, w_l1, w_l2, w_approx;
        geo::RealMapContext c_country, c_l1, c_l2, c_approx;

        CHECK(ctx, geo::build_real_world_map(*p2026, geo::AdminDetailLevel::Country, false, 640, 304, w_country, c_country).is_ok());
        CHECK_EQ(ctx, w_country.provinces.size(), static_cast<std::size_t>(1U));
        CHECK(ctx, w_country.provinces[0].area_pixels > 1000U);

        CHECK(ctx, geo::build_real_world_map(*p2026, geo::AdminDetailLevel::Admin1, false, 640, 304, w_l1, c_l1).is_ok());
        CHECK_EQ(ctx, w_l1.provinces.size(), static_cast<std::size_t>(16U));
        for (const world::Province& pr : w_l1.provinces) {
            CHECK(ctx, pr.area_pixels > 0U);
        }

        CHECK(ctx, geo::build_real_world_map(*p2026, geo::AdminDetailLevel::Admin2, false, 640, 304, w_l2, c_l2).is_ok());
        CHECK_EQ(ctx, w_l2.provinces.size(), static_cast<std::size_t>(401U));
        for (const world::Province& pr : w_l2.provinces) {
            CHECK(ctx, pr.area_pixels > 0U);
        }

        CHECK(ctx, geo::build_real_world_map(*p2026, geo::AdminDetailLevel::SubdividedApprox, false, 640, 304, w_approx, c_approx).is_ok());
        CHECK(ctx, w_approx.provinces.size() > 16U);
        bool has_marked_approx = false;
        for (const geo::RealProvinceBinding& b : c_approx.province_bindings) {
            if (b.is_approximation) {
                has_marked_approx = true;
                CHECK(ctx, !b.approx_label_es.empty());
            }
        }
        CHECK(ctx, has_marked_approx);

        std::vector<std::uint32_t> rgba;
        geo::RealMapLayerOptions layers = {};
        CHECK(ctx, geo::bake_real_world_map_buffer(w_l1, c_l1, layers, world::kNoProvince, 0U, rgba).is_ok());
        CHECK_EQ(ctx, rgba.size(), static_cast<std::size_t>(640U * 304U));

        // 6. Puente económico configurable sin alterar estadísticas reales
        const double orig_bayern_pop = find_region_by_name(*p2026, "Bayern", geo::AdminDetailLevel::Admin1)
            ->stat(geo::RegionalStatIndex::Population).value;

        simulation::SimulationManager sim1;
        simulation::SimulationConfig sc = {};
        sim1.initialize(sc);
        economy::EconomySystem econ_100;
        geo::RealToGameEconomyScale scale_100 = {};
        scale_100.global_output_scale_pct = 100;
        CHECK(ctx, geo::initialize_real_world_economy(*p2026, c_l1, w_l1, scale_100, sim1, econ_100).is_ok());

        simulation::SimulationManager sim2;
        sim2.initialize(sc);
        economy::EconomySystem econ_200;
        geo::RealToGameEconomyScale scale_200 = {};
        scale_200.global_output_scale_pct = 200;
        CHECK(ctx, geo::initialize_real_world_economy(*p2026, c_l1, w_l1, scale_200, sim2, econ_200).is_ok());

        const auto* ne_100 = econ_100.nation_economy(0U);
        const auto* ne_200 = econ_200.nation_economy(0U);
        CHECK(ctx, ne_100 != nullptr);
        CHECK(ctx, ne_200 != nullptr);
        if (ne_100 != nullptr && ne_200 != nullptr) {
            CHECK(ctx, ne_200->income > ne_100->income);
        }
        const double post_bayern_pop = find_region_by_name(*p2026, "Bayern", geo::AdminDetailLevel::Admin1)
            ->stat(geo::RegionalStatIndex::Population).value;
        CHECK_NEAR(ctx, post_bayern_pop, orig_bayern_pop, 0.001);
    }

    // 7. Verificación integral del paquete histórico de 1908 (IFGEO002)
    {
        const char* eu_path = "data/europa_1908.ifgeo";
        std::vector<std::uint8_t> eu_bytes;
        if (!read_raw_file(eu_path, eu_bytes)) {
            eu_path = "../data/europa_1908.ifgeo";
            CHECK(ctx, read_raw_file(eu_path, eu_bytes));
        }
        if (!eu_bytes.empty()) {
            // Corrupción de 1 bit debe fallar CRC32
            std::vector<std::uint8_t> bad = eu_bytes;
            bad[bad.size() - 4U] ^= 0x04U;
            geo::RealCountryPack tmp_bad;
            CHECK(ctx, !geo::load_geopack_from_memory(bad.data(), bad.size(), tmp_bad).is_ok());

            geo::RealCountryPack eu_pack;
            CHECK(ctx, geo::load_geopack_from_file(eu_path, eu_pack).is_ok());
            CHECK_EQ(ctx, eu_pack.version, 2U);
            CHECK(ctx, eu_pack.is_multi_country);
            CHECK_EQ(ctx, eu_pack.periods.size(), static_cast<std::size_t>(1U));
            CHECK(ctx, eu_pack.sources.size() >= 5U);

            const geo::RealScenarioPeriod* p1908 = eu_pack.find_period(1914);
            CHECK(ctx, p1908 != nullptr);
            if (p1908 != nullptr) {
                CHECK_EQ(ctx, p1908->effective_start_year(), 1908);
                CHECK_EQ(ctx, static_cast<int>(p1908->start_month), 1);
                CHECK_EQ(ctx, static_cast<int>(p1908->start_day), 1);
                CHECK(ctx, p1908->is_multi_country);
                CHECK(ctx, p1908->supports_level(geo::AdminDetailLevel::Country));
                CHECK(ctx, p1908->supports_level(geo::AdminDetailLevel::Admin1));
                CHECK(ctx, !p1908->supports_level(geo::AdminDetailLevel::Admin2));
                CHECK(ctx, !p1908->supports_level(geo::AdminDetailLevel::SubdividedApprox));

                // Verificaciones puntuales de soberanía al 1 de enero de 1908
                const auto* bosnia = find_region_by_name(*p1908, "Bosnia y Herzegovina", geo::AdminDetailLevel::Country);
                const auto* bulgaria = find_region_by_name(*p1908, "Principado de Bulgaria", geo::AdminDetailLevel::Country);
                const auto* finland = find_region_by_name(*p1908, "Gran Ducado de Finlandia", geo::AdminDetailLevel::Country);
                const auto* cyprus = find_region_by_name(*p1908, "Chipre", geo::AdminDetailLevel::Country);
                const auto* crete = find_region_by_name(*p1908, "Estado de Creta", geo::AdminDetailLevel::Country);
                const auto* egypt = find_region_by_name(*p1908, "Jedivato de Egipto", geo::AdminDetailLevel::Country);
                const auto* morocco = find_region_by_name(*p1908, "Sultanato de Marruecos", geo::AdminDetailLevel::Country);
                CHECK(ctx, bosnia != nullptr && bosnia->political_status == geo::PoliticalStatus::OccupiedTerritory);
                CHECK(ctx, bulgaria != nullptr && bulgaria->political_status == geo::PoliticalStatus::AutonomousVassal);
                CHECK(ctx, finland != nullptr && finland->political_status == geo::PoliticalStatus::AutonomousVassal);
                CHECK(ctx, cyprus != nullptr && cyprus->political_status == geo::PoliticalStatus::OccupiedTerritory);
                CHECK(ctx, crete != nullptr && crete->political_status == geo::PoliticalStatus::AutonomousVassal);
                CHECK(ctx, egypt != nullptr && egypt->political_status == geo::PoliticalStatus::OccupiedTerritory);
                CHECK(ctx, morocco != nullptr && morocco->political_status == geo::PoliticalStatus::IndependentMonarchy);

                // Verificar que existen provincias verificadas, reconstruidas, auxiliares y pendientes
                std::size_t cnt_ver = 0, cnt_rec = 0, cnt_aux = 0, cnt_pen = 0;
                for (const geo::GeoRegion& r : p1908->regions) {
                    if (r.detail_level != geo::AdminDetailLevel::Admin1) continue;
                    if (r.quality_category == geo::BoundaryQuality::VerifiedHistorical) ++cnt_ver;
                    else if (r.quality_category == geo::BoundaryQuality::ReconstructedHistorical) ++cnt_rec;
                    else if (r.quality_category == geo::BoundaryQuality::AdaptedAuxiliary ||
                             r.quality_category == geo::BoundaryQuality::ApproximateAuxiliary) ++cnt_aux;
                    else if (r.quality_category == geo::BoundaryQuality::PendingVerification) ++cnt_pen;
                }
                CHECK(ctx, cnt_ver >= 40U);
                CHECK(ctx, cnt_rec >= 4U);
                CHECK(ctx, cnt_aux >= 50U);
                CHECK(ctx, cnt_pen >= 1U);

                // Proyección a Nivel 1 (países) y Nivel 2 (divisiones internas) con recorte estricto
                world::WorldMap w_eu_c, w_eu_p;
                geo::RealMapContext c_eu_c, c_eu_p;
                CHECK(ctx, geo::build_real_world_map(*p1908, geo::AdminDetailLevel::Country, false, 640, 304, w_eu_c, c_eu_c).is_ok());
                CHECK_EQ(ctx, w_eu_c.nations.size(), static_cast<std::size_t>(30U));

                CHECK(ctx, geo::build_real_world_map(*p1908, geo::AdminDetailLevel::Admin1, false, 960, 490, w_eu_p, c_eu_p).is_ok());
                CHECK_EQ(ctx, w_eu_p.nations.size(), static_cast<std::size_t>(30U));
                CHECK(ctx, w_eu_p.provinces.size() >= 145U);

                // Verificaciones topológicas tras separación y unificación de 1908
                const auto find_wp = [&](const char* pname) -> const world::Province* {
                    for (const auto& wp : w_eu_p.provinces) {
                        if (wp.name == pname) return &wp;
                    }
                    return nullptr;
                };
                const auto* p_sarre = find_wp("Palatinado y Sarre");
                const auto* p_aragon = find_wp("Aragón (auxiliar)");
                const auto* p_corcega = find_wp("Córcega (auxiliar)");
                const auto* p_gotland = find_wp("Gotland (auxiliar)");
                const auto* p_finn = find_wp("Finnmark (auxiliar)");
                const auto* p_sinai = find_wp("Sinaí y Áqaba (auxiliar)");
                const auto* p_hiyaz = find_wp("Hiyaz septentrional (auxiliar)");
                const auto* p_alsacia = find_wp("Alsacia y Lorena");
                const auto* p_egeo = find_wp("Archipélago Egeo");
                CHECK(ctx, p_sarre != nullptr && p_sarre->nation_id == 0U && p_sarre->area_pixels >= 35U);
                CHECK(ctx, p_aragon != nullptr && p_aragon->nation_id == 7U && p_aragon->area_pixels >= 200U);
                CHECK(ctx, p_corcega != nullptr && p_corcega->nation_id == 4U && p_corcega->area_pixels >= 50U);
                CHECK(ctx, p_gotland != nullptr && p_gotland->nation_id == 15U && p_gotland->area_pixels >= 20U);
                CHECK(ctx, p_finn != nullptr && p_finn->nation_id == 14U && p_finn->area_pixels >= 20U);
                CHECK(ctx, p_sinai != nullptr && p_sinai->nation_id == 3U && p_sinai->area_pixels >= 200U);
                CHECK(ctx, p_hiyaz != nullptr && p_hiyaz->nation_id == 3U && p_hiyaz->area_pixels >= 500U);
                CHECK(ctx, p_alsacia != nullptr && p_alsacia->nation_id == 0U && p_alsacia->area_pixels >= 100U);
                CHECK(ctx, p_egeo != nullptr && p_egeo->nation_id == 3U && p_egeo->area_pixels >= 80U);
                CHECK(ctx, find_wp("Provincia de Hohenzollern") == nullptr);
                for (const auto& wp : w_eu_p.provinces) {
                    CHECK(ctx, wp.area_pixels > 0U);
                }

                // Verificar territorios de contexto (África, Arabia, Persia y Asia) + mascarado terrestre
                CHECK_EQ(ctx, p1908->context_countries.size(), static_cast<std::size_t>(9U));
                const auto has_ctx_code = [&](const char* code) -> bool {
                    for (const auto& cc : p1908->context_countries) {
                        if (cc.iso3 == code && !cc.simplified_geom.polygons.empty()) return true;
                    }
                    return false;
                };
                CHECK(ctx, has_ctx_code("AFR"));
                CHECK(ctx, has_ctx_code("SDN"));
                CHECK(ctx, has_ctx_code("FEZ"));
                CHECK(ctx, has_ctx_code("YEM"));
                CHECK(ctx, has_ctx_code("ARA"));
                CHECK(ctx, has_ctx_code("IRN"));
                CHECK(ctx, has_ctx_code("AFG"));
                CHECK(ctx, has_ctx_code("IND"));
                CHECK(ctx, has_ctx_code("ASI"));

                std::size_t ctx_px_count = 0U;
                for (std::uint8_t m : c_eu_p.neighbor_land_mask) {
                    if (m != 0U) ++ctx_px_count;
                }
                CHECK(ctx, ctx_px_count > 100000U);

                // Verificar clasificación costera real vs provincias interiores
                const auto* p_kosovo = find_wp("Valiato de Kosovo");
                const auto* p_castilla = find_wp("Castilla y Extremadura (auxiliar)");
                const auto* p_idf = find_wp("Isla de Francia y Centro (auxiliar)");
                const auto* p_argel = find_wp("Argel (auxiliar)");
                const auto* p_alto_eg = find_wp("Alto Egipto (auxiliar)");
                const auto* p_mesop = find_wp("Mesopotamia / Frontera árabe (auxiliar)");
                const auto* p_marr = find_wp("Marruecos septentrional (auxiliar)");
                CHECK(ctx, p_kosovo != nullptr && !p_kosovo->is_coastal);
                CHECK(ctx, p_castilla != nullptr && !p_castilla->is_coastal);
                CHECK(ctx, p_idf != nullptr && !p_idf->is_coastal);
                CHECK(ctx, p_argel != nullptr && p_argel->is_coastal);
                CHECK(ctx, p_alto_eg != nullptr && p_alto_eg->is_coastal);
                CHECK(ctx, p_mesop != nullptr && p_mesop->is_coastal);
                CHECK(ctx, p_marr != nullptr && p_marr->is_coastal);

                // Ninguna provincia de Nivel 2 puede estar fuera de la máscara del país padre de 1908
                const std::size_t px_n = static_cast<std::size_t>(w_eu_p.width) * static_cast<std::size_t>(w_eu_p.height);
                for (std::size_t i = 0; i < px_n; ++i) {
                    const std::uint16_t pid = w_eu_p.province_map[i];
                    if (pid == world::kNoProvince) continue;
                    const std::uint8_t nid = w_eu_p.provinces[pid].nation_id;
                    CHECK(ctx, nid < w_eu_p.nations.size());
                }

                // Ninguna provincia puede conservar micro-astillas terrestres <= 6 px adyacentes a otra provincia
                {
                    std::vector<std::uint8_t> visited(px_n, 0U);
                    std::vector<std::uint32_t> queue;
                    const int w = w_eu_p.width;
                    const int h = w_eu_p.height;
                    for (std::size_t i = 0; i < px_n; ++i) {
                        const std::uint16_t pid = w_eu_p.province_map[i];
                        if (pid == world::kNoProvince || visited[i] != 0U) continue;
                        queue.clear();
                        queue.push_back(static_cast<std::uint32_t>(i));
                        visited[i] = 1U;
                        bool touches_other_land = false;
                        for (std::size_t q = 0; q < queue.size(); ++q) {
                            const int idx = static_cast<int>(queue[q]);
                            const int x = idx % w;
                            const int y = idx / w;
                            for (int dy = -1; dy <= 1; ++dy) {
                                for (int dx = -1; dx <= 1; ++dx) {
                                    if (dx == 0 && dy == 0) continue;
                                    const int nx = x + dx;
                                    const int ny = y + dy;
                                    if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                                    const std::size_t nidx = static_cast<std::size_t>(ny) * static_cast<std::size_t>(w) + static_cast<std::size_t>(nx);
                                    const std::uint16_t npid = w_eu_p.province_map[nidx];
                                    if (npid == pid && visited[nidx] == 0U) {
                                        visited[nidx] = 1U;
                                        queue.push_back(static_cast<std::uint32_t>(nidx));
                                    } else if (npid != world::kNoProvince && npid != pid && (dx == 0 || dy == 0)) {
                                        touches_other_land = true;
                                    }
                                }
                            }
                        }
                        if (queue.size() <= 6U && w_eu_p.provinces[pid].area_pixels > 6U) {
                            CHECK(ctx, !touches_other_land);
                        }
                    }
                }

                // Renderizado RGBA válido a 960x490
                std::vector<std::uint32_t> rgba_eu;
                geo::RealMapLayerOptions eu_layers = {};
                CHECK(ctx, geo::bake_real_world_map_buffer(w_eu_p, c_eu_p, eu_layers, world::kNoProvince, 0U, rgba_eu).is_ok());
                CHECK_EQ(ctx, rgba_eu.size(), px_n);

                // Reloj de simulación inicia estrictamente el 1908-01-01 00:00:00 + economía + militar
                simulation::SimulationManager sim_eu;
                simulation::SimulationConfig sc_eu = {};
                sc_eu.start_date = simulation::WorldDate{
                    p1908->effective_start_year(), p1908->start_month, p1908->start_day, 0, 0, 0};
                sc_eu.rng_seed = 19081914ULL;
                sim_eu.initialize(sc_eu);
                CHECK_EQ(ctx, sim_eu.current_date().year, 1908);
                CHECK_EQ(ctx, static_cast<int>(sim_eu.current_date().month), 1);
                CHECK_EQ(ctx, static_cast<int>(sim_eu.current_date().day), 1);

                economy::EconomySystem econ_eu;
                geo::RealToGameEconomyScale eu_scale = {};
                CHECK(ctx, geo::initialize_real_world_economy(*p1908, c_eu_p, w_eu_p, eu_scale, sim_eu, econ_eu).is_ok());

                // Validar cobertura 100% de recursos + provincias de DOBLE recurso + agregación nacional
                std::size_t dbl_count = 0U;
                std::uint16_t sample_dbl_pid = world::kNoProvince;
                for (std::size_t i = 0; i < w_eu_p.provinces.size(); ++i) {
                    const auto pid = static_cast<std::uint16_t>(i);
                    const auto* pe = econ_eu.province_economy(pid);
                    CHECK(ctx, pe != nullptr);
                    if (pe == nullptr) continue;
                    CHECK(ctx, pe->effective_production > 0);
                    CHECK(ctx, pe->strategic_importance >= 1U && pe->strategic_importance <= 3U);
                    if (pe->has_secondary_resource) {
                        ++dbl_count;
                        CHECK(ctx, pe->secondary_production > 0);
                        CHECK(ctx, pe->secondary_resource == pe->primary_resource);
                        CHECK(ctx, pe->secondary_subtype == pe->primary_subtype);
                        CHECK_EQ(ctx, pe->secondary_production, pe->effective_production);
                        if (sample_dbl_pid == world::kNoProvince && pe->nation_id == 0U &&
                            pe->secondary_resource != economy::ResourceId::Money) {
                            sample_dbl_pid = pid;
                        }
                    }
                }
                CHECK(ctx, dbl_count >= 20U);
                if (p_sarre != nullptr) {
                    const auto* pe_s = econ_eu.province_economy(p_sarre->id);
                    CHECK(ctx, pe_s != nullptr && pe_s->has_secondary_resource &&
                               pe_s->primary_resource == economy::ResourceId::Coal &&
                               pe_s->secondary_resource == economy::ResourceId::Coal &&
                               pe_s->secondary_production == pe_s->effective_production);
                }

                // Comprobar que el total nacional suma primario + secundario exactamente
                if (const auto* nat0 = econ_eu.nation_economy(0U)) {
                    for (std::size_t r = 0; r < economy::kResourceCount; ++r) {
                        if (r == static_cast<std::size_t>(economy::ResourceId::Money)) continue;
                        std::int64_t expected_prod = 0;
                        for (std::size_t i = 0; i < w_eu_p.provinces.size(); ++i) {
                            const auto* pe = econ_eu.province_economy(static_cast<std::uint16_t>(i));
                            if (pe == nullptr || pe->nation_id != 0U) continue;
                            if (static_cast<std::size_t>(pe->primary_resource) == r) expected_prod += pe->effective_production;
                            if (pe->has_secondary_resource && static_cast<std::size_t>(pe->secondary_resource) == r) {
                                expected_prod += pe->secondary_production;
                            }
                        }
                        CHECK_EQ(ctx, nat0->resources[r].gross_production, expected_prod);
                    }
                }

                // Comprobar que modificar % en provincia doble también escala secondary_production
                if (sample_dbl_pid != world::kNoProvince) {
                    const auto* before = econ_eu.province_economy(sample_dbl_pid);
                    const std::int64_t old_sec = before->secondary_production;
                    CHECK(ctx, econ_eu.set_province_modifier_pct(sample_dbl_pid, 200));
                    CHECK(ctx, econ_eu.province_economy(sample_dbl_pid)->secondary_production >= old_sec);
                    // Transferencia de provincia doble mueve ambas fuentes del mismo recurso (2x) a la nueva nación
                    const auto s_idx = static_cast<std::size_t>(econ_eu.province_economy(sample_dbl_pid)->secondary_resource);
                    const std::int64_t n0_before = econ_eu.nation_economy(0U)->resources[s_idx].gross_production;
                    const std::int64_t n1_before = econ_eu.nation_economy(1U)->resources[s_idx].gross_production;
                    const std::int64_t total_amt = econ_eu.province_economy(sample_dbl_pid)->effective_production +
                                                   econ_eu.province_economy(sample_dbl_pid)->secondary_production;
                    CHECK(ctx, econ_eu.transfer_province_owner(sample_dbl_pid, 1U, sim_eu.current_time()));
                    CHECK_EQ(ctx, econ_eu.nation_economy(0U)->resources[s_idx].gross_production, n0_before - total_amt);
                    CHECK_EQ(ctx, econ_eu.nation_economy(1U)->resources[s_idx].gross_production, n1_before + total_amt);
                }

                // Re-inicializar limpio para prueba de sistema militar y guardado
                CHECK(ctx, geo::initialize_real_world_economy(*p1908, c_eu_p, w_eu_p, eu_scale, sim_eu, econ_eu).is_ok());

                military::MilitarySystem mil_eu;
                CHECK(ctx, mil_eu.initialize(w_eu_p, sim_eu, econ_eu, military::make_default_military_config(), p1908, &c_eu_p, true).is_ok());

                // Con África y Arabia en neighbor_land_mask, el Atlántico/Mediterráneo nunca conecta con el Mar Rojo por el Sáhara
                if (p_marr != nullptr && p_hiyaz != nullptr) {
                    const std::uint32_t port_marr = mil_eu.naval_graph().primary_port_for_province(p_marr->id);
                    const std::uint32_t port_hiyaz = mil_eu.naval_graph().primary_port_for_province(p_hiyaz->id);
                    CHECK(ctx, port_marr != military::kInvalidNavalNode);
                    CHECK(ctx, port_hiyaz != military::kInvalidNavalNode);
                    if (port_marr != military::kInvalidNavalNode && port_hiyaz != military::kInvalidNavalNode) {
                        std::vector<std::uint32_t> bad_path;
                        float bad_dist = 0.0f;
                        CHECK(ctx, !mil_eu.naval_graph().find_path_to_province(port_marr, p_hiyaz->id, bad_path, bad_dist));
                    }
                }
                // Con los estrechos daneses conectados, el Mar del Norte conecta con el Mar Báltico
                {
                    const world::Province* p_ns = nullptr;
                    const world::Province* p_bal = nullptr;
                    for (const auto& prov : w_eu_p.provinces) {
                        if (prov.name.find("Oldenburg") != std::string::npos) p_ns = &prov;
                        if (prov.name.find("Pomerania") != std::string::npos) p_bal = &prov;
                    }
                    if (p_ns != nullptr && p_bal != nullptr) {
                        std::vector<std::uint32_t> baltic_path;
                        float baltic_dist = 0.0f;
                        CHECK(ctx, mil_eu.naval_graph().find_path_between_provinces(p_ns->id, p_bal->id, baltic_path, baltic_dist));
                        CHECK(ctx, !baltic_path.empty());
                    }
                }
                if (p_kosovo != nullptr) {
                    CHECK_EQ(ctx, mil_eu.naval_graph().primary_port_for_province(p_kosovo->id), military::kInvalidNavalNode);
                }

                // Verificación de persistencia de escenario (IFSAV001) + CRC32
                sim_eu.advance_by_seconds(simulation::kSecondsPerDay * 10);
                geo::ScenarioSaveData sv;
                sv.scenario_code = p1908->code;
                sv.scenario_year = p1908->year;
                sv.detail_level = geo::AdminDetailLevel::Admin1;
                sv.start_date = simulation::WorldDate{1908, 1, 1, 0, 0, 0};
                sv.current_world_time = sim_eu.current_time();
                sv.selected_nation = 1U;
                sv.selected_province = 2U;
                sv.geopack_crc32 = eu_pack.payload_crc32;
                sv.sim_events_processed = sim_eu.events_processed();
                sv.sim_tick_count = sim_eu.tick_count();
                sv.sim_state_checksum = sim_eu.state_checksum();
                sv.sim_rng_state = sim_eu.rng().get_state().state;
                for (const auto& prov : w_eu_p.provinces) {
                    geo::SavedProvinceRecord rec;
                    rec.world_province_id = prov.id;
                    rec.nation_id = (prov.id == 2U) ? 1U : prov.nation_id;
                    if (const auto* b = c_eu_p.find_binding(prov.id)) {
                        rec.source_region_id = b->source_region_id;
                        rec.quality_category = b->quality_category;
                        rec.political_status = b->political_status;
                        rec.is_auxiliary = b->is_auxiliary;
                    }
                    sv.provinces.push_back(rec);
                }

                std::vector<std::uint8_t> save_buf;
                CHECK(ctx, geo::save_scenario_to_memory(sv, save_buf).is_ok());
                CHECK(ctx, !save_buf.empty());

                geo::ScenarioSaveData sv_loaded;
                CHECK(ctx, geo::load_scenario_from_memory(save_buf.data(), save_buf.size(), sv_loaded).is_ok());
                CHECK_STREQ(ctx, sv_loaded.scenario_code.c_str(), "HIST_1914_START_1908");
                CHECK_EQ(ctx, sv_loaded.start_date.year, 1908);
                CHECK_EQ(ctx, static_cast<int>(sv_loaded.start_date.month), 1);
                CHECK_EQ(ctx, static_cast<int>(sv_loaded.start_date.day), 1);
                CHECK_EQ(ctx, sv_loaded.current_world_time, sim_eu.current_time());
                CHECK_EQ(ctx, sv_loaded.geopack_crc32, eu_pack.payload_crc32);
                CHECK_EQ(ctx, sv_loaded.provinces.size(), w_eu_p.provinces.size());
                if (sv_loaded.provinces.size() > 2U) {
                    CHECK_EQ(ctx, static_cast<int>(sv_loaded.provinces[2U].nation_id), 1);
                }

                // Corrupción de guardado debe ser rechazada
                save_buf.back() ^= 0x01U;
                CHECK(ctx, !geo::load_scenario_from_memory(save_buf.data(), save_buf.size(), sv_loaded).is_ok());
            }
        }
    }
}

} // namespace engine::tests
