#include "tests/test_harness.hpp"

#include <cmath>
#include <cstdint>
#include <vector>

#include "engine/economy/economy_system.hpp"
#include "engine/economy/world_market.hpp"
#include "engine/geo/geo_projector.hpp"
#include "engine/geo/geo_scale.hpp"
#include "engine/military/military_system.hpp"
#include "engine/platform/platform.hpp"
#include "engine/province/province_manager.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/world/world_generator.hpp"
#include "engine/world/world_types.hpp"

namespace engine::tests {

namespace {

world::WorldMap make_europe_projected_world(int width, int height, geo::GeoProjection& out_proj) {
    out_proj = geo::GeoProjection{};
    out_proj.fit_bounds(-10.0f, 35.0f, 30.0f, 62.0f, width, height, 0.05f);

    world::WorldMap map;
    map.width = width;
    map.height = height;
    map.land_mask.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 1U);
    map.landmass_id.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 1U);
    map.province_map.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 0U);
    map.elevation.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 0.55f);
    map.water_distance.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 0U);

    // Franja marítima continua al oeste y al sur (nx < 0.18*W || ny > 0.56*H) que toca directamente
    // las provincias meridionales/costas de París (0) y Viena (2) en la misma cuenca navegable.
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const float nx = static_cast<float>(x) / static_cast<float>(width);
            const float ny = static_cast<float>(y) / static_cast<float>(height);
            if (nx < 0.18f || ny > 0.56f) {
                const std::size_t idx = static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                                        static_cast<std::size_t>(x);
                map.land_mask[idx] = 0U;
                map.landmass_id[idx] = 0U;
                map.elevation[idx] = 0.25f;
                map.province_map[idx] = world::kNoProvince;
            }
        }
    }

    // 2 naciones, 4 provincias terrestres conectadas por frontera real.
    // Centros colocados por coordenadas geográficas reales (París, Berlín, Viena, Varsovia)
    // proyectadas al lienzo `width x height`.
    struct CityDef {
        const char* name;
        float lon;
        float lat;
        std::uint8_t nation;
    };
    const CityDef cities[4] = {
        {"París", 2.3522f, 48.8566f, 0U},
        {"Berlín", 13.4050f, 52.5200f, 0U},
        {"Viena", 16.3738f, 48.2082f, 1U},
        {"Varsovia", 21.0122f, 52.2297f, 1U},
    };

    map.nations.resize(2);
    for (std::uint8_t n = 0U; n < 2U; ++n) {
        map.nations[n].id = n;
        map.nations[n].name = (n == 0U) ? "Potencia Occidental" : "Potencia Central";
    }

    map.provinces.resize(4);
    for (std::uint16_t i = 0U; i < 4U; ++i) {
        float px = 0.0f;
        float py = 0.0f;
        out_proj.lonlat_to_map(cities[i].lon, cities[i].lat, px, py);
        auto& pr = map.provinces[i];
        pr.id = i;
        pr.name = cities[i].name;
        pr.nation_id = cities[i].nation;
        pr.landmass_id = 1U;
        pr.center_x = px;
        pr.center_y = py;
        pr.area_pixels = 3500U;
        pr.is_coastal = (i == 0U || i == 2U);
        map.nations[pr.nation_id].provinces.push_back(i);
    }

    for (auto& pr : map.provinces) {
        pr.min_x = width;
        pr.min_y = height;
        pr.max_x = -1;
        pr.max_y = -1;
    }

    // Pintar ownership de province_map por Voronoi sobre las celdas terrestres.
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const std::size_t idx = static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                                    static_cast<std::size_t>(x);
            if (map.land_mask[idx] == 0U) continue;
            std::uint16_t best_pid = 0U;
            float best_d2 = 1e30f;
            for (std::uint16_t i = 0U; i < 4U; ++i) {
                const float dx = static_cast<float>(x) - map.provinces[i].center_x;
                const float dy = static_cast<float>(y) - map.provinces[i].center_y;
                const float d2 = dx * dx + dy * dy;
                if (d2 < best_d2) {
                    best_d2 = d2;
                    best_pid = i;
                }
            }
            map.province_map[idx] = best_pid;
            auto& bpr = map.provinces[best_pid];
            bpr.min_x = std::min(bpr.min_x, x);
            bpr.max_x = std::max(bpr.max_x, x);
            bpr.min_y = std::min(bpr.min_y, y);
            bpr.max_y = std::max(bpr.max_y, y);
        }
    }

    // Vecindades encadenadas 0-1-2-3 con puntos de cruce fronterizo medios reales.
    auto add_link = [&](std::uint16_t a, std::uint16_t b) {
        const float mx = 0.5f * (map.provinces[a].center_x + map.provinces[b].center_x);
        const float my = 0.5f * (map.provinces[a].center_y + map.provinces[b].center_y);
        world::ProvinceNeighbor n_ab{};
        n_ab.province_id = b;
        n_ab.border_length = 40U;
        n_ab.border_x = mx;
        n_ab.border_y = my;
        n_ab.has_border_point = true;
        map.provinces[a].neighbors.push_back(n_ab);

        world::ProvinceNeighbor n_ba{};
        n_ba.province_id = a;
        n_ba.border_length = 40U;
        n_ba.border_x = mx;
        n_ba.border_y = my;
        n_ba.has_border_point = true;
        map.provinces[b].neighbors.push_back(n_ba);
    };
    add_link(0U, 1U);
    add_link(1U, 2U);
    add_link(2U, 3U);

    return map;
}

world::WorldMap make_procedural_economy_world() {
    world::GenerationParams wparams = {};
    wparams.seed = 4242ULL;
    wparams.width = 240;
    wparams.height = 120;
    wparams.target_provinces = 28;
    wparams.min_island_pixels = 60;
    wparams.min_lake_pixels = 60;
    wparams.border_warp_strength = 8.0f;
    wparams.border_warp_frequency = 0.06f;

    world::WorldMap map;
    (void)world::generate_world(wparams, map);
    return map;
}

} // namespace

void test_unified_scale_haversine_and_zoom_invariance(TestContext& ctx) {
    using namespace engine::geo;
    using namespace engine::military;
    using namespace engine::economy;
    using namespace engine::simulation;

    CHECK(ctx, platform::initialize());

    // 1. Distancias reales Haversine de pares europeos conocidos (+-2 %).
    const double berlin_paris_km = GeoScaleEngine::haversine_distance_km(13.4050, 52.5200, 2.3522, 48.8566);
    const double london_paris_km = GeoScaleEngine::haversine_distance_km(-0.1276, 51.5072, 2.3522, 48.8566);
    const double rome_vienna_km = GeoScaleEngine::haversine_distance_km(12.4964, 41.9028, 16.3738, 48.2082);
    const double madrid_paris_km = GeoScaleEngine::haversine_distance_km(-3.7038, 40.4168, 2.3522, 48.8566);

    CHECK_NEAR(ctx, berlin_paris_km, 878.0, 18.0);
    CHECK_NEAR(ctx, london_paris_km, 344.0, 10.0);
    CHECK_NEAR(ctx, rome_vienna_km, 765.0, 18.0);
    CHECK_NEAR(ctx, madrid_paris_km, 1053.0, 22.0);

    // 2. Dos resoluciones visuales (640x304 vs 1920x912) sobre exactamente los mismos límites de Europa.
    GeoProjection proj_lo{};
    GeoProjection proj_hi{};
    world::WorldMap map_lo = make_europe_projected_world(640, 304, proj_lo);
    world::WorldMap map_hi = make_europe_projected_world(1920, 912, proj_hi);

    GeoScaleEngine scale_lo;
    GeoScaleEngine scale_hi;
    scale_lo.bind_projection(proj_lo, MapScaleProfile::Europe10P);
    scale_hi.bind_projection(proj_hi, MapScaleProfile::Europe10P);

    CHECK(ctx, scale_lo.is_bound_to_projection());
    CHECK(ctx, scale_hi.is_bound_to_projection());
    CHECK(ctx, scale_lo.mean_km_per_map_px() > scale_hi.mean_km_per_map_px() * 2.5f);

    // Ida y vuelta lon/lat <-> metros reales.
    const MetricPoint mp_berlin = scale_lo.lonlat_to_meters(13.4050, 52.5200);
    double r_lon = 0.0, r_lat = 0.0;
    scale_lo.meters_to_lonlat(mp_berlin, r_lon, r_lat);
    CHECK_NEAR(ctx, r_lon, 13.4050, 1e-6);
    CHECK_NEAR(ctx, r_lat, 52.5200, 1e-6);

    // Misma distancia real en km entre París (prov 0) y Berlín (prov 1) en 640x304 y en 1920x912.
    const double dist_lo = scale_lo.distance_km_map(
        map_lo.provinces[0].center_x, map_lo.provinces[0].center_y,
        map_lo.provinces[1].center_x, map_lo.provinces[1].center_y);
    const double dist_hi = scale_hi.distance_km_map(
        map_hi.provinces[0].center_x, map_hi.provinces[0].center_y,
        map_hi.provinces[1].center_x, map_hi.provinces[1].center_y);
    CHECK_NEAR(ctx, dist_lo, berlin_paris_km, 20.0);
    CHECK_NEAR(ctx, dist_lo, dist_hi, 0.25);

    // Tiempo de viaje en segundos invariante frente a la resolución.
    const std::int64_t t_lo = GeoScaleEngine::travel_time_seconds(dist_lo, 36.0, 100.0);
    const std::int64_t t_hi = GeoScaleEngine::travel_time_seconds(dist_hi, 36.0, 100.0);
    CHECK_NEAR(ctx, static_cast<double>(t_lo), static_cast<double>(t_hi), 25.0);

    // 3. Dos motores MilitarySystem completos a distinta resolución (640x304 vs 1920x912):
    // alcances, visión, velocidad en km/h y duración de ruta deben coincidir.
    SimulationManager sim_lo, sim_hi;
    SimulationConfig scfg{};
    scfg.start_paused = true;
    sim_lo.initialize(scfg);
    sim_hi.initialize(scfg);

    EconomySystem econ_lo, econ_hi;
    EconomyConfig ecfg{};
    CHECK(ctx, econ_lo.initialize(map_lo, sim_lo, ecfg).is_ok());
    CHECK(ctx, econ_hi.initialize(map_hi, sim_hi, ecfg).is_ok());

    MilitaryConfig mcfg = make_default_military_config();
    MilitarySystem mil_lo, mil_hi;
    CHECK(ctx, mil_lo.initialize(map_lo, sim_lo, econ_lo, mcfg, nullptr, nullptr, false).is_ok());
    CHECK(ctx, mil_hi.initialize(map_hi, sim_hi, econ_hi, mcfg, nullptr, nullptr, false).is_ok());
    mil_lo.set_geo_scale(scale_lo);
    mil_hi.set_geo_scale(scale_hi);

    std::uint32_t a_lo = 0U;
    std::uint32_t a_hi = 0U;
    CHECK(ctx, mil_lo.spawn_units_direct(0U, 0U, UnitType::Infantry, 5, &a_lo).is_ok());
    CHECK(ctx, mil_hi.spawn_units_direct(0U, 0U, UnitType::Infantry, 5, &a_hi).is_ok());

    std::vector<std::uint16_t> route_lo, route_hi;
    float dpx_lo = 0.0f, dpx_hi = 0.0f;
    std::int64_t sec_lo = 0, sec_hi = 0;
    CHECK(ctx, mil_lo.find_route(a_lo, 1U, route_lo, dpx_lo, sec_lo).is_ok());
    CHECK(ctx, mil_hi.find_route(a_hi, 1U, route_hi, dpx_hi, sec_hi).is_ok());
    CHECK(ctx, dpx_hi > dpx_lo * 2.5f); // En píxeles es 3x mayor...
    // ...pero en segundos reales de marcha son equivalentes (~24 h para ~878 km a 36 km/h).
    CHECK(ctx, std::abs(sec_lo - sec_hi) <= 120);
    CHECK_NEAR(ctx, static_cast<double>(sec_lo) / 3600.0, berlin_paris_km / 36.0, 1.5);

    CHECK_NEAR(ctx, mil_lo.unit_bombard_range_km(UnitType::Artillery), 150.0f, 0.01f);
    CHECK_NEAR(ctx, mil_hi.unit_bombard_range_km(UnitType::Artillery), 150.0f, 0.01f);
    CHECK_NEAR(ctx, mil_lo.army_view_range_km(a_lo), mil_hi.army_view_range_km(a_hi), 0.01f);
    // Provincia 1 (Berlín, llanura interior 100%) -> exactamente 36 km/h en ambas resoluciones.
    CHECK_EQ(ctx, mil_lo.effective_army_speed_kmh(a_lo, 1U), 36);
    CHECK_EQ(ctx, mil_hi.effective_army_speed_kmh(a_hi, 1U), 36);
}

void test_unified_scale_movement_ranges_visibility_stealth(TestContext& ctx) {
    using namespace engine::geo;
    using namespace engine::military;
    using namespace engine::economy;
    using namespace engine::simulation;

    GeoProjection proj{};
    world::WorldMap map = make_europe_projected_world(640, 304, proj);
    GeoScaleEngine scale;
    scale.bind_projection(proj, MapScaleProfile::Europe10P);

    SimulationManager sim;
    SimulationConfig scfg{};
    scfg.start_paused = true;
    sim.initialize(scfg);

    EconomySystem econ;
    CHECK(ctx, econ.initialize(map, sim, EconomyConfig{}).is_ok());

    MilitaryConfig mcfg = make_default_military_config();
    MilitarySystem mil;
    CHECK(ctx, mil.initialize(map, sim, econ, mcfg, nullptr, nullptr, false).is_ok());
    mil.set_geo_scale(scale);

    // 1. Verificar velocidades métricas de referencia S1914 (propia, enemiga 35 %, ferrocarril 250 %).
    std::uint32_t inf_id = 0U, cav_id = 0U, art_id = 0U, car_id = 0U, cruiser_id = 0U, sub_id = 0U, obs_id = 0U;
    CHECK(ctx, mil.spawn_units_direct(0U, 0U, UnitType::Infantry, 10, &inf_id).is_ok());
    CHECK(ctx, mil.spawn_units_direct(0U, 0U, UnitType::Cavalry, 3, &cav_id).is_ok());
    CHECK(ctx, mil.spawn_units_direct(0U, 0U, UnitType::Artillery, 2, &art_id).is_ok());
    CHECK(ctx, mil.spawn_units_direct(0U, 0U, UnitType::ArmoredCar, 2, &car_id).is_ok());
    CHECK(ctx, mil.spawn_units_direct(0U, 0U, UnitType::ObservationBalloon, 1, &obs_id).is_ok());

    // En Berlín (prov 1, llanura interior propia 100%) -> velocidades exactas S1914.
    CHECK_EQ(ctx, mil.effective_army_speed_kmh(inf_id, 1U), 36);
    CHECK_EQ(ctx, mil.effective_army_speed_kmh(cav_id, 1U), 48);
    CHECK_EQ(ctx, mil.effective_army_speed_kmh(art_id, 1U), 25);
    CHECK_EQ(ctx, mil.effective_army_speed_kmh(car_id, 1U), 72);
    // Territorio enemigo (prov 3, Varsovia llanura): 35 % de 36 km/h = 12.6 -> 13 km/h.
    CHECK_NEAR(ctx, static_cast<double>(mil.effective_army_speed_kmh(inf_id, 3U)), 12.6, 1.0);
    // Con ferrocarril propio operativo (250 %) en Berlín: 36 * 2.5 = 90 km/h.
    mil.grant_infrastructure_direct(1U, true, false);
    CHECK_EQ(ctx, mil.effective_army_speed_kmh(inf_id, 1U), 90);
    mil.grant_infrastructure_direct(1U, false, false);

    // 2. Movimiento continuo e interpolación suave de posición mundial en ruta 0 -> 1.
    std::vector<std::uint16_t> route;
    float dpx = 0.0f;
    std::int64_t travel_s = 0;
    CHECK(ctx, mil.find_route(inf_id, 1U, route, dpx, travel_s).is_ok());
    CHECK(ctx, travel_s > 3600);
    CHECK(ctx, mil.issue_move_order(inf_id, 1U).is_ok());

    float x0 = 0.0f, y0 = 0.0f;
    mil.army_world_position(*mil.find_army(inf_id), sim.current_time(), x0, y0);
    CHECK_NEAR(ctx, x0, map.provinces[0].center_x, 0.5f);

    sim.advance_by_seconds(travel_s / 2);
    float xmid = 0.0f, ymid = 0.0f;
    mil.army_world_position(*mil.find_army(inf_id), sim.current_time(), xmid, ymid);
    CHECK(ctx, xmid > map.provinces[0].center_x + 5.0f && xmid < map.provinces[1].center_x - 5.0f);

    sim.advance_by_seconds(travel_s - (travel_s / 2) + 5);
    const Army* arrived = mil.find_army(inf_id);
    CHECK(ctx, arrived != nullptr);
    CHECK_EQ(ctx, arrived->location_province, static_cast<std::uint16_t>(1U));
    CHECK(ctx, arrived->state != OperationalState::InTransit);

    // 3. Movimiento naval continuo y velocidad de Crucero (40 km/h) vs Acorazado (30 km/h).
    CHECK(ctx, mil.spawn_units_direct(0U, 0U, UnitType::Cruiser, 1, &cruiser_id).is_ok());
    CHECK(ctx, mil.spawn_units_direct(1U, 2U, UnitType::Submarine, 1, &sub_id).is_ok());
    CHECK_EQ(ctx, mil.effective_army_speed_kmh(cruiser_id, world::kNoProvince), 40);

    const Army* cruiser_army = mil.find_army(cruiser_id);
    CHECK(ctx, cruiser_army != nullptr && cruiser_army->naval_node_id != kInvalidNavalNode);
    if (cruiser_army != nullptr && cruiser_army->naval_node_id != kInvalidNavalNode) {
        const NavalNode* cnode = mil.naval_graph().node(cruiser_army->naval_node_id);
        if (cnode != nullptr && !cnode->edges.empty()) {
            std::uint32_t goal_node = cnode->edges.front().to;
            const NavalNode* gnode = mil.naval_graph().node(goal_node);
            if (gnode != nullptr && !gnode->edges.empty() && gnode->edges.front().to != cnode->id) {
                goal_node = gnode->edges.front().to;
            }
            CHECK(ctx, mil.issue_naval_move_to_node(cruiser_id, goal_node).is_ok());
            const Army* cmov = mil.find_army(cruiser_id);
            CHECK(ctx, cmov != nullptr && cmov->state == OperationalState::InTransit);
            const std::int64_t rem = mil.remaining_route_seconds(cruiser_id, sim.current_time());
            CHECK(ctx, rem > 0);
            sim.advance_by_seconds(rem + 5);
            CHECK(ctx, mil.find_army(cruiser_id)->state != OperationalState::InTransit);
        }
    }

    // 4. Perfiles de mapa 10p vs 31p para alcances (x3) y visión del globo de observación (300 km).
    CHECK_NEAR(ctx, mil.unit_bombard_range_km(UnitType::Artillery), 150.0f, 0.01f);
    CHECK_NEAR(ctx, mil.unit_bombard_range_km(UnitType::Cruiser), 120.0f, 0.01f);
    CHECK_NEAR(ctx, mil.unit_bombard_range_km(UnitType::Battleship), 225.0f, 0.01f);
    CHECK_NEAR(ctx, mil.unit_bombard_range_km(UnitType::RailroadGun), 450.0f, 0.01f);
    CHECK_NEAR(ctx, mil.unit_view_range_km(UnitType::ObservationBalloon), 300.0f, 0.01f);
    CHECK_NEAR(ctx, mil.air_operational_range_km(UnitType::Fighter), 250.0f, 0.01f);
    CHECK_NEAR(ctx, mil.air_operational_range_km(UnitType::Bomber), 350.0f, 0.01f);

    GeoScaleEngine scale_31p = scale;
    scale_31p.set_profile(MapScaleProfile::GreatWar31P);
    mil.set_geo_scale(scale_31p);
    CHECK_NEAR(ctx, mil.unit_bombard_range_km(UnitType::Artillery), 300.0f, 0.01f);
    CHECK_NEAR(ctx, mil.unit_bombard_range_km(UnitType::Battleship), 600.0f, 0.01f);
    mil.set_geo_scale(scale);

    // 5. Doble círculo de detección y sigilo submarino.
    // Ponemos una guarnición enemiga de nación 1 en Viena (prov 2) y una en Varsovia (prov 3).
    std::uint32_t vienna_enemy = 0U, warsaw_enemy = 0U;
    CHECK(ctx, mil.spawn_units_direct(1U, 2U, UnitType::Infantry, 4, &vienna_enemy).is_ok());
    CHECK(ctx, mil.spawn_units_direct(1U, 3U, UnitType::Infantry, 4, &warsaw_enemy).is_ok());
    // Berlín -> Viena son ~524 km; desplazamos un globo aliado (300 km visión) a Berlín y probamos distancia.
    // En Berlín (prov 1), el ejército `obs_id` está en París (prov 0); lo movemos directo vía nueva unidad en Viena/Berlín.
    std::uint32_t berlin_inf = 0U, vienna_sub = 0U;
    CHECK(ctx, mil.spawn_units_direct(0U, 1U, UnitType::Infantry, 2, &berlin_inf).is_ok());
    CHECK(ctx, mil.spawn_units_direct(1U, 2U, UnitType::Submarine, 1, &vienna_sub).is_ok());

    // Desde París/Berlín, Varsovia (~517 km desde Berlín) queda fuera del radio de visión de Infantería (150 km).
    bool identified = false;
    CHECK(ctx, !mil.is_army_detected_by_nation(warsaw_enemy, 0U, &identified));
    // Submarino en puerto de Viena NO es detectado por tropas terrestres ordinarias.
    CHECK(ctx, !mil.is_army_detected_by_nation(vienna_sub, 0U, &identified));

    // Colocamos un submarino enemigo en la costa de París (prov 0) y si el crucero está a <= 45 km lo detecta.
    std::uint32_t vienna_sub_local = 0U;
    CHECK(ctx, mil.spawn_units_direct(1U, 0U, UnitType::Submarine, 1, &vienna_sub_local).is_ok());
    if (mil.find_army(cruiser_id) != nullptr && mil.find_army(vienna_sub_local) != nullptr) {
        float cx = 0.0f, cy = 0.0f, sx = 0.0f, sy = 0.0f;
        mil.army_world_position(*mil.find_army(cruiser_id), sim.current_time(), cx, cy);
        mil.army_world_position(*mil.find_army(vienna_sub_local), sim.current_time(), sx, sy);
        const float d_cruiser_sub = static_cast<float>(scale.distance_km_map(cx, cy, sx, sy));
        const bool detected_near = mil.is_army_detected_by_nation(vienna_sub_local, 0U, &identified);
        if (d_cruiser_sub <= 45.0f) {
            CHECK(ctx, detected_near);
        }
    }
    // En Viena (prov 2) desplegamos un Globo de Observación aliado (300 km visión, 150 km identificación):
    // 1) Las fuerzas terrestres en Viena sí quedan dentro del círculo interior y son identificadas.
    // 2) El submarino en puerto de Viena (~180 km, < 300 km) permanece oculto por sigilo submarino
    //    mientras no entre en combate o patrulla ASW cercana.
    std::uint32_t obs_vienna_ally = 0U;
    CHECK(ctx, mil.spawn_units_direct(0U, 2U, UnitType::ObservationBalloon, 1, &obs_vienna_ally).is_ok());
    CHECK(ctx, mil.is_army_detected_by_nation(vienna_enemy, 0U, &identified));
    CHECK(ctx, identified);
    CHECK(ctx, !mil.is_army_detected_by_nation(vienna_sub, 0U, &identified));
    // Al entrar en combate, el submarino queda revelado dentro del alcance visual del globo.
    if (Army* sub_mut = mil.find_army_mut(vienna_sub)) {
        sub_mut->active_battle_id = 999U;
        CHECK(ctx, mil.is_army_detected_by_nation(vienna_sub, 0U, &identified));
        sub_mut->active_battle_id = kInvalidMilitaryId;
    }
}

void test_unified_scale_province_capital_morale_and_revolt(TestContext& ctx) {
    using namespace engine::geo;
    using namespace engine::military;
    using namespace engine::economy;
    using namespace engine::province;
    using namespace engine::simulation;

    // 1. Fórmulas puras S1914 en GeoScaleEngine.
    CHECK_EQ(ctx, GeoScaleEngine::capital_distance_morale_penalty(200.0, 36.0), 0); // < 0.4 días (345.6 km)
    CHECK_EQ(ctx, GeoScaleEngine::capital_distance_morale_penalty(10000.0, 36.0), -35); // Tope -35
    CHECK(ctx, GeoScaleEngine::effective_capital_distance_km(1000.0, true, false) < 410.0);
    CHECK(ctx, GeoScaleEngine::effective_capital_distance_km(1000.0, false, true) < 660.0);

    CHECK_NEAR(ctx, GeoScaleEngine::revolt_chance_pct(35.0, 0.0), 0.0, 1e-6);
    CHECK_NEAR(ctx, GeoScaleEngine::revolt_chance_pct(23.33, 0.0), 30.0, 0.1);
    CHECK_NEAR(ctx, GeoScaleEngine::revolt_chance_pct(23.33, 18.0), 12.0, 0.1);
    CHECK_NEAR(ctx, GeoScaleEngine::revolt_chance_pct(23.33, 35.0), 0.0, 1e-6);

    // 2. Integración real en ProvinceManager con escala proyectada.
    GeoProjection proj{};
    world::WorldMap map = make_europe_projected_world(640, 304, proj);
    GeoScaleEngine scale;
    scale.bind_projection(proj, MapScaleProfile::Europe10P);

    SimulationManager sim;
    sim.initialize(SimulationConfig{});
    EconomySystem econ;
    CHECK(ctx, econ.initialize(map, sim, EconomyConfig{}).is_ok());
    MilitarySystem mil;
    CHECK(ctx, mil.initialize(map, sim, econ, make_default_military_config(), nullptr, nullptr, false).is_ok());
    mil.set_geo_scale(scale);

    ProvinceManager pm;
    CHECK(ctx, pm.initialize(map, sim, econ, mil, nullptr, nullptr, nullptr, ProvinceConfig{}, nullptr).is_ok());
    pm.set_geo_scale(scale);

    // Distancia real capital París (prov 0) -> Berlín (prov 1) ~878 km.
    const std::uint16_t cap0 = pm.nation_capital(0U);
    CHECK(ctx, cap0 == 0U || cap0 == 1U);
    const std::uint16_t other0 = (cap0 == 0U) ? 1U : 0U;
    CHECK_NEAR(ctx, pm.province_capital_distance_km(cap0), 0.0, 0.01);
    CHECK_NEAR(ctx, pm.province_capital_distance_km(other0), 878.0, 22.0);

    // Moral 20 % sin guarnición -> riesgo ~40 %; con guarnición suficiente -> 0 %.
    CHECK(ctx, pm.set_province_morale_for_test(0U, 20));
    CHECK_NEAR(ctx, pm.evaluate_revolt_chance_pct(0U, 0.0), (33.33 - 20.0) * 3.0, 0.1);
    CHECK_NEAR(ctx, pm.evaluate_revolt_chance_pct(0U, 50.0), 0.0, 1e-6);
}

void test_unified_scale_hourly_economy_and_cross_subsystems(TestContext& ctx) {
    using namespace engine::economy;
    using namespace engine::military;
    using namespace engine::province;
    using namespace engine::simulation;

    world::WorldMap map = make_procedural_economy_world();
    CHECK(ctx, !map.provinces.empty());

    // 1. Comparar 24 pasos de 1 hora (flujo horario progresivo) contra avance directo de 1 día.
    SimulationManager sim_hourly, sim_daily;
    SimulationConfig scfg{};
    scfg.rng_seed = 9914ULL;
    scfg.start_paused = true;
    sim_hourly.initialize(scfg);
    sim_daily.initialize(scfg);

    EconomyConfig ecfg{};
    ecfg.enable_hourly_flows = true;
    ecfg.hourly_interval_seconds = kSecondsPerHour;
    ecfg.cycle_interval_seconds = kSecondsPerDay;

    EconomySystem econ_hourly, econ_daily;
    CHECK(ctx, econ_hourly.initialize(map, sim_hourly, ecfg).is_ok());
    CHECK(ctx, econ_daily.initialize(map, sim_daily, ecfg).is_ok());
    CHECK(ctx, econ_hourly.hourly_flows_active());

    const NationalEconomy nat0_start = *econ_hourly.nation_economy(0U);
    const std::size_t grain = static_cast<std::size_t>(ResourceId::Grain);
    const std::int64_t expected_daily_net =
        nat0_start.resources[grain].production - nat0_start.resources[grain].consumption;

    // Avanzar 1 hora: el inventario cambia progresivamente si hay flujo neto suficiente.
    sim_hourly.step_one_hour();
    CHECK_EQ(ctx, econ_hourly.diagnostics().hourly_ticks_processed, static_cast<std::uint64_t>(1U));
    CHECK_EQ(ctx, econ_hourly.diagnostics().cycles_processed, static_cast<std::uint64_t>(0U));
    if (std::abs(expected_daily_net) >= 24) {
        const std::int64_t delta_1h = econ_hourly.nation_economy(0U)->resources[grain].stock -
                                      nat0_start.resources[grain].stock;
        CHECK(ctx, delta_1h != 0);
        CHECK(ctx, std::abs(delta_1h) < std::abs(expected_daily_net));
    }

    // Avanzar hasta la hora 12 y guardar/recargar snapshot binario ECO1 v4 a mitad de día.
    for (int h = 1; h < 12; ++h) {
        sim_hourly.step_one_hour();
    }
    CHECK_EQ(ctx, econ_hourly.diagnostics().hourly_ticks_processed, static_cast<std::uint64_t>(12U));
    const std::int64_t delta_12h = econ_hourly.nation_economy(0U)->resources[grain].stock -
                                   nat0_start.resources[grain].stock;
    CHECK_NEAR(ctx, static_cast<double>(delta_12h), 0.5 * static_cast<double>(expected_daily_net), 2.5);

    std::vector<std::uint8_t> eco_blob;
    CHECK(ctx, econ_hourly.export_binary(eco_blob));
    EconomySystem econ_reloaded;
    SimulationManager sim_reloaded;
    sim_reloaded.initialize(scfg);
    CHECK(ctx, econ_reloaded.initialize(map, sim_reloaded, ecfg).is_ok());
    CHECK(ctx, econ_reloaded.import_binary(eco_blob.data(), eco_blob.size()));
    std::vector<std::uint8_t> sim_blob;
    CHECK(ctx, sim_hourly.export_binary(sim_blob));
    CHECK(ctx, sim_reloaded.import_binary(sim_blob.data(), sim_blob.size()));
    CHECK_EQ(ctx, econ_reloaded.compute_checksum(), econ_hourly.compute_checksum());

    // Completar las 12 horas restantes hasta llegar a 24h exactas.
    for (int h = 12; h < 24; ++h) {
        sim_hourly.step_one_hour();
        sim_reloaded.step_one_hour();
    }
    sim_daily.step_one_day();

    CHECK_EQ(ctx, econ_hourly.diagnostics().hourly_ticks_processed, static_cast<std::uint64_t>(24U));
    CHECK_EQ(ctx, econ_hourly.diagnostics().cycles_processed, static_cast<std::uint64_t>(1U));
    CHECK_EQ(ctx, econ_daily.diagnostics().cycles_processed, static_cast<std::uint64_t>(1U));
    CHECK_EQ(ctx, econ_reloaded.diagnostics().cycles_processed, static_cast<std::uint64_t>(1U));

    // Conservación exacta: 24 ticks horarios producen exactamente el mismo inventario final en todos los recursos.
    for (std::size_t n = 0; n < econ_hourly.nation_count(); ++n) {
        const NationalEconomy* nh = econ_hourly.nation_economy(static_cast<std::uint8_t>(n));
        const NationalEconomy* nd = econ_daily.nation_economy(static_cast<std::uint8_t>(n));
        const NationalEconomy* nr = econ_reloaded.nation_economy(static_cast<std::uint8_t>(n));
        CHECK(ctx, nh != nullptr && nd != nullptr && nr != nullptr);
        for (std::size_t r = 0; r < kResourceCount; ++r) {
            CHECK_EQ(ctx, nh->resources[r].stock, nd->resources[r].stock);
            CHECK_EQ(ctx, nr->resources[r].stock, nd->resources[r].stock);
        }
    }

    // 2. Coherencia temporal entre subsistemas (Economy + Province + Market en 1h vs 24h).
    SimulationManager sim_all;
    sim_all.initialize(scfg);
    EconomySystem econ_all;
    CHECK(ctx, econ_all.initialize(map, sim_all, ecfg).is_ok());
    MilitarySystem mil_all;
    CHECK(ctx, mil_all.initialize(map, sim_all, econ_all, make_default_military_config(), nullptr, nullptr, false).is_ok());
    ProvinceManager pm_all;
    CHECK(ctx, pm_all.initialize(map, sim_all, econ_all, mil_all, nullptr, nullptr, nullptr, ProvinceConfig{}, nullptr).is_ok());
    WorldMarket market_all;
    CHECK(ctx, market_all.initialize(econ_all, sim_all, MarketConfig{}).is_ok());

    sim_all.step_one_hour();
    CHECK_EQ(ctx, econ_all.diagnostics().hourly_ticks_processed, static_cast<std::uint64_t>(1U));
    CHECK_EQ(ctx, econ_all.diagnostics().cycles_processed, static_cast<std::uint64_t>(0U));
    CHECK_EQ(ctx, pm_all.diagnostics().morale_cycles_processed, static_cast<std::uint64_t>(0U));
    CHECK_EQ(ctx, market_all.diagnostics().cycles_processed, static_cast<std::uint64_t>(0U));

    for (int h = 1; h < 24; ++h) {
        sim_all.step_one_hour();
    }
    CHECK_EQ(ctx, econ_all.diagnostics().hourly_ticks_processed, static_cast<std::uint64_t>(24U));
    CHECK_EQ(ctx, econ_all.diagnostics().cycles_processed, static_cast<std::uint64_t>(1U));
    CHECK_EQ(ctx, pm_all.diagnostics().morale_cycles_processed, static_cast<std::uint64_t>(1U));
    CHECK_EQ(ctx, market_all.diagnostics().cycles_processed, static_cast<std::uint64_t>(1U));
}

} // namespace engine::tests
