#ifndef ENGINE_GEO_GEO_BINARY_HPP
#define ENGINE_GEO_GEO_BINARY_HPP

#include <cstddef>
#include <cstdint>

#include "engine/core/error.hpp"
#include "engine/geo/geo_types.hpp"

namespace engine::geo {

/// Calcula CRC32 estándar (polinomio IEEE 802.3) para validar integridad de archivos binarios.
std::uint32_t compute_crc32(const std::uint8_t* data, std::size_t size) noexcept;

/// Carga y valida un paquete geográfico binario (`IFGEO001`) desde memoria.
core::Error load_geopack_from_memory(
    const std::uint8_t* bytes,
    std::size_t size,
    RealCountryPack& out_pack) noexcept;

/// Carga un paquete geográfico binario (`IFGEO001`) directamente desde disco local
/// sin realizar ninguna petición de red.
core::Error load_geopack_from_file(
    const char* file_path,
    RealCountryPack& out_pack) noexcept;

} // namespace engine::geo

#endif // ENGINE_GEO_GEO_BINARY_HPP
