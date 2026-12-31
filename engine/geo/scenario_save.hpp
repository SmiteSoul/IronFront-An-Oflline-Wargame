#ifndef ENGINE_GEO_SCENARIO_SAVE_HPP
#define ENGINE_GEO_SCENARIO_SAVE_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "engine/core/error.hpp"
#include "engine/geo/geo_types.hpp"
#include "engine/simulation/simulation_state.hpp"
#include "engine/simulation/world_clock.hpp"

namespace engine::geo {

/// Versión actual del formato binario `IFSAV001`.
constexpr std::uint32_t kScenarioSaveCurrentVersion = 3U;

/// Identificadores de bloques etiquetados (little-endian FourCC) en `IFSAV001` v3+.
constexpr std::uint32_t kChunkTagSim  = 0x314D4953U; // "SIM1"
constexpr std::uint32_t kChunkTagEcon = 0x314F4345U; // "ECO1"
constexpr std::uint32_t kChunkTagMil  = 0x314C494DU; // "MIL1"
constexpr std::uint32_t kChunkTagProv = 0x31565250U; // "PRV1"
constexpr std::uint32_t kChunkTagDip    = 0x31504944U; // "DIP1"
constexpr std::uint32_t kChunkTagInt    = 0x31544E49U; // "INT1"
constexpr std::uint32_t kChunkTagAI     = 0x31304941U; // "AI01"
constexpr std::uint32_t kChunkTagMarket = 0x31544B4DU; // "MKT1"
constexpr std::uint32_t kChunkTagHis    = 0x31534948U; // "HIS1"
constexpr std::uint32_t kChunkTagVic    = 0x31434956U; // "VIC1"
constexpr std::uint32_t kChunkTagNews   = 0x3157454EU; // "NEW1"
constexpr std::uint32_t kChunkTagMeta   = 0x4154454DU; // "META"

/// Flags de cabecera en `IFSAV001` v3+.
constexpr std::uint32_t kSaveFlagHasV3Chunks = 1U << 0U;

/// Registro compacto por provincia persistido en partidas guardadas.
struct SavedProvinceRecord {
    std::uint16_t world_province_id = 0xFFFFU;
    std::uint32_t source_region_id = kInvalidGeoId;
    std::uint8_t nation_id = 0xFFU;
    BoundaryQuality quality_category = BoundaryQuality::PendingVerification;
    PoliticalStatus political_status = PoliticalStatus::SovereignState;
    bool is_auxiliary = false;
};

struct SavedBuildingSlotRecord {
    std::uint8_t parcel_index = 0;
    bool occupied = false;
    std::uint8_t type = 0;
    std::uint8_t level = 0;
    std::uint8_t target_level = 0;
    std::int32_t integrity_pct = 100;
    std::uint8_t state = 0;
    std::int64_t remaining_seconds = 0;
    std::int64_t total_seconds = 0;
    std::array<std::int64_t, 6> paid_cost = {};
};

struct SavedQueuedConstructionRecord {
    std::uint8_t parcel_index = 0;
    std::uint8_t type = 0;
    std::uint8_t kind = 0;
    std::uint8_t target_level = 1;
    std::int64_t duration_seconds = 0;
    std::array<std::int64_t, 6> paid_cost = {};
};

struct SavedProvinceDetailRecord {
    std::uint16_t province_id = 0xFFFFU;
    std::uint8_t core_nation_id = 0xFFU;
    bool is_capital = false;
    std::int32_t morale = 85;
    std::int32_t low_morale_days = 0;
    std::int32_t recent_occupation_days = 0;
    bool has_railroad = false;
    bool has_harbor = false;
    std::vector<SavedBuildingSlotRecord> slots;
    std::vector<SavedQueuedConstructionRecord> queue;
};

/// Metadatos de integridad y auditoría incluidos en el bloque `META`.
struct ScenarioSaveMetadata {
    std::uint64_t save_timestamp_utc = 0;
    std::uint64_t sim_checksum = 0;
    std::uint64_t econ_checksum = 0;
    std::uint64_t mil_checksum = 0;
    std::uint64_t prov_checksum = 0;
    std::uint64_t ai_checksum = 0;
    std::uint32_t province_count = 0;
    std::uint32_t nation_count = 0;
};

/// Diagnóstico retornado al cargar desde disco con recuperación ante corrupción.
struct SaveLoadInfo {
    bool used_backup = false;
    std::uint32_t migrated_from_version = 0U; // 0 si ya era v3, 1 o 2 si se migró.
    std::uint32_t unknown_chunks_skipped = 0U;
    std::string primary_error;
    std::string status_es;
};

/// Instantánea completa de escenario histórico, subsistemas de simulación, economía,
/// provincias, edificios, ejércitos, batallas, diplomacia, inteligencia e IA.
struct ScenarioSaveData {
    std::uint32_t version = kScenarioSaveCurrentVersion;
    std::uint32_t flags = 0U;
    std::uint32_t migrated_from_version = 0U;
    std::uint32_t unknown_chunks_skipped = 0U;

    std::string scenario_code;
    std::int32_t scenario_year = 1914;
    AdminDetailLevel detail_level = AdminDetailLevel::Admin1;
    simulation::WorldDate start_date{1908, 1, 1, 0, 0, 0};
    simulation::WorldTime current_world_time = 0;
    std::uint8_t selected_nation = 0;
    std::uint16_t selected_province = 0xFFFFU;
    std::uint32_t geopack_crc32 = 0;
    std::uint64_t sim_events_processed = 0;
    std::uint64_t sim_tick_count = 0;
    std::uint64_t sim_state_checksum = 0;
    std::uint64_t sim_rng_state = 0;
    std::vector<SavedProvinceRecord> provinces;
    std::vector<std::uint16_t> nation_capitals;
    std::vector<SavedProvinceDetailRecord> province_details;

    // Bloques binarios completos v3 (cada subsistema valida su propia cabecera y esquema).
    std::vector<std::uint8_t> sim_blob;
    std::vector<std::uint8_t> econ_blob;
    std::vector<std::uint8_t> mil_blob;
    std::vector<std::uint8_t> prov_blob;
    std::vector<std::uint8_t> diplomacy_blob;
    std::vector<std::uint8_t> intel_blob;
    std::vector<std::uint8_t> ai_blob;
    std::vector<std::uint8_t> market_blob;
    std::vector<std::uint8_t> history_blob;
    std::vector<std::uint8_t> victory_blob;
    std::vector<std::uint8_t> news_blob;

    bool has_meta = false;
    ScenarioSaveMetadata meta;

    bool has_full_v3_chunks() const noexcept {
        return !sim_blob.empty() && !econ_blob.empty() && !mil_blob.empty() &&
               !prov_blob.empty() && !diplomacy_blob.empty() && !intel_blob.empty() &&
               !ai_blob.empty();
    }
};

/// Serializa una partida histórica a un búfer binario `IFSAV001` v3 con CRC32.
core::Error save_scenario_to_memory(
    const ScenarioSaveData& data,
    std::vector<std::uint8_t>& out_bytes) noexcept;

/// Deserializa, migra (v1/v2 → v3) y valida integridad CRC32 desde memoria.
core::Error load_scenario_from_memory(
    const std::uint8_t* bytes,
    std::size_t size,
    ScenarioSaveData& out_data) noexcept;

/// Valida coherencia básica de un guardado cargado contra el escenario actual.
bool validate_scenario_save(
    const ScenarioSaveData& data,
    std::uint32_t expected_geopack_crc,
    std::size_t expected_province_count,
    std::string& out_reason_es) noexcept;

/// Comprueba rápidamente si un archivo en disco tiene firma `IFSAV001`, versión válida y CRC32 correcto.
bool verify_save_file_integrity(const char* file_path) noexcept;

/// Guarda una partida histórica de forma atómica (`.tmp` + flush/fsync + rotación `.bak`).
core::Error save_scenario_to_file(
    const char* file_path,
    const ScenarioSaveData& data) noexcept;

/// Carga una partida histórica desde disco local (sin fallback).
core::Error load_scenario_from_file(
    const char* file_path,
    ScenarioSaveData& out_data) noexcept;

/// Carga una partida desde disco intentando recuperación automática desde `<file_path>.bak`
/// si el archivo principal no existe o está corrupto.
core::Error load_scenario_from_file_with_recovery(
    const char* file_path,
    ScenarioSaveData& out_data,
    SaveLoadInfo& out_info) noexcept;

} // namespace engine::geo

#endif // ENGINE_GEO_SCENARIO_SAVE_HPP
