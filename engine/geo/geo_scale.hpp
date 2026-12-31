#ifndef ENGINE_GEO_GEO_SCALE_HPP
#define ENGINE_GEO_GEO_SCALE_HPP

#include <cstdint>

#include "engine/geo/geo_projector.hpp"
#include "engine/simulation/world_clock.hpp"

namespace engine::military {
enum class UnitType : std::uint8_t;
} // namespace engine::military

namespace engine::geo {

/// Grado de verificación de cada valor de referencia respecto a Supremacy 1914 (1x).
enum class ReferenceSource : std::uint8_t {
    ConfirmedOfficial = 0, // Manual / ayuda oficial de Bytro / Supremacy 1914
    ConfirmedWiki = 1,     // Wiki oficial de Supremacy 1914 (valores de mapa 10p/31p)
    CommunityEstimate = 2, // Estimación comunitaria documentada (no publicada oficialmente)
    NotApplicable = 3      // Unidad o regla exclusiva de IRON FRONT
};

inline const char* reference_source_es(ReferenceSource src) noexcept {
    switch (src) {
        case ReferenceSource::ConfirmedOfficial: return "Confirmado (oficial)";
        case ReferenceSource::ConfirmedWiki:     return "Confirmado (wiki S1914)";
        case ReferenceSource::CommunityEstimate: return "Estimación comunitaria";
        case ReferenceSource::NotApplicable:     return "Exclusivo IRON FRONT";
        default:                                 return "Sin verificar";
    }
}

/// Perfil de escala de mapa de referencia en Supremacy 1914.
/// Los alcances de artillería y acorazado varían según el tamaño de plantilla de mapa.
enum class MapScaleProfile : std::uint8_t {
    Europe10P = 0,   // Mapa Europa 10 jugadores (artillería 50 km, acorazado 75 km, crucero 40 km)
    GreatWar31P = 1  // Mapa Gran Guerra 31 jugadores (artillería 100 km, acorazado 200 km)
};

/// Frecuencias temporales canónicas de Supremacy 1914 (estándar 1x).
struct TemporalLayerSpec {
    std::int64_t resource_flow_seconds = simulation::kSecondsPerHour;   // Producción y consumo: por hora
    std::int64_t combat_round_seconds = simulation::kSecondsPerHour;    // Combate: rondas horarias
    std::int64_t air_ops_tick_seconds = simulation::kSecondsPerHour;    // Operaciones aéreas: tick horario
    std::int64_t morale_cycle_seconds = simulation::kSecondsPerDay;     // Moral y estabilidad/revuelta: diario
    std::int64_t trade_cycle_seconds = simulation::kSecondsPerDay;      // Comercio recurrente: diario
    std::int64_t economy_balance_seconds = simulation::kSecondsPerDay;  // Balance fiscal/deuda: diario
};

/// Métricas reales (km y km/h) de referencia para una unidad en Supremacy 1914 (1x).
struct UnitMetricSpec {
    float land_speed_kmh = 0.0f;           // 0 si no opera en tierra (o velocidad embarcada/aérea según dominio)
    float water_speed_kmh = 21.0f;         // Transporte marítimo estándar S1914 = 21 km/h
    float attack_range_km = 0.0f;          // Alcance de bombardeo / fuego a distancia (0 = cuerpo a cuerpo)
    float view_range_km = 90.0f;           // Radio exterior de detección (niebla de guerra)
    float identify_range_km = 45.0f;       // Radio interior de identificación (doble círculo S1914)
    float air_operational_range_km = 0.0f; // Radio operativo desde aeródromo (solo aviación)
    bool stealth_capable = false;          // Submarinos permanecen ocultos salvo detección cercana/ASW
    ReferenceSource speed_source = ReferenceSource::ConfirmedWiki;
    ReferenceSource range_source = ReferenceSource::ConfirmedWiki;
    ReferenceSource vision_source = ReferenceSource::CommunityEstimate;
};

/// Coordenadas métricas proyectadas respecto al origen de la proyección (en metros reales).
struct MetricPoint {
    double east_m = 0.0;
    double north_m = 0.0;
};

/// Motor geográfico unificado (fuente única de verdad para coordenadas, distancias y escalas).
/// Separa estrictamente:
///   1) Coordenadas geográficas reales (lon/lat WGS84 y metros/km).
///   2) Coordenadas de referencia del mapa (independientes de resolución visual y zoom).
///   3) Coordenadas de pantalla (transformadas externamente por cámara/zoom).
class GeoScaleEngine {
public:
    static constexpr double kEarthRadiusKm = 6371.0088;
    static constexpr double kMetersPerKm = 1000.0;
    static constexpr double kKmPerDegLat = 111.19492664455873;
    static constexpr float kDefaultReferenceKmPerPx = 11.0f;

    // Constantes verificadas de moral y revuelta (Supremacy 1914)
    static constexpr std::int32_t kCapitalDistanceMaxMoralePenalty = 35; // Tope oficial -35 moral
    static constexpr double kRevoltMoraleThreshold = 33.33;              // Umbral de riesgo < 33.33%
    static constexpr double kRevoltChancePerPointPct = 3.0;              // +3% riesgo por punto bajo umbral

    GeoScaleEngine() noexcept = default;

    /// Vincula una proyección real de Europa (GeoProjection). Las distancias entre dos puntos
    /// del mapa se desproyectan a WGS84 (lon/lat) y se calculan mediante Haversine real (km/m).
    void bind_projection(const GeoProjection& proj, MapScaleProfile profile = MapScaleProfile::Europe10P) noexcept;

    /// Modo de respaldo para mundos procedurales sin límites lon/lat reales.
    void bind_reference_scale(float km_per_map_px, MapScaleProfile profile = MapScaleProfile::Europe10P) noexcept;

    void set_profile(MapScaleProfile profile) noexcept { profile_ = profile; }
    MapScaleProfile profile() const noexcept { return profile_; }

    bool is_bound_to_projection() const noexcept { return has_projection_; }
    const GeoProjection& projection() const noexcept { return proj_; }

    // --- Conversión entre coordenadas reales (lon/lat), métricas (m/km) y mapa de referencia ---
    static double haversine_distance_km(double lon1_deg, double lat1_deg, double lon2_deg, double lat2_deg) noexcept;
    static double haversine_distance_m(double lon1_deg, double lat1_deg, double lon2_deg, double lat2_deg) noexcept;

    MetricPoint lonlat_to_meters(double lon_deg, double lat_deg) const noexcept;
    void meters_to_lonlat(const MetricPoint& pt, double& out_lon_deg, double& out_lat_deg) const noexcept;

    /// Distancia real en km entre dos coordenadas de referencia del mapa (independiente del zoom/pantalla).
    double distance_km_map(float mx0, float my0, float mx1, float my1) const noexcept;
    double distance_m_map(float mx0, float my0, float mx1, float my1) const noexcept;

    /// Escala local derivada en km por píxel del mapa de referencia.
    float km_per_map_px_x() const noexcept { return km_per_px_x_; }
    float km_per_map_px_y() const noexcept { return km_per_px_y_; }
    float mean_km_per_map_px() const noexcept { return mean_km_per_px_; }

    float km_to_map_px(float km) const noexcept;
    float map_px_to_km(float map_px) const noexcept;

    /// Tiempo de viaje en segundos reales para una distancia en km y velocidad en km/h.
    static std::int64_t travel_time_seconds(
        double distance_km,
        double speed_kmh,
        double speed_modifier_pct = 100.0) noexcept;

    /// Ajusta la distancia efectiva hacia la capital considerando ferrocarril/puerto.
    static double effective_capital_distance_km(
        double real_distance_km,
        bool has_railroad_link,
        bool has_harbor_link) noexcept;

    /// Penalización de moral por distancia a la capital (tope verificado S1914: -35).
    /// Devuelve un entero en [-35, 0].
    static std::int32_t capital_distance_morale_penalty(
        double effective_distance_km,
        double infantry_speed_kmh = 36.0) noexcept;

    /// Probabilidad de revuelta (%) en [0, 100] según la regla verificada de Supremacy 1914:
    /// bajo 33.33% de moral, cada punto suma 3% de riesgo; la defensa terrestre de la guarnición suprime el riesgo.
    static double revolt_chance_pct(double morale_pct, double garrison_defense_strength) noexcept;

    /// Especificación canónica en km y km/h para cada tipo de unidad según el perfil de mapa activo.
    UnitMetricSpec unit_metrics(military::UnitType type) const noexcept;

    static constexpr TemporalLayerSpec temporal_layers() noexcept { return TemporalLayerSpec{}; }

private:
    GeoProjection proj_ = {};
    bool has_projection_ = false;
    MapScaleProfile profile_ = MapScaleProfile::Europe10P;
    float km_per_px_x_ = kDefaultReferenceKmPerPx;
    float km_per_px_y_ = kDefaultReferenceKmPerPx;
    float mean_km_per_px_ = kDefaultReferenceKmPerPx;
    double origin_lon_deg_ = 0.0;
    double origin_lat_deg_ = 0.0;
    double cos_origin_lat_ = 0.65;
};

} // namespace engine::geo

#endif // ENGINE_GEO_GEO_SCALE_HPP
