#ifndef ENGINE_GEO_GEO_TYPES_HPP
#define ENGINE_GEO_GEO_TYPES_HPP

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace engine::geo {

constexpr std::uint32_t kInvalidGeoId = 0xFFFFFFFFU;
constexpr std::uint16_t kInvalidSourceIdx = 0xFFFFU;

/// Modos independientes de generación/carga del mapa mundial.
enum class WorldGenerationMode : std::uint8_t {
    Procedural = 0, // Generador procedural de mundos ficticios
    RealWorld = 1   // Cartografía y estadísticas reales cargadas sin conexión
};

/// Nivel de detalle territorial seleccionable para mapas reales.
enum class AdminDetailLevel : std::uint8_t {
    Country = 0,      // País completo
    Admin1 = 1,       // Estados federados (16 Länder o RFA/RDA)
    Admin2 = 2,       // Distritos administrativos reales (401 Kreise)
    SubdividedApprox = 3 // Subdivisión adicional derivada explícitamente marcada
};

/// Calidad y fiabilidad documentada de un dato estadístico o geográfico.
enum class DataQuality : std::uint8_t {
    High = 0,       // Dato oficial directo (BKG / Destatis / Eurostat / BGR / Censo 1910)
    Medium = 1,     // Armonizado entre referencias cercanas
    Indicative = 2, // Aproximación derivada o indicativa
    Unknown = 3     // Dato no disponible en fuentes verificables
};

/// Clasificación obligatoria de calidad para fronteras y divisiones administrativas.
enum class BoundaryQuality : std::uint8_t {
    VerifiedHistorical = 0,      // Histórica verificada
    ReconstructedHistorical = 1, // Histórica reconstruida
    AdaptedAuxiliary = 2,        // Auxiliar adaptada
    ApproximateAuxiliary = 3,    // Auxiliar aproximada
    PendingVerification = 4      // Pendiente de verificar
};

/// Situación política de una entidad territorial histórica.
enum class PoliticalStatus : std::uint8_t {
    SovereignState = 0,      // Estado soberano
    Empire = 1,              // Imperio
    Colony = 2,              // Colonia
    Protectorate = 3,        // Protectorado
    OccupiedTerritory = 4,   // Territorio ocupado / administrado
    AutonomousVassal = 5,    // Territorio autónomo / vasallo
    IndependentMonarchy = 6  // Reino / Monarquía
};

/// Índices fijos de estadísticas regionales en GeoRegion::stats.
enum class RegionalStatIndex : std::uint8_t {
    AreaKm2 = 0,
    Population = 1,
    PopDensityKm2 = 2,
    GdpMioEur = 3,
    IndustryGvaMioEur = 4,
    AgriGvaMioEur = 5,
    ForestKm2 = 6,
    CroplandKm2 = 7,
    UrbanKm2 = 8,
    Count = 9
};

constexpr std::size_t kRegionalStatCount = static_cast<std::size_t>(RegionalStatIndex::Count);

/// Categorías de recursos naturales del catálogo real.
enum class NaturalResourceCategory : std::uint8_t {
    Coal = 0,
    Iron = 1,
    Oil = 2,
    NaturalGas = 3,
    Copper = 4,
    PotashSalt = 5,
    Forestry = 6,
    Agriculture = 7,
    Fishery = 8,
    Count = 9
};

/// Naturaleza jurídica/técnica del dato de recurso natural.
/// Distingue estrictamente yacimientos conocidos de producción activa.
enum class ResourceDataNature : std::uint8_t {
    KnownDeposit = 0,      // Yacimiento conocido documentado
    EstimatedReserve = 1,  // Reserva estimada
    AnnualProduction = 2,  // Producción anual verificada
    ActiveMine = 3,        // Mina o explotación activa
    InactiveHistorical = 4,// Histórico o cerrado sin producción actual
    SectorAvailability = 5 // Disponibilidad agrícola, forestal o pesquera
};

inline const char* detail_level_name_es(AdminDetailLevel level) noexcept {
    switch (level) {
        case AdminDetailLevel::Country:          return "País completo";
        case AdminDetailLevel::Admin1:           return "Estados federados";
        case AdminDetailLevel::Admin2:           return "Distritos (Kreise)";
        case AdminDetailLevel::SubdividedApprox: return "Subdivisión aproximada";
        default:                                 return "Desconocido";
    }
}

inline const char* data_quality_name_es(DataQuality q) noexcept {
    switch (q) {
        case DataQuality::High:       return "Oficial / Alta";
        case DataQuality::Medium:     return "Armonizada / Media";
        case DataQuality::Indicative: return "Aproximación indicativa";
        case DataQuality::Unknown:    return "Desconocido";
        default:                      return "Desconocido";
    }
}

inline const char* boundary_quality_name_es(BoundaryQuality q) noexcept {
    switch (q) {
        case BoundaryQuality::VerifiedHistorical:      return "Histórica verificada";
        case BoundaryQuality::ReconstructedHistorical: return "Histórica reconstruida";
        case BoundaryQuality::AdaptedAuxiliary:        return "Auxiliar adaptada";
        case BoundaryQuality::ApproximateAuxiliary:    return "Auxiliar aproximada";
        case BoundaryQuality::PendingVerification:     return "Pendiente de verificar";
        default:                                       return "Pendiente de verificar";
    }
}

inline const char* political_status_name_es(PoliticalStatus st) noexcept {
    switch (st) {
        case PoliticalStatus::SovereignState:      return "Estado soberano";
        case PoliticalStatus::Empire:              return "Imperio";
        case PoliticalStatus::Colony:              return "Colonia";
        case PoliticalStatus::Protectorate:        return "Protectorado";
        case PoliticalStatus::OccupiedTerritory:   return "Territorio ocupado / administrado";
        case PoliticalStatus::AutonomousVassal:    return "Territorio autónomo / vasallo";
        case PoliticalStatus::IndependentMonarchy: return "Reino / Monarquía";
        default:                                   return "Estado soberano";
    }
}

inline const char* resource_category_name_es(NaturalResourceCategory cat) noexcept {
    switch (cat) {
        case NaturalResourceCategory::Coal:        return "Carbón (lignito/hulla)";
        case NaturalResourceCategory::Iron:        return "Hierro";
        case NaturalResourceCategory::Oil:         return "Petróleo";
        case NaturalResourceCategory::NaturalGas:  return "Gas natural";
        case NaturalResourceCategory::Copper:      return "Cobre";
        case NaturalResourceCategory::PotashSalt:  return "Potasa / Sal";
        case NaturalResourceCategory::Forestry:    return "Silvicultura / Madera";
        case NaturalResourceCategory::Agriculture: return "Agricultura";
        case NaturalResourceCategory::Fishery:     return "Pesca";
        default:                                   return "Otro";
    }
}

inline const char* resource_nature_name_es(ResourceDataNature nat) noexcept {
    switch (nat) {
        case ResourceDataNature::KnownDeposit:       return "Yacimiento conocido";
        case ResourceDataNature::EstimatedReserve:   return "Reserva estimada";
        case ResourceDataNature::AnnualProduction:   return "Producción anual";
        case ResourceDataNature::ActiveMine:         return "Explotación activa";
        case ResourceDataNature::InactiveHistorical: return "Histórico / Inactivo";
        case ResourceDataNature::SectorAvailability: return "Disponibilidad sectorial";
        default:                                     return "Desconocido";
    }
}

/// Coordenada geográfica cuantizada a 1e-5 grados (~1,1 m) para compactación en memoria.
struct GeoCoordMicro {
    std::int32_t lon_1e5 = 0;
    std::int32_t lat_1e5 = 0;

    float lon_deg() const noexcept { return static_cast<float>(lon_1e5) * 1.0e-5f; }
    float lat_deg() const noexcept { return static_cast<float>(lat_1e5) * 1.0e-5f; }
};

struct GeoRing {
    bool is_hole = false;
    std::vector<GeoCoordMicro> points;
};

struct GeoPolygon {
    std::vector<GeoRing> rings;
};

struct PolySet {
    std::vector<GeoPolygon> polygons;
};

struct StatField {
    bool known = false;
    double value = 0.0;
    std::string unit;
    std::string ref_year;
    std::uint16_t source_idx = 0;
    DataQuality quality = DataQuality::Unknown;
};

struct DataSourceRecord {
    std::string id;
    std::string name;
    std::string institution;
    std::string url;
    std::string publication_date;
    std::string access_date;
    std::string coverage;
    std::string detail_level;
    std::string license;
    std::string limitations;
    // Campos extendidos de trazabilidad (paquetes IFGEO002)
    std::string reconstruction_method;
    std::string modern_data_used;
    std::string confidence_grade;
};

struct CountryCatalogEntry {
    std::string iso3;
    std::string name_es;
    std::string native_name;
    bool available = false;
    std::string availability_note_es;
};

struct GeoRegion {
    std::uint32_t id = kInvalidGeoId;
    std::string official_code;
    std::string name;
    std::string admin_type;
    std::uint32_t parent_id = kInvalidGeoId;
    AdminDetailLevel detail_level = AdminDetailLevel::Admin1;
    bool is_approximation = false;
    bool is_coastal = false;
    std::string approx_method_es;
    // Metadatos históricos y de calidad (paquetes IFGEO002)
    BoundaryQuality quality_category = BoundaryQuality::PendingVerification;
    PoliticalStatus political_status = PoliticalStatus::SovereignState;
    bool is_auxiliary = false;
    std::uint16_t source_idx = 0;
    std::string suzerain_name;
    std::string provenance_note_es;
    float centroid_lon = 0.0f;
    float centroid_lat = 0.0f;
    float min_lon = 0.0f;
    float min_lat = 0.0f;
    float max_lon = 0.0f;
    float max_lat = 0.0f;
    std::array<StatField, kRegionalStatCount> stats = {};
    std::vector<std::uint32_t> neighbors;
    PolySet original_geom;
    PolySet simplified_geom;

    const StatField& stat(RegionalStatIndex idx) const noexcept {
        return stats[static_cast<std::size_t>(idx)];
    }
};

struct GeoCity {
    std::string name;
    std::string admin1_name;
    float lon = 0.0f;
    float lat = 0.0f;
    bool is_national_capital = false;
    bool is_regional_capital = false;
    std::uint32_t region_id_l1 = kInvalidGeoId;
    std::uint32_t region_id_l2 = kInvalidGeoId;
    StatField population;
};

struct GeoRiver {
    std::string name;
    std::uint8_t importance = 1;
    std::uint16_t source_idx = 0;
    std::vector<std::vector<GeoCoordMicro>> lines;
};

struct GeoResourceFeature {
    std::uint32_t id = 0;
    std::string name;
    NaturalResourceCategory category = NaturalResourceCategory::Coal;
    ResourceDataNature nature = ResourceDataNature::KnownDeposit;
    float lon = 0.0f;
    float lat = 0.0f;
    std::uint32_t region_id_l1 = kInvalidGeoId;
    std::uint32_t region_id_l2 = kInvalidGeoId;
    bool has_numeric_value = false;
    double numeric_value = 0.0;
    std::string unit;
    std::string qualitative_grade;
    std::string ref_year;
    DataQuality reliability = DataQuality::High;
    std::uint16_t source_idx = 0;
    std::string notes_es;
};

struct ContextPolygon {
    std::string iso3;
    std::string name_es;
    PolySet simplified_geom;
};

struct RealScenarioPeriod {
    std::int32_t year = 2026;
    std::int32_t start_year = 0;   // Si > 0, fecha inicial real de la simulación (ej. 1908 para escenario 1914)
    std::uint8_t start_month = 1;
    std::uint8_t start_day = 1;
    bool is_multi_country = false; // true para mapas multinacionales (Nivel 0 = País, Nivel 1 = Admin1)
    std::string code;
    std::string title_es;
    std::string validity_date;
    std::string historical_note_es;
    std::uint8_t available_levels_mask = 0;
    AdminDetailLevel default_level = AdminDetailLevel::Admin1;
    float min_lon = 0.0f;
    float min_lat = 0.0f;
    float max_lon = 0.0f;
    float max_lat = 0.0f;
    std::vector<GeoRegion> regions;
    std::vector<GeoCity> cities;
    std::vector<GeoRiver> rivers;
    std::vector<GeoResourceFeature> resources;
    std::vector<ContextPolygon> context_countries;

    std::int32_t effective_start_year() const noexcept {
        return (start_year > 0) ? start_year : year;
    }

    bool supports_level(AdminDetailLevel lvl) const noexcept {
        return (available_levels_mask & (1U << static_cast<unsigned>(lvl))) != 0U;
    }
};

struct RealCountryPack {
    std::uint32_t version = 0;
    std::uint32_t payload_crc32 = 0;
    std::uint64_t load_time_us = 0;
    std::size_t file_size_bytes = 0;
    bool is_multi_country = false;
    CountryCatalogEntry country;
    std::vector<DataSourceRecord> sources;
    std::vector<RealScenarioPeriod> periods;

    const RealScenarioPeriod* find_period(std::int32_t year) const noexcept {
        for (const auto& p : periods) {
            if (p.year == year) {
                return &p;
            }
        }
        return nullptr;
    }
};

/// Opciones de visualización de capas para el modo mundo real.
struct RealMapLayerOptions {
    bool show_country_borders = true;
    bool show_regional_borders = true;
    bool show_neighbor_context = true;
    bool show_cities = true;
    bool show_rivers = true;
    bool show_resources = true;
    bool use_original_geometry = false; // Permite inspeccionar geometría simplificada vs original
    bool lod4_clean_political = false;  // Vista LOD4 limpia: solo países, fronteras nacionales y costas
};

/// Reglas configurables de conversión entre datos reales y escala de economía de juego.
/// Mantiene completamente separados los valores reales históricos/estadísticos de las
/// unidades internas del EconomySystem.
struct RealToGameEconomyScale {
    std::int64_t pop_per_food_consumption = 1200000; // Habitantes por cada unidad de consumo de alimento
    std::int64_t gdp_mio_per_tax_unit = 9000;        // Millones EUR por unidad base de ingreso fiscal
    std::int64_t gva_mio_per_iron_coal = 4500;       // Millones EUR industriales por unidad de carbón/hierro
    std::int64_t forest_km2_per_wood_unit = 600;     // km² forestales por unidad de madera
    std::int64_t crop_km2_per_food_unit = 900;       // km² agrícolas por unidad de alimentos
    std::int32_t active_deposit_bonus_pct = 35;      // Bono entero (%) si la región posee yacimiento activo
    std::int32_t global_output_scale_pct = 100;      // Multiplicador global configurable (25..300%)
};

} // namespace engine::geo

#endif // ENGINE_GEO_GEO_TYPES_HPP
