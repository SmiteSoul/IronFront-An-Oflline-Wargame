#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "engine/ai/ai_manager.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/geo/geo_binary.hpp"
#include "engine/geo/geo_economy_bridge.hpp"
#include "engine/geo/geo_projector.hpp"
#include "engine/geo/geo_types.hpp"
#include "engine/geo/scenario_save.hpp"
#include "engine/military/military_system.hpp"
#include "engine/persistence/binary_codec.hpp"
#include "engine/platform/platform.hpp"
#include "engine/province/province_manager.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/world/world_types.hpp"
#include "tests/test_harness.hpp"

namespace engine::tests {

namespace {

struct LiveStack {
    geo::RealCountryPack pack;
    const geo::RealScenarioPeriod* period = nullptr;
    world::WorldMap world;
    geo::RealMapContext real_ctx;
    simulation::SimulationManager sim;
    economy::EconomySystem econ;
    military::MilitarySystem mil;
    ai::AIManager ai;
    province::ProvinceManager pm;

    bool init(const char* pack_path) noexcept {
        if (geo::load_geopack_from_file(pack_path, pack)) {
            return false;
        }
        period = pack.find_period(1914);
        if (period == nullptr) {
            return false;
        }
        if (geo::build_real_world_map(
                *period,
                geo::AdminDetailLevel::Admin1,
                false,
                960,
                490,
                world,
                real_ctx)) {
            return false;
        }
        simulation::SimulationConfig sim_cfg = {};
        sim_cfg.start_date = simulation::WorldDate{
            period->effective_start_year(), period->start_month, period->start_day, 0, 0, 0};
        sim_cfg.rng_seed = 19081914ULL;
        sim_cfg.time_scale = 3600.0;
        sim_cfg.start_paused = false;
        sim_cfg.enable_calendar_markers = true;
        sim_cfg.initial_event_capacity = 256U;
        sim.initialize(sim_cfg);
        sim.scheduler().clear();

        geo::RealToGameEconomyScale scale = {};
        if (geo::initialize_real_world_economy(*period, real_ctx, world, scale, sim, econ)) {
            return false;
        }
        if (mil.initialize(world, sim, econ, military::make_default_military_config(), period, &real_ctx, true)) {
            return false;
        }
        ai::AIConfig ai_cfg = {};
        if (ai.initialize(world, sim, econ, mil, ai_cfg, 0U)) {
            return false;
        }
        province::ProvinceConfig pcfg = {};
        if (pm.initialize(world, sim, econ, mil, &ai.diplomacy(), &ai.intelligence(), &real_ctx, pcfg, period)) {
            return false;
        }
        return true;
    }

    bool export_save(geo::ScenarioSaveData& sd) const noexcept {
        sd = geo::ScenarioSaveData{};
        sd.version = geo::kScenarioSaveCurrentVersion;
        sd.scenario_code = period->code;
        sd.scenario_year = period->year;
        sd.detail_level = geo::AdminDetailLevel::Admin1;
        sd.start_date = simulation::WorldDate{
            period->effective_start_year(), period->start_month, period->start_day, 0, 0, 0};
        sd.current_world_time = sim.current_time();
        sd.selected_nation = 0U;
        sd.selected_province = 0U;
        sd.geopack_crc32 = pack.payload_crc32;
        sd.sim_events_processed = sim.events_processed();
        sd.sim_tick_count = sim.tick_count();
        sd.sim_state_checksum = sim.state_checksum();
        sd.sim_rng_state = sim.rng().get_state().state;
        for (const auto& prov : world.provinces) {
            geo::SavedProvinceRecord rec;
            rec.world_province_id = prov.id;
            rec.nation_id = prov.nation_id;
            if (const auto* bind = real_ctx.find_binding(prov.id)) {
                rec.source_region_id = bind->source_region_id;
                rec.quality_category = bind->quality_category;
                rec.political_status = bind->political_status;
                rec.is_auxiliary = bind->is_auxiliary;
            }
            sd.provinces.push_back(rec);
        }
        pm.export_save_state(sd);
        if (!sim.export_binary(sd.sim_blob) ||
            !econ.export_binary(sd.econ_blob) ||
            !mil.export_binary(sd.mil_blob) ||
            !pm.export_binary(sd.prov_blob) ||
            !ai.diplomacy().export_binary(sd.diplomacy_blob) ||
            !ai.intelligence().export_binary(sd.intel_blob) ||
            !ai.export_binary(sd.ai_blob)) {
            return false;
        }
        sd.has_meta = true;
        sd.meta.save_timestamp_utc = 1700000000ULL;
        sd.meta.sim_checksum = sim.state_checksum();
        sd.meta.econ_checksum = econ.compute_checksum();
        sd.meta.mil_checksum = mil.compute_checksum();
        sd.meta.ai_checksum = ai.compute_checksum();
        sd.meta.province_count = static_cast<std::uint32_t>(world.provinces.size());
        sd.meta.nation_count = static_cast<std::uint32_t>(world.nations.size());
        return true;
    }

    bool import_save(const geo::ScenarioSaveData& sd) noexcept {
        for (const auto& rec : sd.provinces) {
            if (rec.world_province_id < world.provinces.size() &&
                rec.nation_id < world.nations.size()) {
                world.provinces[rec.world_province_id].nation_id = rec.nation_id;
            }
        }
        for (auto& nat : world.nations) {
            nat.provinces.clear();
        }
        for (const auto& prov : world.provinces) {
            if (prov.nation_id < world.nations.size()) {
                world.nations[prov.nation_id].provinces.push_back(prov.id);
            }
        }
        return econ.import_binary(sd.econ_blob.data(), sd.econ_blob.size()) &&
               mil.import_binary(sd.mil_blob.data(), sd.mil_blob.size()) &&
               pm.import_binary(sd.prov_blob.data(), sd.prov_blob.size()) &&
               ai.diplomacy().import_binary(sd.diplomacy_blob.data(), sd.diplomacy_blob.size()) &&
               ai.intelligence().import_binary(sd.intel_blob.data(), sd.intel_blob.size()) &&
               ai.import_binary(sd.ai_blob.data(), sd.ai_blob.size()) &&
               sim.import_binary(sd.sim_blob.data(), sd.sim_blob.size());
    }
};

const char* find_eu_pack_path() noexcept {
    const char* candidates[] = {"data/europa_1908.ifgeo", "../data/europa_1908.ifgeo"};
    for (const char* p : candidates) {
        std::FILE* f = std::fopen(p, "rb");
        if (f != nullptr) {
            std::fclose(f);
            return p;
        }
    }
    return nullptr;
}

std::vector<std::uint8_t> build_legacy_save(
    std::uint32_t version,
    std::uint32_t geopack_crc,
    std::uint16_t prov_count) {
    std::vector<std::uint8_t> pb;
    persistence::BinaryWriter payload(pb);
    payload.write_str("HIST_1914_START_1908");
    payload.write_i32(1914);
    payload.write_u8(static_cast<std::uint8_t>(geo::AdminDetailLevel::Admin1));
    payload.write_i32(1908);
    payload.write_i32(1);
    payload.write_i32(1);
    payload.write_i32(0);
    payload.write_i32(0);
    payload.write_i32(0);
    payload.write_i64(simulation::kSecondsPerDay * 4);
    payload.write_u8(0U);
    payload.write_u16(1U);
    payload.write_u32(geopack_crc);
    payload.write_u64(12ULL);
    payload.write_u64(24ULL);
    payload.write_u64(0xCAFEBABEULL);
    payload.write_u64(0x12345678ULL);

    payload.write_u32(prov_count);
    for (std::uint16_t i = 0; i < prov_count; ++i) {
        payload.write_u16(i);
        payload.write_u32(static_cast<std::uint32_t>(100U + i));
        payload.write_u8(static_cast<std::uint8_t>(i % 3U));
        payload.write_u8(static_cast<std::uint8_t>(geo::BoundaryQuality::VerifiedHistorical));
        payload.write_u8(static_cast<std::uint8_t>(geo::PoliticalStatus::SovereignState));
        payload.write_u8(0U);
    }

    if (version >= 2U) {
        payload.write_u32(2U);
        payload.write_u16(0U);
        payload.write_u16(1U);
        payload.write_u32(1U); // 1 province detail
        payload.write_u16(0U);
        payload.write_u8(0U);
        payload.write_u8(1U); // capital
        payload.write_i32(77); // morale
        payload.write_i32(1);
        payload.write_i32(2);
        payload.write_u8(1U); // railroad
        payload.write_u8(0U); // harbor
        payload.write_u16(0U); // slots
        payload.write_u16(0U); // queue
    }

    const std::uint32_t crc = geo::compute_crc32(pb.data(), pb.size());
    std::vector<std::uint8_t> out_buf;
    persistence::BinaryWriter out(out_buf);
    const char magic[8] = {'I', 'F', 'S', 'A', 'V', '0', '0', '1'};
    out.write_bytes(magic, sizeof(magic));
    out.write_u32(version);
    out.write_u32(crc);
    out.write_u32(0U);
    out.write_bytes(pb.data(), pb.size());
    return out_buf;
}

} // namespace

void test_persistence_full_v3_roundtrip_and_determinism(TestContext& ctx) {
    const char* eu_path = find_eu_pack_path();
    CHECK(ctx, eu_path != nullptr);
    if (eu_path == nullptr) {
        return;
    }

    LiveStack a;
    CHECK(ctx, a.init(eu_path));

    // Mutate every major subsystem before saving.
    a.sim.advance_by_seconds(simulation::kSecondsPerDay * 2);
    a.sim.set_time_scale(7200.0);

    // 1. Economic mutation: tax/modifier on nation 0 province + transfer a province
    std::uint16_t nat0_pid = world::kNoProvince;
    for (const auto& p : a.world.provinces) {
        if (p.nation_id == 0U) {
            nat0_pid = p.id;
            break;
        }
    }
    CHECK(ctx, nat0_pid != world::kNoProvince);
    if (nat0_pid != world::kNoProvince) {
        CHECK(ctx, a.econ.set_province_modifier_pct(nat0_pid, 135));
    }

    // 2. Province building mutation (active construction scheduled in simulation queue)
    if (nat0_pid != world::kNoProvince) {
        std::string reason;
        const core::Error berr = a.pm.start_building(
            0U, nat0_pid, 1U, province::BuildingType::RecruitingOffice, &reason);
        (void)berr;
    }

    // 3. Military mutation: issue a land movement order on the first movable army of nation 0
    bool issued_move = false;
    for (const auto& army : a.mil.armies()) {
        if (!army.is_alive() || army.domain != military::UnitDomain::Land || army.owner_nation != 0U) continue;
        const auto& src_prov = a.world.provinces[army.location_province];
        for (const auto& nb_edge : src_prov.neighbors) {
            const std::uint16_t nb = nb_edge.province_id;
            if (nb < a.world.provinces.size() && a.world.provinces[nb].nation_id == 0U) {
                if (a.mil.issue_move_order(army.id, nb).is_ok()) {
                    issued_move = true;
                    break;
                }
            }
        }
        if (issued_move) break;
    }
    CHECK(ctx, issued_move);

    // 4. Diplomacy mutation: war declaration + non-aggression proposal
    CHECK(ctx, a.ai.diplomacy().declare_war(0U, 1U, true, "prueba persistencia"));
    std::uint32_t prop_id = 0U;
    CHECK(ctx, a.ai.diplomacy().propose_agreement(
        0U, 2U, ai::DiplomaticProposalKind::NonAggression, "pacto persistido", &prop_id));

    // 5. Intelligence mutation: launch espionage op
    std::uint16_t nat1_pid = world::kNoProvince;
    for (const auto& p : a.world.provinces) {
        if (p.nation_id == 1U) {
            nat1_pid = p.id;
            break;
        }
    }
    if (nat1_pid != world::kNoProvince) {
        (void)a.ai.intelligence().launch_espionage_op(0U, 1U, nat1_pid, ai::EspionageOpType::MilitaryRecon);
    }

    // Advance 6h so movements/events/AI/intel are mid-flight, then pause to also test pause flag.
    a.sim.advance_by_seconds(simulation::kSecondsPerHour * 6);
    a.sim.pause();

    geo::ScenarioSaveData sd_a;
    CHECK(ctx, a.export_save(sd_a));
    CHECK(ctx, sd_a.has_full_v3_chunks());

    const std::string test_save_path = "/tmp/iron_front_test_v3.ifsav";
    const std::string test_bak_path = test_save_path + ".bak";
    (void)std::remove(test_save_path.c_str());
    (void)std::remove(test_bak_path.c_str());

    CHECK(ctx, geo::save_scenario_to_file(test_save_path.c_str(), sd_a).is_ok());
    CHECK(ctx, geo::verify_save_file_integrity(test_save_path.c_str()));

    // Snapshot checksums before advancing 'a'.
    const std::uint64_t snap_sim_cs = a.sim.state_checksum();
    const std::uint64_t snap_econ_cs = a.econ.compute_checksum();
    const std::uint64_t snap_mil_cs = a.mil.compute_checksum();
    const std::uint64_t snap_dip_cs = a.ai.diplomacy().compute_checksum();
    const std::uint64_t snap_int_cs = a.ai.intelligence().compute_checksum();
    const std::uint64_t snap_ai_cs = a.ai.compute_checksum();
    const std::uint64_t snap_rng = a.sim.rng().get_state().state;
    const simulation::WorldTime snap_time = a.sim.current_time();
    std::vector<std::uint8_t> snap_pm_bytes;
    CHECK(ctx, a.pm.export_binary(snap_pm_bytes));

    // Completely fresh engine stack (simulates full process close & reopen).
    LiveStack b;
    CHECK(ctx, b.init(eu_path));

    geo::ScenarioSaveData sd_loaded;
    geo::SaveLoadInfo info;
    CHECK(ctx, geo::load_scenario_from_file_with_recovery(test_save_path.c_str(), sd_loaded, info).is_ok());
    CHECK(ctx, !info.used_backup);
    CHECK_EQ(ctx, info.migrated_from_version, 0U);
    CHECK(ctx, sd_loaded.has_full_v3_chunks());

    std::string reason;
    CHECK(ctx, geo::validate_scenario_save(sd_loaded, b.pack.payload_crc32, b.world.provinces.size(), reason));
    CHECK(ctx, b.import_save(sd_loaded));

    // Exact bit-for-bit equality across ALL subsystems right after load.
    CHECK_EQ(ctx, b.sim.current_time(), snap_time);
    CHECK_EQ(ctx, b.sim.is_paused(), true);
    CHECK_NEAR(ctx, b.sim.time_scale(), 7200.0, 0.0001);
    CHECK_EQ(ctx, b.sim.rng().get_state().state, snap_rng);
    CHECK_EQ(ctx, b.sim.state_checksum(), snap_sim_cs);
    CHECK_EQ(ctx, b.econ.compute_checksum(), snap_econ_cs);
    CHECK_EQ(ctx, b.mil.compute_checksum(), snap_mil_cs);
    CHECK_EQ(ctx, b.ai.diplomacy().compute_checksum(), snap_dip_cs);
    CHECK_EQ(ctx, b.ai.intelligence().compute_checksum(), snap_int_cs);
    CHECK_EQ(ctx, b.ai.compute_checksum(), snap_ai_cs);
    CHECK_EQ(ctx, b.ai.diplomacy().relation(0U, 1U).state, ai::DiplomaticState::War);

    std::vector<std::uint8_t> loaded_pm_bytes;
    CHECK(ctx, b.pm.export_binary(loaded_pm_bytes));
    CHECK_EQ(ctx, loaded_pm_bytes.size(), snap_pm_bytes.size());
    CHECK(ctx, std::memcmp(loaded_pm_bytes.data(), snap_pm_bytes.data(), snap_pm_bytes.size()) == 0);

    // Continuation determinism: advance BOTH stacks 3 days in 6h steps and confirm identical evolution.
    a.sim.resume();
    b.sim.resume();
    for (int step = 0; step < 12; ++step) {
        a.sim.advance_by_seconds(simulation::kSecondsPerHour * 6);
        b.sim.advance_by_seconds(simulation::kSecondsPerHour * 6);
    }
    CHECK_EQ(ctx, b.sim.current_time(), a.sim.current_time());
    CHECK_EQ(ctx, b.sim.rng().get_state().state, a.sim.rng().get_state().state);
    CHECK_EQ(ctx, b.sim.state_checksum(), a.sim.state_checksum());
    CHECK_EQ(ctx, b.econ.compute_checksum(), a.econ.compute_checksum());
    CHECK_EQ(ctx, b.mil.compute_checksum(), a.mil.compute_checksum());
    CHECK_EQ(ctx, b.ai.diplomacy().compute_checksum(), a.ai.diplomacy().compute_checksum());
    CHECK_EQ(ctx, b.ai.intelligence().compute_checksum(), a.ai.intelligence().compute_checksum());
    CHECK_EQ(ctx, b.ai.compute_checksum(), a.ai.compute_checksum());

    // Atomic backup rotation & corruption recovery: save B (now A moves to .bak), corrupt primary, recover A!
    geo::ScenarioSaveData sd_b;
    CHECK(ctx, a.export_save(sd_b));
    CHECK(ctx, geo::save_scenario_to_file(test_save_path.c_str(), sd_b).is_ok());
    CHECK(ctx, geo::verify_save_file_integrity(test_bak_path.c_str()));

    // Corrupt primary file with a 1-byte flip.
    {
        std::FILE* f = std::fopen(test_save_path.c_str(), "r+b");
        CHECK(ctx, f != nullptr);
        if (f != nullptr) {
            CHECK(ctx, std::fseek(f, -5, SEEK_END) == 0);
            int byte = std::fgetc(f);
            CHECK(ctx, byte != EOF);
            CHECK(ctx, std::fseek(f, -5, SEEK_END) == 0);
            const unsigned char flipped = static_cast<unsigned char>(byte ^ 0xFF);
            CHECK(ctx, std::fwrite(&flipped, 1U, 1U, f) == 1U);
            std::fclose(f);
        }
    }
    CHECK(ctx, !geo::verify_save_file_integrity(test_save_path.c_str()));

    geo::ScenarioSaveData sd_recovered;
    geo::SaveLoadInfo rec_info;
    CHECK(ctx, geo::load_scenario_from_file_with_recovery(test_save_path.c_str(), sd_recovered, rec_info).is_ok());
    CHECK(ctx, rec_info.used_backup);
    CHECK_EQ(ctx, sd_recovered.current_world_time, snap_time);
    CHECK_EQ(ctx, sd_recovered.sim_state_checksum, snap_sim_cs);

    (void)std::remove(test_save_path.c_str());
    (void)std::remove(test_bak_path.c_str());
}

void test_persistence_migrations_validation_and_unknown_chunks(TestContext& ctx) {
    // 1. Legacy v1 -> v3 migration
    const std::vector<std::uint8_t> v1_bytes = build_legacy_save(1U, 0xAABBCCDDU, 3U);
    geo::ScenarioSaveData d1;
    CHECK(ctx, geo::load_scenario_from_memory(v1_bytes.data(), v1_bytes.size(), d1).is_ok());
    CHECK_EQ(ctx, d1.version, geo::kScenarioSaveCurrentVersion);
    CHECK_EQ(ctx, d1.migrated_from_version, 1U);
    CHECK(ctx, !d1.has_full_v3_chunks());
    CHECK_EQ(ctx, d1.provinces.size(), static_cast<std::size_t>(3U));
    CHECK_EQ(ctx, d1.geopack_crc32, 0xAABBCCDDU);

    // 2. Legacy v2 -> v3 migration (preserves nation capitals + province details)
    const std::vector<std::uint8_t> v2_bytes = build_legacy_save(2U, 0xAABBCCDDU, 3U);
    geo::ScenarioSaveData d2;
    CHECK(ctx, geo::load_scenario_from_memory(v2_bytes.data(), v2_bytes.size(), d2).is_ok());
    CHECK_EQ(ctx, d2.version, geo::kScenarioSaveCurrentVersion);
    CHECK_EQ(ctx, d2.migrated_from_version, 2U);
    CHECK(ctx, !d2.has_full_v3_chunks());
    CHECK_EQ(ctx, d2.nation_capitals.size(), static_cast<std::size_t>(2U));
    CHECK_EQ(ctx, d2.province_details.size(), static_cast<std::size_t>(1U));
    CHECK_EQ(ctx, d2.province_details[0].morale, 77);
    CHECK(ctx, d2.province_details[0].has_railroad);

    // 3. Unknown future chunk tag must be safely skipped (with recalculated CRC32).
    std::vector<std::uint8_t> v3_bytes;
    CHECK(ctx, geo::save_scenario_to_memory(d2, v3_bytes).is_ok());
    // Append unknown chunk "FUT1" with 4 bytes payload, then recompute header CRC32.
    std::vector<std::uint8_t> extra_buf;
    persistence::BinaryWriter extra(extra_buf);
    extra.write_u32(0x31545546U); // "FUT1"
    extra.write_u32(4U);
    extra.write_u32(0xDEADBEEFU);
    v3_bytes.insert(v3_bytes.end(), extra_buf.begin(), extra_buf.end());
    const std::uint32_t new_crc = geo::compute_crc32(v3_bytes.data() + 20U, v3_bytes.size() - 20U);
    v3_bytes[12] = static_cast<std::uint8_t>(new_crc & 0xFFU);
    v3_bytes[13] = static_cast<std::uint8_t>((new_crc >> 8U) & 0xFFU);
    v3_bytes[14] = static_cast<std::uint8_t>((new_crc >> 16U) & 0xFFU);
    v3_bytes[15] = static_cast<std::uint8_t>((new_crc >> 24U) & 0xFFU);

    geo::ScenarioSaveData d3;
    CHECK(ctx, geo::load_scenario_from_memory(v3_bytes.data(), v3_bytes.size(), d3).is_ok());
    CHECK_EQ(ctx, d3.unknown_chunks_skipped, 1U);

    // 4. Reject bad magic, truncated buffer, bad CRC, and incompatible validation.
    std::vector<std::uint8_t> bad_magic = v3_bytes;
    bad_magic[0] = 'X';
    CHECK(ctx, !geo::load_scenario_from_memory(bad_magic.data(), bad_magic.size(), d3).is_ok());
    CHECK(ctx, !geo::load_scenario_from_memory(v3_bytes.data(), 12U, d3).is_ok());

    std::string reason;
    CHECK(ctx, !geo::validate_scenario_save(d2, 0x11111111U, 3U, reason));
    CHECK(ctx, !geo::validate_scenario_save(d2, 0xAABBCCDDU, 99U, reason));
    d2.current_world_time = -10;
    CHECK(ctx, !geo::validate_scenario_save(d2, 0xAABBCCDDU, 3U, reason));
}

} // namespace engine::tests
