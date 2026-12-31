#include "engine/geo/geo_scale.hpp"

#include <algorithm>
#include <cmath>

#include "engine/military/military_types.hpp"

namespace engine::geo {

namespace {

constexpr double kPiD = 3.14159265358979323846;
constexpr double kDegToRad = kPiD / 180.0;

} // namespace

void GeoScaleEngine::bind_projection(const GeoProjection& proj, MapScaleProfile profile) noexcept {
    proj_ = proj;
    profile_ = profile;
    has_projection_ = (proj.pixels_per_deg > 1e-4f && proj.cos_mid_lat > 1e-4f);
    if (!has_projection_) {
        bind_reference_scale(kDefaultReferenceKmPerPx, profile);
        return;
    }

    origin_lon_deg_ = 0.5 * (static_cast<double>(proj.min_lon) + static_cast<double>(proj.max_lon));
    origin_lat_deg_ = 0.5 * (static_cast<double>(proj.min_lat) + static_cast<double>(proj.max_lat));
    cos_origin_lat_ = std::max(0.2, std::cos(origin_lat_deg_ * kDegToRad));

    // Escala derivada directamente de la proyección real (1 grado lat = ~111.195 km)
    const double km_per_px_y = kKmPerDegLat / static_cast<double>(proj.pixels_per_deg);
    // En la proyección equirectangular compensada, Δx = Δlon * cos(mid_lat) * pixels_per_deg
    // y la distancia zonal real a latitud media es Δlon * cos(mid_lat) * kKmPerDegLat -> escala isótropa.
    const double km_per_px_x = km_per_px_y;
    km_per_px_x_ = static_cast<float>(std::max(0.01, km_per_px_x));
    km_per_px_y_ = static_cast<float>(std::max(0.01, km_per_px_y));
    mean_km_per_px_ = 0.5f * (km_per_px_x_ + km_per_px_y_);
}

void GeoScaleEngine::bind_reference_scale(float km_per_map_px, MapScaleProfile profile) noexcept {
    has_projection_ = false;
    profile_ = profile;
    const float safe = std::max(0.01f, km_per_map_px);
    km_per_px_x_ = safe;
    km_per_px_y_ = safe;
    mean_km_per_px_ = safe;
    origin_lon_deg_ = 10.0;
    origin_lat_deg_ = 50.0;
    cos_origin_lat_ = std::cos(origin_lat_deg_ * kDegToRad);
}

double GeoScaleEngine::haversine_distance_km(
    double lon1_deg,
    double lat1_deg,
    double lon2_deg,
    double lat2_deg) noexcept {
    const double dlat = (lat2_deg - lat1_deg) * kDegToRad;
    const double dlon = (lon2_deg - lon1_deg) * kDegToRad;
    const double rlat1 = lat1_deg * kDegToRad;
    const double rlat2 = lat2_deg * kDegToRad;

    const double s_dlat = std::sin(0.5 * dlat);
    const double s_dlon = std::sin(0.5 * dlon);
    const double a = s_dlat * s_dlat + std::cos(rlat1) * std::cos(rlat2) * s_dlon * s_dlon;
    const double clamped = std::clamp(a, 0.0, 1.0);
    const double c = 2.0 * std::atan2(std::sqrt(clamped), std::sqrt(1.0 - clamped));
    return kEarthRadiusKm * c;
}

double GeoScaleEngine::haversine_distance_m(
    double lon1_deg,
    double lat1_deg,
    double lon2_deg,
    double lat2_deg) noexcept {
    return haversine_distance_km(lon1_deg, lat1_deg, lon2_deg, lat2_deg) * kMetersPerKm;
}

MetricPoint GeoScaleEngine::lonlat_to_meters(double lon_deg, double lat_deg) const noexcept {
    const double dx_km = (lon_deg - origin_lon_deg_) * cos_origin_lat_ * kKmPerDegLat;
    const double dy_km = (lat_deg - origin_lat_deg_) * kKmPerDegLat;
    return MetricPoint{dx_km * kMetersPerKm, dy_km * kMetersPerKm};
}

void GeoScaleEngine::meters_to_lonlat(
    const MetricPoint& pt,
    double& out_lon_deg,
    double& out_lat_deg) const noexcept {
    const double safe_cos = std::max(0.2, cos_origin_lat_);
    out_lat_deg = origin_lat_deg_ + (pt.north_m / kMetersPerKm) / kKmPerDegLat;
    out_lon_deg = origin_lon_deg_ + (pt.east_m / kMetersPerKm) / (kKmPerDegLat * safe_cos);
}

double GeoScaleEngine::distance_km_map(float mx0, float my0, float mx1, float my1) const noexcept {
    if (has_projection_) {
        float lon0 = 0.0f, lat0 = 0.0f;
        float lon1 = 0.0f, lat1 = 0.0f;
        proj_.map_to_lonlat(mx0, my0, lon0, lat0);
        proj_.map_to_lonlat(mx1, my1, lon1, lat1);
        return haversine_distance_km(
            static_cast<double>(lon0), static_cast<double>(lat0),
            static_cast<double>(lon1), static_cast<double>(lat1));
    }
    const double dx = static_cast<double>(mx1 - mx0) * static_cast<double>(km_per_px_x_);
    const double dy = static_cast<double>(my1 - my0) * static_cast<double>(km_per_px_y_);
    return std::hypot(dx, dy);
}

double GeoScaleEngine::distance_m_map(float mx0, float my0, float mx1, float my1) const noexcept {
    return distance_km_map(mx0, my0, mx1, my1) * kMetersPerKm;
}

float GeoScaleEngine::km_to_map_px(float km) const noexcept {
    if (km <= 0.0f) return 0.0f;
    return km / std::max(0.01f, mean_km_per_px_);
}

float GeoScaleEngine::map_px_to_km(float map_px) const noexcept {
    if (map_px <= 0.0f) return 0.0f;
    return map_px * std::max(0.01f, mean_km_per_px_);
}

std::int64_t GeoScaleEngine::travel_time_seconds(
    double distance_km,
    double speed_kmh,
    double speed_modifier_pct) noexcept {
    if (distance_km <= 0.0 || speed_kmh <= 0.0 || speed_modifier_pct <= 0.0) {
        return 0;
    }
    const double eff_kmh = speed_kmh * (speed_modifier_pct / 100.0);
    if (eff_kmh <= 1e-6) {
        return 0;
    }
    const double hours = distance_km / eff_kmh;
    return static_cast<std::int64_t>(std::ceil(hours * static_cast<double>(simulation::kSecondsPerHour)));
}

double GeoScaleEngine::effective_capital_distance_km(
    double real_distance_km,
    bool has_railroad_link,
    bool has_harbor_link) noexcept {
    if (real_distance_km <= 0.0) return 0.0;
    double mult = 1.0;
    // En Supremacy 1914 el ferrocarril (250% vel.) y el puerto reducen el tiempo efectivo hasta la capital.
    if (has_railroad_link) {
        mult *= (1.0 / 2.5);
    } else if (has_harbor_link) {
        mult *= 0.65;
    }
    return real_distance_km * mult;
}

std::int32_t GeoScaleEngine::capital_distance_morale_penalty(
    double effective_distance_km,
    double infantry_speed_kmh) noexcept {
    if (effective_distance_km <= 0.0 || infantry_speed_kmh <= 0.0) {
        return 0;
    }
    // Regla documentada en wiki de Supremacy 1914 (expresada en días de marcha de infantería):
    // umbral libre ~0.4 días; +1 punto de penalización por cada 0.1 días adicionales; tope -35.
    const double days_away = effective_distance_km / (infantry_speed_kmh * 24.0);
    if (days_away <= 0.4) {
        return 0;
    }
    const double pen = std::floor((days_away - 0.4) / 0.1);
    const std::int32_t clamped = std::clamp<std::int32_t>(
        static_cast<std::int32_t>(pen), 0, kCapitalDistanceMaxMoralePenalty);
    return -clamped;
}

double GeoScaleEngine::revolt_chance_pct(double morale_pct, double garrison_defense_strength) noexcept {
    if (morale_pct >= kRevoltMoraleThreshold) {
        return 0.0;
    }
    const double raw = (kRevoltMoraleThreshold - std::max(0.0, morale_pct)) * kRevoltChancePerPointPct;
    const double suppressed = raw - std::max(0.0, garrison_defense_strength);
    return std::clamp(suppressed, 0.0, 100.0);
}

UnitMetricSpec GeoScaleEngine::unit_metrics(military::UnitType type) const noexcept {
    const bool is_31p = (profile_ == MapScaleProfile::GreatWar31P);
    UnitMetricSpec m{};
    m.water_speed_kmh = 21.0f;
    m.view_range_km = 150.0f;      // Estimación comunitaria (escala S1914 estándar)
    m.identify_range_km = 75.0f;   // Anillo interior (doble círculo S1914)
    m.speed_source = ReferenceSource::ConfirmedWiki;
    m.range_source = ReferenceSource::ConfirmedWiki;
    m.vision_source = ReferenceSource::CommunityEstimate;

    switch (type) {
        case military::UnitType::Infantry:
            m.land_speed_kmh = 36.0f;
            break;
        case military::UnitType::Cavalry:
            m.land_speed_kmh = 48.0f;
            break;
        case military::UnitType::Artillery:
            m.land_speed_kmh = 25.0f;
            m.attack_range_km = is_31p ? 100.0f : 50.0f;
            break;
        case military::UnitType::ArmoredCar:
            m.land_speed_kmh = 72.0f;
            m.view_range_km = 190.0f; // Mayor alcance visual terrestre (estimación comunitaria)
            m.identify_range_km = 95.0f;
            break;
        case military::UnitType::Tank:
            m.land_speed_kmh = 30.0f;
            break;
        case military::UnitType::Transport:
            m.land_speed_kmh = 0.0f;
            m.water_speed_kmh = 21.0f;
            m.range_source = ReferenceSource::NotApplicable;
            break;
        case military::UnitType::Submarine:
            m.land_speed_kmh = 0.0f;
            m.water_speed_kmh = 30.0f;
            m.stealth_capable = true;
            m.view_range_km = 90.0f;
            m.identify_range_km = 45.0f;
            break;
        case military::UnitType::Cruiser:
            m.land_speed_kmh = 0.0f;
            m.water_speed_kmh = 40.0f;
            m.attack_range_km = 40.0f; // Único valor verificado en wiki S1914 (mapa 10p)
            m.view_range_km = 90.0f;
            m.identify_range_km = 45.0f;
            break;
        case military::UnitType::Battleship:
            m.land_speed_kmh = 0.0f;
            m.water_speed_kmh = 30.0f;
            m.attack_range_km = is_31p ? 200.0f : 75.0f;
            m.view_range_km = 90.0f;
            m.identify_range_km = 45.0f;
            m.vision_source = ReferenceSource::ConfirmedWiki;
            break;
        case military::UnitType::Fighter:
            m.land_speed_kmh = 216.0f;
            m.water_speed_kmh = 21.0f;
            m.air_operational_range_km = 250.0f;
            m.view_range_km = 180.0f;
            m.identify_range_km = 90.0f;
            m.range_source = ReferenceSource::CommunityEstimate;
            break;
        case military::UnitType::Bomber:
            m.land_speed_kmh = 144.0f;
            m.water_speed_kmh = 21.0f;
            m.air_operational_range_km = 350.0f;
            m.view_range_km = 180.0f;
            m.identify_range_km = 90.0f;
            m.range_source = ReferenceSource::CommunityEstimate;
            break;
        case military::UnitType::RailroadGun:
            m.land_speed_kmh = 15.0f;
            m.attack_range_km = 150.0f; // 150 km en mapas 10p/31p (hasta 400 km en 100p)
            break;
        case military::UnitType::ObservationBalloon:
            m.land_speed_kmh = 21.0f;
            m.attack_range_km = 0.0f;
            m.view_range_km = 300.0f; // Confirmado en wiki S1914
            m.identify_range_km = 150.0f;
            m.vision_source = ReferenceSource::ConfirmedWiki;
            break;
        default:
            break;
    }
    return m;
}

} // namespace engine::geo
