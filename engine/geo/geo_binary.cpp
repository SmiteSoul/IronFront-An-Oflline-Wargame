#include "engine/geo/geo_binary.hpp"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <new>

namespace engine::geo {

namespace {

constexpr char kMagicV1[8] = {'I', 'F', 'G', 'E', 'O', '0', '0', '1'};
constexpr char kMagicV2[8] = {'I', 'F', 'G', 'E', 'O', '0', '0', '2'};
constexpr std::uint32_t kFormatVersionV1 = 1U;
constexpr std::uint32_t kFormatVersionV2 = 2U;
constexpr std::size_t kHeaderSize = 36U;

class BinaryCursor {
public:
    BinaryCursor(const std::uint8_t* data, std::size_t size) noexcept
        : data_(data), size_(size), pos_(0) {}

    std::size_t remaining() const noexcept {
        return (pos_ <= size_) ? (size_ - pos_) : 0U;
    }

    bool read_u8(std::uint8_t& out) noexcept {
        if (remaining() < 1U) return false;
        out = data_[pos_++];
        return true;
    }

    bool read_u16(std::uint16_t& out) noexcept {
        if (remaining() < 2U) return false;
        out = static_cast<std::uint16_t>(
            static_cast<std::uint16_t>(data_[pos_]) |
            static_cast<std::uint16_t>(static_cast<std::uint16_t>(data_[pos_ + 1U]) << 8U));
        pos_ += 2U;
        return true;
    }

    bool read_u32(std::uint32_t& out) noexcept {
        if (remaining() < 4U) return false;
        out = static_cast<std::uint32_t>(data_[pos_]) |
              (static_cast<std::uint32_t>(data_[pos_ + 1U]) << 8U) |
              (static_cast<std::uint32_t>(data_[pos_ + 2U]) << 16U) |
              (static_cast<std::uint32_t>(data_[pos_ + 3U]) << 24U);
        pos_ += 4U;
        return true;
    }

    bool read_i32(std::int32_t& out) noexcept {
        std::uint32_t raw = 0;
        if (!read_u32(raw)) return false;
        std::memcpy(&out, &raw, sizeof(out));
        return true;
    }

    bool read_f32(float& out) noexcept {
        std::uint32_t raw = 0;
        if (!read_u32(raw)) return false;
        std::memcpy(&out, &raw, sizeof(out));
        return true;
    }

    bool read_f64(double& out) noexcept {
        if (remaining() < 8U) return false;
        std::uint64_t raw = 0;
        for (std::size_t i = 0; i < 8U; ++i) {
            raw |= (static_cast<std::uint64_t>(data_[pos_ + i]) << (i * 8U));
        }
        pos_ += 8U;
        std::memcpy(&out, &raw, sizeof(out));
        return true;
    }

    bool read_str(std::string& out) noexcept {
        std::uint16_t len = 0;
        if (!read_u16(len)) return false;
        if (remaining() < len) return false;
        out.assign(reinterpret_cast<const char*>(data_ + pos_), static_cast<std::size_t>(len));
        pos_ += len;
        return true;
    }

private:
    const std::uint8_t* data_ = nullptr;
    std::size_t size_ = 0;
    std::size_t pos_ = 0;
};

bool read_stat_field(BinaryCursor& cur, StatField& out) noexcept {
    std::uint8_t known_u8 = 0;
    std::uint8_t qual_u8 = 3;
    if (!cur.read_u8(known_u8) ||
        !cur.read_f64(out.value) ||
        !cur.read_str(out.unit) ||
        !cur.read_str(out.ref_year) ||
        !cur.read_u16(out.source_idx) ||
        !cur.read_u8(qual_u8)) {
        return false;
    }
    out.known = (known_u8 != 0U);
    out.quality = (qual_u8 <= static_cast<std::uint8_t>(DataQuality::Unknown))
        ? static_cast<DataQuality>(qual_u8)
        : DataQuality::Unknown;
    return true;
}

bool read_polyset(BinaryCursor& cur, PolySet& out) noexcept {
    std::uint16_t poly_count = 0;
    if (!cur.read_u16(poly_count)) return false;
    if (poly_count > 4096U) return false;
    out.polygons.resize(poly_count);
    for (std::uint16_t pi = 0; pi < poly_count; ++pi) {
        std::uint16_t ring_count = 0;
        if (!cur.read_u16(ring_count) || ring_count > 4096U) return false;
        out.polygons[pi].rings.resize(ring_count);
        for (std::uint16_t ri = 0; ri < ring_count; ++ri) {
            std::uint8_t hole_u8 = 0;
            std::uint32_t pt_count = 0;
            if (!cur.read_u8(hole_u8) || !cur.read_u32(pt_count)) return false;
            if (pt_count > 500000U || cur.remaining() < static_cast<std::size_t>(pt_count) * 8U) {
                return false;
            }
            GeoRing& ring = out.polygons[pi].rings[ri];
            ring.is_hole = (hole_u8 != 0U);
            ring.points.resize(pt_count);
            for (std::uint32_t k = 0; k < pt_count; ++k) {
                if (!cur.read_i32(ring.points[k].lon_1e5) ||
                    !cur.read_i32(ring.points[k].lat_1e5)) {
                    return false;
                }
            }
        }
    }
    return true;
}

} // namespace

std::uint32_t compute_crc32(const std::uint8_t* data, std::size_t size) noexcept {
    if (data == nullptr || size == 0U) {
        return 0U;
    }
    std::uint32_t crc = 0xFFFFFFFFU;
    for (std::size_t i = 0; i < size; ++i) {
        crc ^= static_cast<std::uint32_t>(data[i]);
        for (int b = 0; b < 8; ++b) {
            const std::uint32_t mask = (crc & 1U) ? 0xEDB88320U : 0U;
            crc = (crc >> 1U) ^ mask;
        }
    }
    return ~crc;
}

core::Error load_geopack_from_memory(
    const std::uint8_t* bytes,
    std::size_t size,
    RealCountryPack& out_pack) noexcept {
    if (bytes == nullptr || size < kHeaderSize) {
        return core::Error::make(core::ErrorCode::ParseError, "Archivo geográfico demasiado pequeño o nulo");
    }

    const auto t0 = std::chrono::steady_clock::now();
    const bool is_v1 = (std::memcmp(bytes, kMagicV1, sizeof(kMagicV1)) == 0);
    const bool is_v2 = (std::memcmp(bytes, kMagicV2, sizeof(kMagicV2)) == 0);
    if (!is_v1 && !is_v2) {
        return core::Error::make(core::ErrorCode::ParseError, "Firma binaria IFGEO001/IFGEO002 inválida");
    }

    BinaryCursor hdr(bytes + sizeof(kMagicV1), kHeaderSize - sizeof(kMagicV1));
    std::uint32_t version = 0, flags = 0, source_count = 0, period_count = 0;
    std::uint32_t catalog_count = 0, expected_crc = 0, reserved = 0;
    if (!hdr.read_u32(version) || !hdr.read_u32(flags) ||
        !hdr.read_u32(source_count) || !hdr.read_u32(period_count) ||
        !hdr.read_u32(catalog_count) || !hdr.read_u32(expected_crc) ||
        !hdr.read_u32(reserved)) {
        return core::Error::make(core::ErrorCode::ParseError, "Cabecera binaria truncada");
    }
    (void)reserved;

    const bool version_ok = (is_v1 && version == kFormatVersionV1) || (is_v2 && version == kFormatVersionV2);
    if (!version_ok || source_count > 1024U || period_count == 0U || period_count > 64U || catalog_count == 0U) {
        return core::Error::make(core::ErrorCode::ParseError, "Versión o contadores fuera de rango en paquete geográfico");
    }

    const std::uint32_t actual_crc = compute_crc32(bytes + kHeaderSize, size - kHeaderSize);
    if (actual_crc != expected_crc) {
        return core::Error::make(core::ErrorCode::ParseError, "Suma de verificación CRC32 incorrecta en paquete geográfico");
    }

    try {
        RealCountryPack pack;
        pack.version = version;
        pack.payload_crc32 = expected_crc;
        pack.file_size_bytes = size;
        pack.is_multi_country = (is_v2 && (flags & 1U) != 0U);

        BinaryCursor cur(bytes + kHeaderSize, size - kHeaderSize);

        // Catálogo de países (tomamos el primero; válido para extensión futura multipaís)
        for (std::uint32_t ci = 0; ci < catalog_count; ++ci) {
            CountryCatalogEntry entry;
            std::uint8_t avail_u8 = 0;
            if (!cur.read_str(entry.iso3) || !cur.read_str(entry.name_es) ||
                !cur.read_str(entry.native_name) || !cur.read_u8(avail_u8) ||
                !cur.read_str(entry.availability_note_es)) {
                return core::Error::make(core::ErrorCode::ParseError, "Error al leer catálogo de países");
            }
            entry.available = (avail_u8 != 0U);
            if (ci == 0U) {
                pack.country = std::move(entry);
            }
        }

        // Fuentes verificables
        pack.sources.resize(source_count);
        for (std::uint32_t si = 0; si < source_count; ++si) {
            DataSourceRecord& s = pack.sources[si];
            if (!cur.read_str(s.id) || !cur.read_str(s.name) ||
                !cur.read_str(s.institution) || !cur.read_str(s.url) ||
                !cur.read_str(s.publication_date) || !cur.read_str(s.access_date) ||
                !cur.read_str(s.coverage) || !cur.read_str(s.detail_level) ||
                !cur.read_str(s.license) || !cur.read_str(s.limitations)) {
                return core::Error::make(core::ErrorCode::ParseError, "Error al leer registro de fuentes");
            }
            if (is_v2) {
                if (!cur.read_str(s.reconstruction_method) ||
                    !cur.read_str(s.modern_data_used) ||
                    !cur.read_str(s.confidence_grade)) {
                    return core::Error::make(core::ErrorCode::ParseError, "Error al leer metadatos extendidos de fuente");
                }
            }
        }

        // Épocas históricas / actual
        pack.periods.resize(period_count);
        for (std::uint32_t pi = 0; pi < period_count; ++pi) {
            RealScenarioPeriod& p = pack.periods[pi];
            std::uint8_t def_lvl_u8 = 0;
            if (!cur.read_i32(p.year) || !cur.read_str(p.code) ||
                !cur.read_str(p.title_es) || !cur.read_str(p.validity_date) ||
                !cur.read_str(p.historical_note_es) ||
                !cur.read_u8(p.available_levels_mask) || !cur.read_u8(def_lvl_u8) ||
                !cur.read_f32(p.min_lon) || !cur.read_f32(p.min_lat) ||
                !cur.read_f32(p.max_lon) || !cur.read_f32(p.max_lat)) {
                return core::Error::make(core::ErrorCode::ParseError, "Error al leer cabecera de época");
            }
            if (is_v2) {
                std::uint8_t mc_u8 = 0;
                if (!cur.read_i32(p.start_year) || !cur.read_u8(p.start_month) ||
                    !cur.read_u8(p.start_day) || !cur.read_u8(mc_u8)) {
                    return core::Error::make(core::ErrorCode::ParseError, "Error al leer fecha inicial de época v2");
                }
                p.is_multi_country = (mc_u8 != 0U);
            } else {
                p.start_year = p.year;
                p.start_month = 1;
                p.start_day = 1;
                p.is_multi_country = false;
            }
            p.default_level = (def_lvl_u8 <= static_cast<std::uint8_t>(AdminDetailLevel::SubdividedApprox))
                ? static_cast<AdminDetailLevel>(def_lvl_u8)
                : AdminDetailLevel::Country;

            // Regiones
            std::uint32_t region_count = 0;
            if (!cur.read_u32(region_count) || region_count > 10000U) {
                return core::Error::make(core::ErrorCode::ParseError, "Conteo de regiones inválido");
            }
            p.regions.resize(region_count);
            for (std::uint32_t ri = 0; ri < region_count; ++ri) {
                GeoRegion& reg = p.regions[ri];
                std::uint8_t lvl_u8 = 0, approx_u8 = 0, coast_u8 = 0;
                if (!cur.read_u32(reg.id) || !cur.read_str(reg.official_code) ||
                    !cur.read_str(reg.name) || !cur.read_str(reg.admin_type) ||
                    !cur.read_u32(reg.parent_id) || !cur.read_u8(lvl_u8) ||
                    !cur.read_u8(approx_u8) || !cur.read_u8(coast_u8) ||
                    !cur.read_str(reg.approx_method_es) ||
                    !cur.read_f32(reg.centroid_lon) || !cur.read_f32(reg.centroid_lat) ||
                    !cur.read_f32(reg.min_lon) || !cur.read_f32(reg.min_lat) ||
                    !cur.read_f32(reg.max_lon) || !cur.read_f32(reg.max_lat)) {
                    return core::Error::make(core::ErrorCode::ParseError, "Error al leer región");
                }
                reg.detail_level = (lvl_u8 <= static_cast<std::uint8_t>(AdminDetailLevel::SubdividedApprox))
                    ? static_cast<AdminDetailLevel>(lvl_u8)
                    : AdminDetailLevel::Country;
                reg.is_approximation = (approx_u8 != 0U);
                reg.is_coastal = (coast_u8 != 0U);
                if (is_v2) {
                    std::uint8_t q_u8 = 4, ps_u8 = 0, aux_u8 = 0;
                    if (!cur.read_u8(q_u8) || !cur.read_u8(ps_u8) ||
                        !cur.read_u8(aux_u8) || !cur.read_u16(reg.source_idx) ||
                        !cur.read_str(reg.suzerain_name) || !cur.read_str(reg.provenance_note_es)) {
                        return core::Error::make(core::ErrorCode::ParseError, "Error al leer metadatos de calidad regional v2");
                    }
                    reg.quality_category = (q_u8 <= static_cast<std::uint8_t>(BoundaryQuality::PendingVerification))
                        ? static_cast<BoundaryQuality>(q_u8)
                        : BoundaryQuality::PendingVerification;
                    reg.political_status = (ps_u8 <= static_cast<std::uint8_t>(PoliticalStatus::IndependentMonarchy))
                        ? static_cast<PoliticalStatus>(ps_u8)
                        : PoliticalStatus::SovereignState;
                    reg.is_auxiliary = (aux_u8 != 0U);
                } else {
                    reg.quality_category = reg.is_approximation
                        ? BoundaryQuality::ApproximateAuxiliary
                        : BoundaryQuality::VerifiedHistorical;
                }

                for (std::size_t si = 0; si < kRegionalStatCount; ++si) {
                    if (!read_stat_field(cur, reg.stats[si])) {
                        return core::Error::make(core::ErrorCode::ParseError, "Error al leer estadística regional");
                    }
                }

                std::uint16_t ncount = 0;
                if (!cur.read_u16(ncount) || ncount > 1024U) {
                    return core::Error::make(core::ErrorCode::ParseError, "Error al leer vecinos regionales");
                }
                reg.neighbors.resize(ncount);
                for (std::uint16_t ni = 0; ni < ncount; ++ni) {
                    if (!cur.read_u32(reg.neighbors[ni])) {
                        return core::Error::make(core::ErrorCode::ParseError, "Vecino truncado");
                    }
                }

                if (!read_polyset(cur, reg.original_geom) || !read_polyset(cur, reg.simplified_geom)) {
                    return core::Error::make(core::ErrorCode::ParseError, "Error al leer geometría regional");
                }
            }

            // Ciudades
            std::uint32_t city_count = 0;
            if (!cur.read_u32(city_count) || city_count > 10000U) {
                return core::Error::make(core::ErrorCode::ParseError, "Conteo de ciudades inválido");
            }
            p.cities.resize(city_count);
            for (std::uint32_t ci = 0; ci < city_count; ++ci) {
                GeoCity& c = p.cities[ci];
                std::uint8_t ncap = 0, rcap = 0;
                if (!cur.read_str(c.name) || !cur.read_str(c.admin1_name) ||
                    !cur.read_f32(c.lon) || !cur.read_f32(c.lat) ||
                    !cur.read_u8(ncap) || !cur.read_u8(rcap) ||
                    !cur.read_u32(c.region_id_l1) || !cur.read_u32(c.region_id_l2) ||
                    !read_stat_field(cur, c.population)) {
                    return core::Error::make(core::ErrorCode::ParseError, "Error al leer ciudad");
                }
                c.is_national_capital = (ncap != 0U);
                c.is_regional_capital = (rcap != 0U);
            }

            // Ríos
            std::uint32_t river_count = 0;
            if (!cur.read_u32(river_count) || river_count > 4096U) {
                return core::Error::make(core::ErrorCode::ParseError, "Conteo de ríos inválido");
            }
            p.rivers.resize(river_count);
            for (std::uint32_t ri = 0; ri < river_count; ++ri) {
                GeoRiver& rv = p.rivers[ri];
                std::uint16_t line_count = 0;
                if (!cur.read_str(rv.name) || !cur.read_u8(rv.importance) ||
                    !cur.read_u16(rv.source_idx) || !cur.read_u16(line_count) || line_count > 1024U) {
                    return core::Error::make(core::ErrorCode::ParseError, "Error al leer río");
                }
                rv.lines.resize(line_count);
                for (std::uint16_t li = 0; li < line_count; ++li) {
                    std::uint32_t pt_count = 0;
                    if (!cur.read_u32(pt_count) || pt_count > 100000U ||
                        cur.remaining() < static_cast<std::size_t>(pt_count) * 8U) {
                        return core::Error::make(core::ErrorCode::ParseError, "Error al leer trazado fluvial");
                    }
                    rv.lines[li].resize(pt_count);
                    for (std::uint32_t k = 0; k < pt_count; ++k) {
                        if (!cur.read_i32(rv.lines[li][k].lon_1e5) ||
                            !cur.read_i32(rv.lines[li][k].lat_1e5)) {
                            return core::Error::make(core::ErrorCode::ParseError, "Coordenada fluvial truncada");
                        }
                    }
                }
            }

            // Recursos naturales
            std::uint32_t res_count = 0;
            if (!cur.read_u32(res_count) || res_count > 20000U) {
                return core::Error::make(core::ErrorCode::ParseError, "Conteo de recursos inválido");
            }
            p.resources.resize(res_count);
            for (std::uint32_t ri = 0; ri < res_count; ++ri) {
                GeoResourceFeature& rf = p.resources[ri];
                std::uint8_t cat_u8 = 0, nat_u8 = 0, has_num_u8 = 0, rel_u8 = 0;
                if (!cur.read_u32(rf.id) || !cur.read_str(rf.name) ||
                    !cur.read_u8(cat_u8) || !cur.read_u8(nat_u8) ||
                    !cur.read_f32(rf.lon) || !cur.read_f32(rf.lat) ||
                    !cur.read_u32(rf.region_id_l1) || !cur.read_u32(rf.region_id_l2) ||
                    !cur.read_u8(has_num_u8) || !cur.read_f64(rf.numeric_value) ||
                    !cur.read_str(rf.unit) || !cur.read_str(rf.qualitative_grade) ||
                    !cur.read_str(rf.ref_year) || !cur.read_u8(rel_u8) ||
                    !cur.read_u16(rf.source_idx) || !cur.read_str(rf.notes_es)) {
                    return core::Error::make(core::ErrorCode::ParseError, "Error al leer recurso natural");
                }
                rf.category = (cat_u8 < static_cast<std::uint8_t>(NaturalResourceCategory::Count))
                    ? static_cast<NaturalResourceCategory>(cat_u8)
                    : NaturalResourceCategory::Coal;
                rf.nature = (nat_u8 <= static_cast<std::uint8_t>(ResourceDataNature::SectorAvailability))
                    ? static_cast<ResourceDataNature>(nat_u8)
                    : ResourceDataNature::KnownDeposit;
                rf.has_numeric_value = (has_num_u8 != 0U);
                rf.reliability = (rel_u8 <= static_cast<std::uint8_t>(DataQuality::Unknown))
                    ? static_cast<DataQuality>(rel_u8)
                    : DataQuality::Unknown;
            }

            // Países vecinos de contexto
            std::uint32_t ctx_count = 0;
            if (!cur.read_u32(ctx_count) || ctx_count > 512U) {
                return core::Error::make(core::ErrorCode::ParseError, "Conteo de países de contexto inválido");
            }
            p.context_countries.resize(ctx_count);
            for (std::uint32_t ci = 0; ci < ctx_count; ++ci) {
                ContextPolygon& cp = p.context_countries[ci];
                if (!cur.read_str(cp.iso3) || !cur.read_str(cp.name_es) ||
                    !read_polyset(cur, cp.simplified_geom)) {
                    return core::Error::make(core::ErrorCode::ParseError, "Error al leer país vecino");
                }
            }
        }

        const auto t1 = std::chrono::steady_clock::now();
        pack.load_time_us = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count());

        out_pack = std::move(pack);
        return core::Error::ok();
    } catch (const std::bad_alloc&) {
        return core::Error::make(core::ErrorCode::OutOfMemory, "Memoria insuficiente al cargar datos geográficos");
    }
}

core::Error load_geopack_from_file(
    const char* file_path,
    RealCountryPack& out_pack) noexcept {
    if (file_path == nullptr || file_path[0] == '\0') {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Ruta de archivo geográfico vacía");
    }

    std::FILE* f = std::fopen(file_path, "rb");
    if (f == nullptr) {
        return core::Error::make(core::ErrorCode::FileNotFound, "No se pudo abrir el paquete geográfico local");
    }

    if (std::fseek(f, 0, SEEK_END) != 0) {
        std::fclose(f);
        return core::Error::make(core::ErrorCode::IoFailure, "Error al consultar tamaño del paquete geográfico");
    }
    const long fsize = std::ftell(f);
    if (fsize <= 0 || fsize > 64L * 1024L * 1024L) {
        std::fclose(f);
        return core::Error::make(core::ErrorCode::IoFailure, "Tamaño de paquete geográfico fuera de límite");
    }
    std::rewind(f);

    std::vector<std::uint8_t> buffer;
    try {
        buffer.resize(static_cast<std::size_t>(fsize));
    } catch (const std::bad_alloc&) {
        std::fclose(f);
        return core::Error::make(core::ErrorCode::OutOfMemory, "Sin memoria para búfer geográfico");
    }

    const std::size_t read_n = std::fread(buffer.data(), 1U, buffer.size(), f);
    std::fclose(f);
    if (read_n != buffer.size()) {
        return core::Error::make(core::ErrorCode::IoFailure, "Lectura incompleta del paquete geográfico");
    }

    return load_geopack_from_memory(buffer.data(), buffer.size(), out_pack);
}

} // namespace engine::geo
