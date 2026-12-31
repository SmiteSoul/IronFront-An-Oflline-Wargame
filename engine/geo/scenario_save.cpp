#include "engine/geo/scenario_save.hpp"

#include <cstdio>
#include <cstring>
#include <ctime>
#include <new>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#ifndef WINVER
#define WINVER 0x0601
#endif
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "engine/geo/geo_binary.hpp"
#include "engine/persistence/binary_codec.hpp"
#include "engine/platform/platform.hpp"

namespace engine::geo {

namespace {

constexpr char kSaveMagic[8] = {'I', 'F', 'S', 'A', 'V', '0', '0', '1'};
constexpr std::size_t kSaveHeaderSize = 20U; // magic(8) + version(4) + crc32(4) + flags(4)
constexpr std::uint32_t kMaxSaveFileBytes = 32U * 1024U * 1024U;
constexpr std::uint32_t kMaxChunkBytes = 16U * 1024U * 1024U;
constexpr std::uint32_t kMetaSchemaVersion = 1U;

std::string parent_directory(const std::string& path) {
    const std::size_t slash = path.find_last_of("/\\");
    if (slash == std::string::npos) {
        return {};
    }
    if (slash == 0U) {
        return path.substr(0U, 1U);
    }
    return path.substr(0U, slash);
}

bool flush_file_to_storage(std::FILE* f) noexcept {
    if (f == nullptr) {
        return false;
    }
    if (std::fflush(f) != 0) {
        return false;
    }
#if defined(_WIN32)
    const int fd = _fileno(f);
    if (fd >= 0 && _commit(fd) != 0) {
        return false;
    }
#elif !defined(__EMSCRIPTEN__)
    const int fd = fileno(f);
    if (fd >= 0 && fsync(fd) != 0) {
        return false;
    }
#endif
    return true;
}

bool atomic_replace_file(const std::string& src_path, const std::string& dst_path) noexcept {
#if defined(_WIN32)
    return MoveFileExA(
               src_path.c_str(),
               dst_path.c_str(),
               MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    return std::rename(src_path.c_str(), dst_path.c_str()) == 0;
#endif
}

bool copy_file_binary(const std::string& src_path, const std::string& dst_path) noexcept {
    std::FILE* src = std::fopen(src_path.c_str(), "rb");
    if (src == nullptr) {
        return false;
    }
    std::FILE* dst = std::fopen(dst_path.c_str(), "wb");
    if (dst == nullptr) {
        std::fclose(src);
        return false;
    }
    std::uint8_t buf[16384];
    bool ok = true;
    while (true) {
        const std::size_t n = std::fread(buf, 1U, sizeof(buf), src);
        if (n == 0U) {
            if (std::ferror(src) != 0) {
                ok = false;
            }
            break;
        }
        if (std::fwrite(buf, 1U, n, dst) != n) {
            ok = false;
            break;
        }
    }
    if (ok && !flush_file_to_storage(dst)) {
        ok = false;
    }
    std::fclose(src);
    if (std::fclose(dst) != 0) {
        ok = false;
    }
    return ok;
}

void write_chunk(
    persistence::BinaryWriter& w,
    std::uint32_t tag,
    const std::vector<std::uint8_t>& blob) {
    if (blob.empty()) {
        return;
    }
    w.write_u32(tag);
    w.write_u32(static_cast<std::uint32_t>(blob.size()));
    w.write_bytes(blob.data(), blob.size());
}

void encode_meta_blob(const ScenarioSaveMetadata& meta, std::vector<std::uint8_t>& out_blob) {
    out_blob.clear();
    out_blob.reserve(64U);
    persistence::BinaryWriter w(out_blob);
    w.write_u32(kMetaSchemaVersion);
    w.write_u64(meta.save_timestamp_utc);
    w.write_u64(meta.sim_checksum);
    w.write_u64(meta.econ_checksum);
    w.write_u64(meta.mil_checksum);
    w.write_u64(meta.prov_checksum);
    w.write_u64(meta.ai_checksum);
    w.write_u32(meta.province_count);
    w.write_u32(meta.nation_count);
}

bool decode_meta_blob(const std::uint8_t* data, std::size_t size, ScenarioSaveMetadata& out_meta) noexcept {
    persistence::BinaryReader r(data, size);
    std::uint32_t schema = 0U;
    if (!r.read_u32(schema) || schema != kMetaSchemaVersion) {
        return false;
    }
    ScenarioSaveMetadata m;
    if (!r.read_u64(m.save_timestamp_utc) ||
        !r.read_u64(m.sim_checksum) ||
        !r.read_u64(m.econ_checksum) ||
        !r.read_u64(m.mil_checksum) ||
        !r.read_u64(m.prov_checksum) ||
        !r.read_u64(m.ai_checksum) ||
        !r.read_u32(m.province_count) ||
        !r.read_u32(m.nation_count)) {
        return false;
    }
    out_meta = m;
    return true;
}

core::Error read_entire_file(
    const char* file_path,
    std::vector<std::uint8_t>& out_bytes) noexcept {
    if (file_path == nullptr || file_path[0] == '\0') {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Ruta de archivo vacía");
    }
    std::FILE* f = std::fopen(file_path, "rb");
    if (f == nullptr) {
        return core::Error::make(core::ErrorCode::FileNotFound, "No se encontró archivo de guardado");
    }
    if (std::fseek(f, 0, SEEK_END) != 0) {
        std::fclose(f);
        return core::Error::make(core::ErrorCode::IoFailure, "Error al consultar tamaño de guardado");
    }
    const long fsize = std::ftell(f);
    if (fsize <= 0 || static_cast<std::uint64_t>(fsize) > kMaxSaveFileBytes) {
        std::fclose(f);
        return core::Error::make(core::ErrorCode::IoFailure, "Tamaño de archivo de guardado fuera de límite");
    }
    std::rewind(f);
    std::vector<std::uint8_t> buffer;
    try {
        buffer.resize(static_cast<std::size_t>(fsize));
    } catch (const std::bad_alloc&) {
        std::fclose(f);
        return core::Error::make(core::ErrorCode::OutOfMemory, "Sin memoria para cargar partida");
    }
    const std::size_t read_n = std::fread(buffer.data(), 1U, buffer.size(), f);
    std::fclose(f);
    if (read_n != buffer.size()) {
        return core::Error::make(core::ErrorCode::IoFailure, "Lectura incompleta del archivo de guardado");
    }
    out_bytes = std::move(buffer);
    return core::Error::ok();
}

} // namespace

core::Error save_scenario_to_memory(
    const ScenarioSaveData& data,
    std::vector<std::uint8_t>& out_bytes) noexcept {
    try {
        std::vector<std::uint8_t> payload_bytes;
        payload_bytes.reserve(256U + data.provinces.size() * 12U);
        persistence::BinaryWriter payload(payload_bytes);

        // Bloque base v1.
        payload.write_str(data.scenario_code);
        payload.write_i32(data.scenario_year);
        payload.write_u8(static_cast<std::uint8_t>(data.detail_level));

        payload.write_i32(data.start_date.year);
        payload.write_i32(data.start_date.month);
        payload.write_i32(data.start_date.day);
        payload.write_i32(data.start_date.hour);
        payload.write_i32(data.start_date.minute);
        payload.write_i32(data.start_date.second);

        payload.write_i64(data.current_world_time);
        payload.write_u8(data.selected_nation);
        payload.write_u16(data.selected_province);
        payload.write_u32(data.geopack_crc32);
        payload.write_u64(data.sim_events_processed);
        payload.write_u64(data.sim_tick_count);
        payload.write_u64(data.sim_state_checksum);
        payload.write_u64(data.sim_rng_state);

        payload.write_u32(static_cast<std::uint32_t>(data.provinces.size()));
        for (const SavedProvinceRecord& pr : data.provinces) {
            payload.write_u16(pr.world_province_id);
            payload.write_u32(pr.source_region_id);
            payload.write_u8(pr.nation_id);
            payload.write_u8(static_cast<std::uint8_t>(pr.quality_category));
            payload.write_u8(static_cast<std::uint8_t>(pr.political_status));
            payload.write_u8(pr.is_auxiliary ? 1U : 0U);
        }

        // Bloque v2: compatibilidad hacia atrás con lectores de resumen provincial.
        payload.write_u32(static_cast<std::uint32_t>(data.nation_capitals.size()));
        for (const std::uint16_t cap_pid : data.nation_capitals) {
            payload.write_u16(cap_pid);
        }

        payload.write_u32(static_cast<std::uint32_t>(data.province_details.size()));
        for (const SavedProvinceDetailRecord& det : data.province_details) {
            payload.write_u16(det.province_id);
            payload.write_u8(det.core_nation_id);
            payload.write_u8(det.is_capital ? 1U : 0U);
            payload.write_i32(det.morale);
            payload.write_i32(det.low_morale_days);
            payload.write_i32(det.recent_occupation_days);
            payload.write_u8(det.has_railroad ? 1U : 0U);
            payload.write_u8(det.has_harbor ? 1U : 0U);

            payload.write_u16(static_cast<std::uint16_t>(det.slots.size()));
            for (const SavedBuildingSlotRecord& sl : det.slots) {
                payload.write_u8(sl.parcel_index);
                payload.write_u8(sl.occupied ? 1U : 0U);
                payload.write_u8(sl.type);
                payload.write_u8(sl.level);
                payload.write_u8(sl.target_level);
                payload.write_i32(sl.integrity_pct);
                payload.write_u8(sl.state);
                payload.write_i64(sl.remaining_seconds);
                payload.write_i64(sl.total_seconds);
                for (std::size_t r = 0; r < 6U; ++r) {
                    payload.write_i64(sl.paid_cost[r]);
                }
            }

            payload.write_u16(static_cast<std::uint16_t>(det.queue.size()));
            for (const SavedQueuedConstructionRecord& q : det.queue) {
                payload.write_u8(q.parcel_index);
                payload.write_u8(q.type);
                payload.write_u8(q.kind);
                payload.write_u8(q.target_level);
                payload.write_i64(q.duration_seconds);
                for (std::size_t r = 0; r < 6U; ++r) {
                    payload.write_i64(q.paid_cost[r]);
                }
            }
        }

        // Bloque v3: chunks etiquetados [tag:u32][len:u32][bytes].
        std::vector<std::uint8_t> meta_blob;
        if (data.has_meta) {
            encode_meta_blob(data.meta, meta_blob);
        }

        const bool any_chunk =
            !meta_blob.empty() || !data.sim_blob.empty() || !data.econ_blob.empty() ||
            !data.mil_blob.empty() || !data.prov_blob.empty() ||
            !data.diplomacy_blob.empty() || !data.intel_blob.empty() ||
            !data.ai_blob.empty() || !data.market_blob.empty() || !data.history_blob.empty() ||
            !data.victory_blob.empty() || !data.news_blob.empty();

        std::uint32_t flags = data.flags;
        if (any_chunk) {
            flags |= kSaveFlagHasV3Chunks;
            write_chunk(payload, kChunkTagMeta, meta_blob);
            write_chunk(payload, kChunkTagSim, data.sim_blob);
            write_chunk(payload, kChunkTagEcon, data.econ_blob);
            write_chunk(payload, kChunkTagMil, data.mil_blob);
            write_chunk(payload, kChunkTagProv, data.prov_blob);
            write_chunk(payload, kChunkTagDip, data.diplomacy_blob);
            write_chunk(payload, kChunkTagInt, data.intel_blob);
            write_chunk(payload, kChunkTagAI, data.ai_blob);
            write_chunk(payload, kChunkTagMarket, data.market_blob);
            write_chunk(payload, kChunkTagHis, data.history_blob);
            write_chunk(payload, kChunkTagVic, data.victory_blob);
            write_chunk(payload, kChunkTagNews, data.news_blob);
        } else {
            flags &= ~kSaveFlagHasV3Chunks;
        }

        if (payload_bytes.size() > kMaxSaveFileBytes) {
            return core::Error::make(core::ErrorCode::OutOfMemory, "Partida excede el límite máximo de 32 MB");
        }

        const std::uint32_t crc = compute_crc32(payload_bytes.data(), payload_bytes.size());
        std::vector<std::uint8_t> out_buf;
        out_buf.reserve(kSaveHeaderSize + payload_bytes.size());
        persistence::BinaryWriter out(out_buf);
        out.write_bytes(kSaveMagic, sizeof(kSaveMagic));
        out.write_u32(kScenarioSaveCurrentVersion);
        out.write_u32(crc);
        out.write_u32(flags);
        out.write_bytes(payload_bytes.data(), payload_bytes.size());
        out_bytes = std::move(out_buf);
        return core::Error::ok();
    } catch (const std::bad_alloc&) {
        return core::Error::make(core::ErrorCode::OutOfMemory, "Memoria insuficiente al guardar partida");
    }
}

core::Error load_scenario_from_memory(
    const std::uint8_t* bytes,
    std::size_t size,
    ScenarioSaveData& out_data) noexcept {
    if (bytes == nullptr || size < kSaveHeaderSize) {
        return core::Error::make(core::ErrorCode::ParseError, "Archivo de guardado inválido o truncado");
    }
    if (size > kMaxSaveFileBytes) {
        return core::Error::make(core::ErrorCode::ParseError, "Archivo de guardado excede tamaño permitido");
    }
    if (std::memcmp(bytes, kSaveMagic, sizeof(kSaveMagic)) != 0) {
        return core::Error::make(core::ErrorCode::ParseError, "Firma IFSAV001 inválida");
    }

    persistence::BinaryReader hdr(bytes + sizeof(kSaveMagic), kSaveHeaderSize - sizeof(kSaveMagic));
    std::uint32_t file_version = 0U;
    std::uint32_t expected_crc = 0U;
    std::uint32_t flags = 0U;
    if (!hdr.read_u32(file_version) || !hdr.read_u32(expected_crc) || !hdr.read_u32(flags)) {
        return core::Error::make(core::ErrorCode::ParseError, "Cabecera de guardado truncada");
    }
    if (file_version < 1U || file_version > kScenarioSaveCurrentVersion) {
        return core::Error::make(core::ErrorCode::ParseError, "Versión de archivo de guardado incompatible");
    }

    const std::uint32_t actual_crc = compute_crc32(bytes + kSaveHeaderSize, size - kSaveHeaderSize);
    if (actual_crc != expected_crc) {
        return core::Error::make(core::ErrorCode::ParseError, "CRC32 incorrecto en archivo de guardado");
    }

    try {
        persistence::BinaryReader cur(bytes + kSaveHeaderSize, size - kSaveHeaderSize);
        ScenarioSaveData d;
        d.version = kScenarioSaveCurrentVersion;
        d.flags = flags;
        d.migrated_from_version = (file_version < kScenarioSaveCurrentVersion) ? file_version : 0U;

        std::uint8_t lvl_u8 = 0;
        if (!cur.read_str(d.scenario_code) || !cur.read_i32(d.scenario_year) || !cur.read_u8(lvl_u8) ||
            !cur.read_i32(d.start_date.year) || !cur.read_i32(d.start_date.month) || !cur.read_i32(d.start_date.day) ||
            !cur.read_i32(d.start_date.hour) || !cur.read_i32(d.start_date.minute) || !cur.read_i32(d.start_date.second) ||
            !cur.read_i64(d.current_world_time) || !cur.read_u8(d.selected_nation) || !cur.read_u16(d.selected_province) ||
            !cur.read_u32(d.geopack_crc32) || !cur.read_u64(d.sim_events_processed) || !cur.read_u64(d.sim_tick_count) ||
            !cur.read_u64(d.sim_state_checksum) || !cur.read_u64(d.sim_rng_state)) {
            return core::Error::make(core::ErrorCode::ParseError, "Cuerpo de guardado truncado");
        }
        d.detail_level = (lvl_u8 <= static_cast<std::uint8_t>(AdminDetailLevel::SubdividedApprox))
            ? static_cast<AdminDetailLevel>(lvl_u8)
            : AdminDetailLevel::Admin1;

        std::uint32_t pcount = 0;
        if (!cur.read_u32(pcount) || pcount > 10000U) {
            return core::Error::make(core::ErrorCode::ParseError, "Conteo de provincias inválido en guardado");
        }
        d.provinces.resize(pcount);
        for (std::uint32_t i = 0; i < pcount; ++i) {
            SavedProvinceRecord& pr = d.provinces[i];
            std::uint8_t q_u8 = 4, ps_u8 = 0, aux_u8 = 0;
            if (!cur.read_u16(pr.world_province_id) || !cur.read_u32(pr.source_region_id) ||
                !cur.read_u8(pr.nation_id) || !cur.read_u8(q_u8) || !cur.read_u8(ps_u8) || !cur.read_u8(aux_u8)) {
                return core::Error::make(core::ErrorCode::ParseError, "Registro provincial truncado en guardado");
            }
            pr.quality_category = (q_u8 <= static_cast<std::uint8_t>(BoundaryQuality::PendingVerification))
                ? static_cast<BoundaryQuality>(q_u8)
                : BoundaryQuality::PendingVerification;
            pr.political_status = (ps_u8 <= static_cast<std::uint8_t>(PoliticalStatus::IndependentMonarchy))
                ? static_cast<PoliticalStatus>(ps_u8)
                : PoliticalStatus::SovereignState;
            pr.is_auxiliary = (aux_u8 != 0U);
        }

        if (file_version >= 2U) {
            std::uint32_t cap_count = 0;
            if (!cur.read_u32(cap_count) || cap_count > 256U) {
                return core::Error::make(core::ErrorCode::ParseError, "Conteo de capitales inválido en guardado");
            }
            d.nation_capitals.resize(cap_count);
            for (std::uint32_t i = 0; i < cap_count; ++i) {
                if (!cur.read_u16(d.nation_capitals[i])) {
                    return core::Error::make(core::ErrorCode::ParseError, "Capital truncada en guardado");
                }
            }

            std::uint32_t det_count = 0;
            if (!cur.read_u32(det_count) || det_count > 10000U) {
                return core::Error::make(core::ErrorCode::ParseError, "Conteo de detalles provinciales inválido");
            }
            d.province_details.resize(det_count);
            for (std::uint32_t i = 0; i < det_count; ++i) {
                SavedProvinceDetailRecord& det = d.province_details[i];
                std::uint8_t cap_u8 = 0, rail_u8 = 0, harb_u8 = 0;
                if (!cur.read_u16(det.province_id) || !cur.read_u8(det.core_nation_id) ||
                    !cur.read_u8(cap_u8) || !cur.read_i32(det.morale) ||
                    !cur.read_i32(det.low_morale_days) || !cur.read_i32(det.recent_occupation_days) ||
                    !cur.read_u8(rail_u8) || !cur.read_u8(harb_u8)) {
                    return core::Error::make(core::ErrorCode::ParseError, "Detalle provincial truncado en guardado");
                }
                det.is_capital = (cap_u8 != 0U);
                det.has_railroad = (rail_u8 != 0U);
                det.has_harbor = (harb_u8 != 0U);

                std::uint16_t scount = 0;
                if (!cur.read_u16(scount) || scount > 32U) {
                    return core::Error::make(core::ErrorCode::ParseError, "Parcelas inválidas en guardado");
                }
                det.slots.resize(scount);
                for (std::uint16_t s = 0; s < scount; ++s) {
                    SavedBuildingSlotRecord& sl = det.slots[s];
                    std::uint8_t occ_u8 = 0;
                    if (!cur.read_u8(sl.parcel_index) || !cur.read_u8(occ_u8) ||
                        !cur.read_u8(sl.type) || !cur.read_u8(sl.level) ||
                        !cur.read_u8(sl.target_level) || !cur.read_i32(sl.integrity_pct) ||
                        !cur.read_u8(sl.state) || !cur.read_i64(sl.remaining_seconds) ||
                        !cur.read_i64(sl.total_seconds)) {
                        return core::Error::make(core::ErrorCode::ParseError, "Edificio truncado en guardado");
                    }
                    sl.occupied = (occ_u8 != 0U);
                    for (std::size_t r = 0; r < 6U; ++r) {
                        if (!cur.read_i64(sl.paid_cost[r])) {
                            return core::Error::make(core::ErrorCode::ParseError, "Coste de edificio truncado");
                        }
                    }
                }

                std::uint16_t qcount = 0;
                if (!cur.read_u16(qcount) || qcount > 64U) {
                    return core::Error::make(core::ErrorCode::ParseError, "Cola de construcción inválida en guardado");
                }
                det.queue.resize(qcount);
                for (std::uint16_t qi = 0; qi < qcount; ++qi) {
                    SavedQueuedConstructionRecord& q = det.queue[qi];
                    if (!cur.read_u8(q.parcel_index) || !cur.read_u8(q.type) ||
                        !cur.read_u8(q.kind) || !cur.read_u8(q.target_level) ||
                        !cur.read_i64(q.duration_seconds)) {
                        return core::Error::make(core::ErrorCode::ParseError, "Cola truncada en guardado");
                    }
                    for (std::size_t r = 0; r < 6U; ++r) {
                        if (!cur.read_i64(q.paid_cost[r])) {
                            return core::Error::make(core::ErrorCode::ParseError, "Coste de cola truncado");
                        }
                    }
                }
            }
        }

        if (file_version >= 3U) {
            while (cur.remaining() > 0U) {
                std::uint32_t tag = 0U;
                std::uint32_t len = 0U;
                if (!cur.read_u32(tag) || !cur.read_u32(len)) {
                    return core::Error::make(core::ErrorCode::ParseError, "Cabecera de bloque v3 truncada");
                }
                if (len > kMaxChunkBytes || cur.remaining() < len) {
                    return core::Error::make(core::ErrorCode::ParseError, "Longitud de bloque v3 inválida o truncada");
                }
                const std::uint8_t* chunk_ptr = bytes + kSaveHeaderSize + cur.pos();
                switch (tag) {
                    case kChunkTagMeta: {
                        ScenarioSaveMetadata meta;
                        if (!decode_meta_blob(chunk_ptr, len, meta)) {
                            return core::Error::make(core::ErrorCode::ParseError, "Bloque META inválido");
                        }
                        d.meta = meta;
                        d.has_meta = true;
                        break;
                    }
                    case kChunkTagSim:
                        d.sim_blob.assign(chunk_ptr, chunk_ptr + len);
                        break;
                    case kChunkTagEcon:
                        d.econ_blob.assign(chunk_ptr, chunk_ptr + len);
                        break;
                    case kChunkTagMil:
                        d.mil_blob.assign(chunk_ptr, chunk_ptr + len);
                        break;
                    case kChunkTagProv:
                        d.prov_blob.assign(chunk_ptr, chunk_ptr + len);
                        break;
                    case kChunkTagDip:
                        d.diplomacy_blob.assign(chunk_ptr, chunk_ptr + len);
                        break;
                    case kChunkTagInt:
                        d.intel_blob.assign(chunk_ptr, chunk_ptr + len);
                        break;
                    case kChunkTagAI:
                        d.ai_blob.assign(chunk_ptr, chunk_ptr + len);
                        break;
                    case kChunkTagMarket:
                        d.market_blob.assign(chunk_ptr, chunk_ptr + len);
                        break;
                    case kChunkTagHis:
                        d.history_blob.assign(chunk_ptr, chunk_ptr + len);
                        break;
                    case kChunkTagVic:
                        d.victory_blob.assign(chunk_ptr, chunk_ptr + len);
                        break;
                    case kChunkTagNews:
                        d.news_blob.assign(chunk_ptr, chunk_ptr + len);
                        break;
                    default:
                        // Bloque desconocido: se omite para compatibilidad futura.
                        ++d.unknown_chunks_skipped;
                        break;
                }
                if (!cur.skip(len)) {
                    return core::Error::make(core::ErrorCode::ParseError, "Error al avanzar sobre bloque v3");
                }
            }
        } else {
            // Migración v1/v2 → v3: los bloques avanzados quedan vacíos y se reconstruyen al cargar.
            d.flags &= ~kSaveFlagHasV3Chunks;
        }

        out_data = std::move(d);
        return core::Error::ok();
    } catch (const std::bad_alloc&) {
        return core::Error::make(core::ErrorCode::OutOfMemory, "Memoria insuficiente al cargar partida");
    }
}

bool validate_scenario_save(
    const ScenarioSaveData& data,
    std::uint32_t expected_geopack_crc,
    std::size_t expected_province_count,
    std::string& out_reason_es) noexcept {
    if (data.scenario_year < 1800 || data.scenario_year > 2100) {
        out_reason_es = "Ano de escenario fuera de rango";
        return false;
    }
    if (data.start_date.month < 1 || data.start_date.month > 12 ||
        data.start_date.day < 1 || data.start_date.day > 31) {
        out_reason_es = "Fecha inicial invalida";
        return false;
    }
    if (data.current_world_time < 0) {
        out_reason_es = "Tiempo de simulacion negativo";
        return false;
    }
    if (expected_geopack_crc != 0U && data.geopack_crc32 != 0U &&
        data.geopack_crc32 != expected_geopack_crc) {
        out_reason_es = "CRC32 del mapa distinto al paquete actual";
        return false;
    }
    if (expected_province_count > 0U && !data.provinces.empty() &&
        data.provinces.size() != expected_province_count) {
        out_reason_es = "Conteo de provincias incompatible con el escenario";
        return false;
    }
    if (data.has_meta && expected_province_count > 0U && data.meta.province_count != 0U &&
        data.meta.province_count != static_cast<std::uint32_t>(expected_province_count)) {
        out_reason_es = "Metadatos provinciales incompatibles";
        return false;
    }
    out_reason_es.clear();
    return true;
}

bool verify_save_file_integrity(const char* file_path) noexcept {
    std::vector<std::uint8_t> bytes;
    if (read_entire_file(file_path, bytes)) {
        return false;
    }
    if (bytes.size() < kSaveHeaderSize || std::memcmp(bytes.data(), kSaveMagic, sizeof(kSaveMagic)) != 0) {
        return false;
    }
    persistence::BinaryReader hdr(bytes.data() + sizeof(kSaveMagic), kSaveHeaderSize - sizeof(kSaveMagic));
    std::uint32_t version = 0U;
    std::uint32_t expected_crc = 0U;
    std::uint32_t flags = 0U;
    if (!hdr.read_u32(version) || !hdr.read_u32(expected_crc) || !hdr.read_u32(flags)) {
        return false;
    }
    if (version < 1U || version > kScenarioSaveCurrentVersion) {
        return false;
    }
    const std::uint32_t actual_crc = compute_crc32(bytes.data() + kSaveHeaderSize, bytes.size() - kSaveHeaderSize);
    return actual_crc == expected_crc;
}

core::Error save_scenario_to_file(
    const char* file_path,
    const ScenarioSaveData& data) noexcept {
    if (file_path == nullptr || file_path[0] == '\0') {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Ruta de guardado vacía");
    }

    std::vector<std::uint8_t> bytes;
    const core::Error ser_err = save_scenario_to_memory(data, bytes);
    if (ser_err) {
        return ser_err;
    }

    const std::string target_path(file_path);
    const std::string dir = parent_directory(target_path);
    if (!dir.empty()) {
        (void)platform::ensure_directory_exists(dir);
    }

    const std::string tmp_path = target_path + ".tmp";
    const std::string bak_path = target_path + ".bak";

    std::FILE* f = std::fopen(tmp_path.c_str(), "wb");
    if (f == nullptr) {
        return core::Error::make(core::ErrorCode::IoFailure, "No se pudo crear archivo temporal de guardado");
    }
    const std::size_t written = std::fwrite(bytes.data(), 1U, bytes.size(), f);
    const bool flushed = (written == bytes.size()) && flush_file_to_storage(f);
    const bool closed = (std::fclose(f) == 0);
    if (!flushed || !closed) {
        (void)std::remove(tmp_path.c_str());
        return core::Error::make(core::ErrorCode::IoFailure, "Escritura o flush incompleto del guardado");
    }

    // Si existe un guardado previo válido, lo rotamos a .bak antes de reemplazar.
    if (verify_save_file_integrity(target_path.c_str())) {
        const std::string bak_tmp = bak_path + ".tmp";
        if (copy_file_binary(target_path, bak_tmp)) {
            (void)atomic_replace_file(bak_tmp, bak_path);
        } else {
            (void)std::remove(bak_tmp.c_str());
        }
    }

    if (!atomic_replace_file(tmp_path, target_path)) {
        (void)std::remove(tmp_path.c_str());
        return core::Error::make(core::ErrorCode::IoFailure, "No se pudo confirmar reemplazo atómico del guardado");
    }

    // En WebAssembly, sincronizamos `/saves` hacia IndexedDB de forma asíncrona.
    platform::sync_persistent_storage_async();
    return core::Error::ok();
}

core::Error load_scenario_from_file(
    const char* file_path,
    ScenarioSaveData& out_data) noexcept {
    std::vector<std::uint8_t> buffer;
    const core::Error io_err = read_entire_file(file_path, buffer);
    if (io_err) {
        return io_err;
    }
    return load_scenario_from_memory(buffer.data(), buffer.size(), out_data);
}

core::Error load_scenario_from_file_with_recovery(
    const char* file_path,
    ScenarioSaveData& out_data,
    SaveLoadInfo& out_info) noexcept {
    out_info = SaveLoadInfo{};
    if (file_path == nullptr || file_path[0] == '\0') {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Ruta de carga vacía");
    }

    const core::Error primary_err = load_scenario_from_file(file_path, out_data);
    if (!primary_err) {
        out_info.used_backup = false;
        out_info.migrated_from_version = out_data.migrated_from_version;
        out_info.unknown_chunks_skipped = out_data.unknown_chunks_skipped;
        if (out_data.migrated_from_version != 0U) {
            out_info.status_es = "MIGRADO DESDE v" + std::to_string(out_data.migrated_from_version);
        } else {
            out_info.status_es = "OK";
        }
        return core::Error::ok();
    }

    out_info.primary_error = (primary_err.message != nullptr) ? primary_err.message : "Error de lectura";
    const std::string bak_path = std::string(file_path) + ".bak";
    ScenarioSaveData bak_data;
    const core::Error bak_err = load_scenario_from_file(bak_path.c_str(), bak_data);
    if (!bak_err) {
        out_data = std::move(bak_data);
        out_info.used_backup = true;
        out_info.migrated_from_version = out_data.migrated_from_version;
        out_info.unknown_chunks_skipped = out_data.unknown_chunks_skipped;
        out_info.status_es = "RECUPERADO DESDE .BAK";
        return core::Error::ok();
    }

    out_info.status_es = out_info.primary_error;
    return primary_err;
}

} // namespace engine::geo
