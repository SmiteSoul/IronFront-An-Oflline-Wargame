#include "engine/economy/world_market.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "engine/ai/diplomacy_system.hpp"
#include "engine/logging/logger.hpp"
#include "engine/persistence/binary_codec.hpp"
#include "engine/platform/platform.hpp"
#include "engine/province/province_manager.hpp"
#include "engine/simulation/simulation_state.hpp"
#include "engine/world/world_types.hpp"

namespace engine::economy {

namespace {

constexpr std::uint32_t kMarketBinaryMagic = 0x31544B4DU; // "MKT1"
constexpr std::uint32_t kMarketSchemaVersion = 8U;       // v8: Comercio bilateral + automatización IA + Outmap autónomo + caché rutas
constexpr std::uint32_t kLegacySchemaV7 = 7U;
constexpr std::uint32_t kLegacySchemaV6 = 6U;

std::int64_t clamp_i64(std::int64_t v, std::int64_t lo, std::int64_t hi) noexcept {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

std::int32_t clamp_i32(std::int32_t v, std::int32_t lo, std::int32_t hi) noexcept {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

void copy_cstr(char* dst, std::size_t dst_sz, const char* src) noexcept {
    if (dst == nullptr || dst_sz == 0U) return;
    if (src == nullptr) {
        dst[0] = '\0';
        return;
    }
    std::snprintf(dst, dst_sz, "%s", src);
}

std::size_t res_to_idx(ResourceId r) noexcept {
    return static_cast<std::size_t>(r);
}

std::string fold_es_lower(const char* src) {
    std::string out;
    if (src == nullptr) return out;
    for (std::size_t i = 0; src[i] != '\0'; ++i) {
        const auto c = static_cast<unsigned char>(src[i]);
        if (c == 0xC3U && src[i + 1] != '\0') {
            const auto c2 = static_cast<unsigned char>(src[i + 1]);
            ++i;
            if (c2 == 0xA1U || c2 == 0x81U) { out.push_back('a'); continue; }
            if (c2 == 0xA9U || c2 == 0x89U) { out.push_back('e'); continue; }
            if (c2 == 0xADU || c2 == 0x8DU) { out.push_back('i'); continue; }
            if (c2 == 0xB3U || c2 == 0x93U) { out.push_back('o'); continue; }
            if (c2 == 0xBAU || c2 == 0x9AU || c2 == 0xBCU || c2 == 0x9CU) { out.push_back('u'); continue; }
            if (c2 == 0xB1U || c2 == 0x91U) { out.push_back('n'); continue; }
        }
        if (c >= 'A' && c <= 'Z') {
            out.push_back(static_cast<char>(c - 'A' + 'a'));
        } else if (c < 0x80U) {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

bool folded_contains(const std::string& hay_folded, const char* needle) {
    if (needle == nullptr || needle[0] == '\0') return false;
    const std::string nd = fold_es_lower(needle);
    return !nd.empty() && hay_folded.find(nd) != std::string::npos;
}

bool match_overlord_folded(const std::string& actor_folded, const char* overlord_raw) {
    if (overlord_raw == nullptr || overlord_raw[0] == '\0') return false;
    const std::string ov = fold_es_lower(overlord_raw);
    if (ov.empty()) return false;
    if (actor_folded.find(ov) != std::string::npos) return true;
    if (ov.find("reino unido") != std::string::npos || ov.find("britan") != std::string::npos) {
        return actor_folded.find("reino unido") != std::string::npos || actor_folded.find("britan") != std::string::npos;
    }
    if (ov.find("franc") != std::string::npos) return actor_folded.find("franc") != std::string::npos;
    if (ov.find("aleman") != std::string::npos) return actor_folded.find("aleman") != std::string::npos;
    if (ov.find("paises bajos") != std::string::npos || ov.find("neerland") != std::string::npos || ov.find("holand") != std::string::npos) {
        return actor_folded.find("paises bajos") != std::string::npos ||
               actor_folded.find("neerland") != std::string::npos ||
               actor_folded.find("holand") != std::string::npos;
    }
    if (ov.find("belg") != std::string::npos) return actor_folded.find("belg") != std::string::npos;
    if (ov.find("portug") != std::string::npos) return actor_folded.find("portug") != std::string::npos;
    if (ov.find("ital") != std::string::npos) return actor_folded.find("ital") != std::string::npos;
    if (ov.find("espan") != std::string::npos) return actor_folded.find("espan") != std::string::npos;
    if (ov.find("rus") != std::string::npos) {
        return actor_folded.find("rusia") != std::string::npos || actor_folded.find("ruso") != std::string::npos;
    }
    if (ov.find("otoman") != std::string::npos) return actor_folded.find("otoman") != std::string::npos;
    if (ov.find("estados unidos") != std::string::npos) return actor_folded.find("estados unidos") != std::string::npos;
    if (ov.find("japon") != std::string::npos) return actor_folded.find("japon") != std::string::npos;
    return false;
}

void write_bundle(persistence::BinaryWriter& w, const ResourceBundle& b) {
    for (std::size_t r = 0; r < kResourceCount; ++r) {
        w.write_i64(b.amounts[r]);
    }
}

bool read_bundle(persistence::BinaryReader& r, ResourceBundle& b) {
    for (std::size_t i = 0; i < kResourceCount; ++i) {
        if (!r.read_i64(b.amounts[i])) return false;
        if (b.amounts[i] < 0) b.amounts[i] = 0;
    }
    return true;
}

void mix_bundle(std::uint64_t& h, const ResourceBundle& b) noexcept {
    for (std::size_t r = 0; r < kResourceCount; ++r) {
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(b.amounts[r]));
    }
}

void set_reason(
    TradeRejectReason code,
    const char* msg_es,
    TradeRejectReason* out_code,
    char* out_msg,
    std::size_t out_sz) noexcept {
    if (out_code != nullptr) *out_code = code;
    if (out_msg != nullptr && out_sz > 0U) {
        copy_cstr(out_msg, out_sz, (msg_es != nullptr) ? msg_es : trade_reject_reason_es(code));
    }
}

} // namespace

void WorldMarket::reset() noexcept {
    initialized_ = false;
    econ_ = nullptr;
    if (sim_ != nullptr) {
        sim_->scheduler().unregister_subsystem(kMarketSubsystemId);
    }
    sim_ = nullptr;
    diplo_ = nullptr;
    diplo_mut_ = nullptr;
    world_ = nullptr;
    provinces_ = nullptr;
    ai_pred_ = nullptr;
    ai_pred_ctx_ = nullptr;
    onmap_nation_count_ = 0;
    for (auto& s : onmap_names_) s.clear();
    onmap_ai_fallback_.fill(false);
    eliminated_onmap_.fill(false);
    for (auto& dp : dh_policies_) dp = DarkestHourTradePolicy::make_default(false);
    outmap_nations_.clear();
    for (auto& row : manual_embargo_onmap_) row.fill(false);
    for (auto& row : manual_embargo_to_outmap_) row.fill(false);
    for (auto& row : restriction_onmap_) row.fill(false);
    for (auto& row : restriction_to_outmap_) row.fill(false);
    for (auto& row : blockade_onmap_) row.fill(false);
    for (auto& row : blockade_to_outmap_) row.fill(false);
    agreements_.clear();
    spot_offers_.clear();
    next_agreement_id_ = 1ULL;
    next_spot_offer_id_ = 1ULL;
    next_delivery_id_ = 1ULL;
    next_cycle_number_ = 1ULL;
    last_applied_cycle_ = 0ULL;
    delivery_log_.fill(TradeDeliveryRecord{});
    delivery_head_ = 0;
    delivery_count_ = 0;
    decision_log_.fill(TradeDecisionRecord{});
    decision_head_ = 0;
    decision_count_ = 0;
    alerts_.fill(MarketAlert{});
    alert_head_ = 0;
    alert_count_ = 0;
    last_auto_trade_day_.fill(-1LL);
    pair_stats_.clear();
    route_cache_dirty_ = true;
    cached_has_port_.fill(false);
    cached_harbor_levels_.fill(0);
    cached_rail_bonus_.fill(0);
    for (auto& row : cached_direct_border_) row.fill(false);
    for (auto& row : cached_transit_corridor_) row.fill(false);
    diagnostics_ = MarketDiagnostics{};
}

void WorldMarket::resolve_outmap_overlords() noexcept {
    std::array<std::string, kMaxMarketOnMapNations> onmap_folded;
    for (std::size_t n = 0; n < onmap_nation_count_; ++n) {
        onmap_folded[n] = fold_es_lower(onmap_names_[n].c_str());
    }

    for (OutmapNation& om : outmap_nations_) {
        if (!om.active || config_.all_outmap_independent ||
            om.status == OutmapPoliticalStatus::Sovereign || om.overlord_name_es[0] == '\0') {
            om.overlord_actor_id = kInvalidTraderActorId;
            om.overlord_efficiency_bonus_pct = 0;
            om.overlord_fee_discount_pct = 0;
            continue;
        }

        std::uint16_t resolved = kInvalidTraderActorId;
        for (std::size_t n = 0; n < onmap_nation_count_; ++n) {
            if (match_overlord_folded(onmap_folded[n], om.overlord_name_es)) {
                resolved = static_cast<std::uint16_t>(n);
                break;
            }
        }
        if (resolved == kInvalidTraderActorId) {
            for (const OutmapNation& other : outmap_nations_) {
                if (!other.active || other.actor_id == om.actor_id) continue;
                if (match_overlord_folded(fold_es_lower(other.name_es), om.overlord_name_es)) {
                    resolved = other.actor_id;
                    break;
                }
            }
        }

        om.overlord_actor_id = resolved;
        if (om.status == OutmapPoliticalStatus::Colony) {
            om.overlord_efficiency_bonus_pct = 24;
            om.overlord_fee_discount_pct = 4;
        } else if (om.status == OutmapPoliticalStatus::Protectorate) {
            om.overlord_efficiency_bonus_pct = 18;
            om.overlord_fee_discount_pct = 3;
        } else if (om.status == OutmapPoliticalStatus::Dominion) {
            om.overlord_efficiency_bonus_pct = 15;
            om.overlord_fee_discount_pct = 3;
        }
    }
}

std::uint16_t WorldMarket::root_onmap_overlord(std::uint16_t actor_id) const noexcept {
    if (actor_id < onmap_nation_count_) return actor_id;
    std::uint16_t cur = actor_id;
    for (int hop = 0; hop < 3; ++hop) {
        if (cur < onmap_nation_count_) return cur;
        if (!is_outmap_actor(cur)) return kInvalidTraderActorId;
        const OutmapNation* om = outmap_nation_by_actor(cur);
        if (om == nullptr || !om->active || om->overlord_actor_id == kInvalidTraderActorId) {
            return kInvalidTraderActorId;
        }
        cur = om->overlord_actor_id;
    }
    return (cur < onmap_nation_count_) ? cur : kInvalidTraderActorId;
}

void WorldMarket::init_default_outmap_nations() noexcept {
    outmap_nations_.clear();
    if (!config_.enable_outmap_nations) {
        return;
    }

    struct PresetOutmap {
        const char* name_es;
        const char* collision_key;
        const char* region_es;
        OutmapPoliticalStatus status;
        const char* overlord_es;
        ResourceId specialty;
        std::int64_t money;
        std::int64_t daily_income;
        std::int32_t tariff_pct;
        std::array<std::int64_t, kTradableResourceCount> stock;
        std::array<std::int64_t, kTradableResourceCount> prod;
        std::array<std::int64_t, kTradableResourceCount> cons;
    };

    // Catálogo histórico mundial de enero de 1908 fuera del mapa europeo.
    // Orden de recursos: [Grano, Pesca, Madera, Hierro, Carbón, Petróleo, Gas].
    static constexpr PresetOutmap kPresets[] = {
        {"Estados Unidos", "estados unidos", "Norteamérica", OutmapPoliticalStatus::Sovereign, "", ResourceId::Oil,
         58000, 165, 2, {560, 180, 440, 420, 480, 520, 400}, {40, 14, 30, 32, 34, 42, 32}, {22, 16, 20, 22, 26, 16, 14}},
        {"Canadá", "canada", "Norteamérica", OutmapPoliticalStatus::Dominion, "Reino Unido", ResourceId::Wood,
         26000, 95, 2, {380, 320, 600, 160, 160, 85, 110}, {28, 24, 48, 12, 12, 6, 9}, {16, 10, 14, 14, 16, 12, 10}},
        {"Terranova", "terranova", "Norteamérica", OutmapPoliticalStatus::Dominion, "Reino Unido", ResourceId::Fish,
         9500, 45, 2, {90, 420, 220, 180, 60, 40, 40}, {6, 36, 16, 15, 4, 2, 2}, {12, 10, 10, 8, 10, 7, 6}},
        {"México", "mexico", "Norteamérica", OutmapPoliticalStatus::Sovereign, "", ResourceId::Oil,
         24000, 90, 3, {240, 140, 190, 180, 110, 440, 320}, {18, 10, 14, 15, 8, 38, 28}, {18, 11, 13, 13, 14, 10, 9}},
        {"República de Cuba", "cuba", "Caribe", OutmapPoliticalStatus::Protectorate, "Estados Unidos", ResourceId::Grain,
         12000, 55, 3, {310, 160, 150, 110, 40, 45, 35}, {25, 12, 11, 8, 2, 3, 2}, {12, 8, 10, 9, 10, 7, 6}},
        {"República de Panamá", "panama", "Centroamérica", OutmapPoliticalStatus::Protectorate, "Estados Unidos", ResourceId::Fish,
         11000, 60, 2, {110, 210, 190, 45, 40, 45, 40}, {8, 17, 15, 3, 2, 3, 2}, {10, 8, 9, 8, 9, 8, 6}},
        {"Guatemala", "guatemala", "Centroamérica", OutmapPoliticalStatus::Sovereign, "", ResourceId::Grain,
         8500, 42, 3, {240, 110, 220, 45, 35, 65, 45}, {20, 8, 18, 3, 2, 5, 3}, {11, 7, 9, 7, 8, 6, 5}},
        {"Honduras y El Salvador", "honduras", "Centroamérica", OutmapPoliticalStatus::Sovereign, "", ResourceId::Wood,
         8000, 40, 3, {210, 120, 260, 50, 30, 35, 30}, {17, 9, 21, 4, 2, 2, 2}, {11, 7, 9, 7, 8, 6, 5}},
        {"Nicaragua y Costa Rica", "nicaragua", "Centroamérica", OutmapPoliticalStatus::Sovereign, "", ResourceId::Wood,
         8500, 42, 3, {200, 140, 280, 45, 30, 35, 30}, {16, 11, 22, 3, 2, 2, 2}, {10, 7, 9, 7, 8, 6, 5}},
        {"Haití", "haiti", "Caribe", OutmapPoliticalStatus::Sovereign, "", ResourceId::Grain,
         6800, 35, 4, {190, 130, 170, 35, 25, 25, 20}, {15, 10, 13, 2, 1, 1, 1}, {10, 7, 8, 6, 7, 5, 4}},
        {"República Dominicana", "dominicana", "Caribe", OutmapPoliticalStatus::Protectorate, "Estados Unidos", ResourceId::Grain,
         7200, 38, 3, {210, 130, 180, 45, 25, 25, 20}, {17, 10, 14, 3, 1, 1, 1}, {10, 7, 8, 6, 7, 5, 4}},
        {"Indias Occ. Británicas", "trinidad", "Caribe", OutmapPoliticalStatus::Colony, "Reino Unido", ResourceId::Oil,
         13500, 58, 3, {130, 180, 140, 50, 40, 260, 190}, {10, 14, 10, 3, 2, 24, 17}, {10, 8, 9, 8, 9, 6, 5}},
        {"Venezuela", "venezuela", "Sudamérica", OutmapPoliticalStatus::Sovereign, "", ResourceId::Oil,
         19500, 82, 3, {140, 130, 170, 110, 50, 540, 410}, {10, 9, 13, 8, 3, 48, 36}, {14, 9, 11, 10, 11, 8, 7}},
        {"Colombia", "colombia", "Sudamérica", OutmapPoliticalStatus::Sovereign, "", ResourceId::Oil,
         15000, 68, 3, {210, 120, 220, 85, 160, 260, 180}, {16, 9, 18, 6, 13, 22, 15}, {14, 9, 11, 10, 11, 8, 7}},
        {"Ecuador", "ecuador", "Sudamérica", OutmapPoliticalStatus::Sovereign, "", ResourceId::Oil,
         10500, 50, 3, {170, 150, 190, 50, 35, 190, 130}, {13, 12, 15, 3, 2, 16, 11}, {11, 8, 9, 8, 8, 6, 5}},
        {"Perú", "peru", "Sudamérica", OutmapPoliticalStatus::Sovereign, "", ResourceId::Oil,
         16500, 72, 3, {180, 240, 150, 210, 85, 290, 200}, {14, 20, 11, 17, 6, 25, 17}, {13, 10, 11, 11, 10, 8, 7}},
        {"Bolivia", "bolivia", "Sudamérica", OutmapPoliticalStatus::Sovereign, "", ResourceId::Iron,
         12500, 56, 3, {140, 50, 180, 290, 55, 110, 95}, {10, 3, 14, 25, 4, 8, 7}, {11, 7, 10, 10, 9, 7, 6}},
        {"Brasil", "brasil", "Sudamérica", OutmapPoliticalStatus::Sovereign, "", ResourceId::Wood,
         26000, 100, 3, {280, 190, 540, 340, 110, 160, 120}, {22, 15, 44, 29, 8, 12, 9}, {18, 13, 14, 14, 15, 12, 10}},
        {"Paraguay", "paraguay", "Sudamérica", OutmapPoliticalStatus::Sovereign, "", ResourceId::Wood,
         8200, 38, 3, {220, 70, 290, 45, 30, 30, 25}, {18, 5, 24, 3, 2, 2, 1}, {10, 6, 9, 7, 7, 6, 5}},
        {"Uruguay", "uruguay", "Sudamérica", OutmapPoliticalStatus::Sovereign, "", ResourceId::Grain,
         13500, 58, 2, {340, 190, 100, 50, 40, 40, 35}, {28, 15, 7, 3, 2, 2, 2}, {12, 8, 10, 9, 10, 8, 7}},
        {"Argentina", "argentina", "Sudamérica", OutmapPoliticalStatus::Sovereign, "", ResourceId::Grain,
         25000, 95, 2, {640, 280, 170, 85, 70, 150, 110}, {54, 22, 12, 6, 5, 12, 9}, {16, 10, 15, 13, 14, 10, 9}},
        {"Chile", "chile", "Sudamérica", OutmapPoliticalStatus::Sovereign, "", ResourceId::Iron,
         18500, 78, 2, {160, 290, 180, 410, 220, 60, 55}, {12, 24, 14, 35, 18, 4, 4}, {13, 10, 11, 12, 12, 9, 8}},
        {"Surinam y Guayanas", "surinam", "Sudamérica", OutmapPoliticalStatus::Colony, "Países Bajos", ResourceId::Wood,
         10500, 46, 3, {120, 130, 320, 160, 35, 130, 95}, {9, 10, 26, 13, 2, 11, 8}, {9, 7, 8, 7, 8, 6, 5}},
        {"Persia (Irán)", "persia", "Oriente Medio", OutmapPoliticalStatus::Sovereign, "", ResourceId::Oil,
         29000, 108, 3, {130, 110, 85, 80, 70, 620, 480}, {9, 8, 6, 5, 5, 56, 44}, {18, 11, 13, 12, 10, 10, 8}},
        {"Omán y Golfo Pérsico", "oman", "Oriente Medio", OutmapPoliticalStatus::Protectorate, "Reino Unido", ResourceId::Oil,
         14000, 62, 3, {75, 190, 50, 45, 35, 310, 240}, {5, 15, 3, 3, 2, 28, 21}, {10, 8, 9, 8, 8, 6, 5}},
        {"Emirato de Néyed (Arabia)", "neyed", "Oriente Medio", OutmapPoliticalStatus::Sovereign, "", ResourceId::Oil,
         11000, 48, 4, {80, 60, 45, 40, 35, 220, 160}, {6, 4, 3, 2, 2, 19, 14}, {10, 6, 8, 7, 7, 6, 5}},
        {"Emirato de Afganistán", "afganistan", "Asia Central", OutmapPoliticalStatus::Protectorate, "Reino Unido", ResourceId::Coal,
         9500, 44, 4, {160, 30, 95, 130, 170, 55, 85}, {12, 1, 7, 10, 14, 4, 7}, {11, 4, 8, 8, 9, 6, 5}},
        {"Bujará y Turquestán", "bujara", "Asia Central", OutmapPoliticalStatus::Protectorate, "Imperio ruso", ResourceId::Gas,
         13500, 58, 3, {220, 45, 90, 120, 160, 140, 340}, {18, 2, 6, 9, 13, 12, 30}, {12, 5, 9, 9, 10, 8, 8}},
        {"Imperio de Etiopía", "etiopia", "África Oriental", OutmapPoliticalStatus::Sovereign, "", ResourceId::Grain,
         10500, 48, 4, {310, 40, 180, 95, 50, 45, 40}, {26, 2, 14, 7, 3, 3, 2}, {12, 4, 9, 8, 8, 6, 5}},
        {"República de Liberia", "liberia", "África Occidental", OutmapPoliticalStatus::Sovereign, "", ResourceId::Wood,
         7200, 36, 3, {120, 120, 260, 190, 30, 30, 25}, {9, 9, 21, 16, 2, 2, 1}, {9, 7, 8, 7, 7, 5, 4}},
        {"Unión Sudafricana", "sudafrica", "África Austral", OutmapPoliticalStatus::Dominion, "Reino Unido", ResourceId::Coal,
         25000, 96, 2, {270, 180, 140, 340, 460, 60, 80}, {22, 14, 10, 29, 40, 4, 6}, {15, 10, 13, 14, 15, 11, 9}},
        {"Nigeria y Áfr. Occ. Brit.", "nigeria", "África Occidental", OutmapPoliticalStatus::Colony, "Reino Unido", ResourceId::Oil,
         16500, 72, 3, {210, 160, 280, 110, 120, 280, 210}, {16, 12, 23, 8, 9, 24, 18}, {13, 9, 10, 10, 10, 8, 7}},
        {"África Oriental Británica", "kenia", "África Oriental", OutmapPoliticalStatus::Protectorate, "Reino Unido", ResourceId::Grain,
         12500, 54, 3, {290, 130, 220, 75, 45, 50, 45}, {24, 10, 18, 5, 3, 4, 3}, {12, 8, 10, 8, 8, 6, 5}},
        {"Rodesia y Nyasaland", "rodesia", "África Austral", OutmapPoliticalStatus::Colony, "Reino Unido", ResourceId::Iron,
         14000, 60, 3, {170, 45, 180, 320, 260, 40, 40}, {13, 2, 14, 27, 22, 2, 2}, {11, 5, 10, 10, 10, 7, 6}},
        {"África Occ. Francesa", "aof", "África Occidental", OutmapPoliticalStatus::Colony, "República francesa", ResourceId::Grain,
         14500, 64, 3, {320, 210, 240, 130, 50, 50, 45}, {27, 17, 19, 10, 3, 3, 3}, {13, 9, 10, 9, 9, 7, 6}},
        {"África Ec. Francesa", "aef", "África Central", OutmapPoliticalStatus::Colony, "República francesa", ResourceId::Wood,
         12000, 52, 3, {140, 110, 380, 90, 40, 170, 120}, {11, 8, 32, 7, 2, 14, 10}, {10, 7, 9, 8, 8, 6, 5}},
        {"Madagascar Francés", "madagascar", "Océano Índico", OutmapPoliticalStatus::Colony, "República francesa", ResourceId::Wood,
         10500, 46, 3, {210, 180, 310, 90, 65, 35, 30}, {17, 14, 25, 7, 5, 2, 2}, {10, 8, 9, 8, 8, 6, 5}},
        {"África Oriental Alemana", "tanganica", "África Oriental", OutmapPoliticalStatus::Colony, "Imperio alemán", ResourceId::Grain,
         12500, 54, 3, {290, 140, 250, 95, 50, 40, 45}, {24, 11, 20, 7, 3, 3, 3}, {12, 8, 10, 9, 9, 7, 6}},
        {"Camerún y Togo Alemanes", "camerun", "África Occidental", OutmapPoliticalStatus::Colony, "Imperio alemán", ResourceId::Wood,
         11500, 50, 3, {160, 130, 340, 75, 40, 120, 90}, {12, 10, 28, 5, 2, 10, 7}, {10, 7, 9, 8, 8, 6, 5}},
        {"Áfr. Sudoeste Alemana", "namibia", "África Austral", OutmapPoliticalStatus::Colony, "Imperio alemán", ResourceId::Iron,
         10500, 48, 3, {95, 200, 80, 260, 50, 45, 40}, {7, 16, 6, 22, 3, 3, 3}, {10, 8, 9, 8, 8, 6, 5}},
        {"Congo Belga", "congo", "África Central", OutmapPoliticalStatus::Colony, "Reino de Bélgica", ResourceId::Iron,
         18500, 78, 3, {150, 85, 420, 390, 80, 75, 65}, {11, 6, 35, 34, 6, 6, 5}, {13, 8, 10, 11, 10, 8, 7}},
        {"Angola Portuguesa", "angola", "África Austral", OutmapPoliticalStatus::Colony, "Reino de Portugal", ResourceId::Oil,
         12000, 52, 3, {150, 170, 220, 110, 45, 190, 135}, {11, 13, 18, 9, 3, 16, 11}, {10, 8, 9, 8, 8, 6, 5}},
        {"Mozambique Portugués", "mozambique", "África Austral", OutmapPoliticalStatus::Colony, "Reino de Portugal", ResourceId::Coal,
         11500, 50, 3, {180, 170, 210, 90, 230, 55, 85}, {14, 13, 17, 7, 19, 4, 7}, {10, 8, 9, 8, 9, 6, 5}},
        {"Eritrea y Somalia Ital.", "eritrea", "Cuerno de África", OutmapPoliticalStatus::Colony, "Reino de Italia", ResourceId::Fish,
         8500, 40, 3, {130, 230, 90, 65, 35, 45, 40}, {10, 19, 7, 5, 2, 3, 3}, {9, 7, 8, 7, 7, 6, 5}},
        {"Guinea y Sahara Español", "guinea espanola", "África Occidental", OutmapPoliticalStatus::Colony, "Reino de España", ResourceId::Wood,
         8000, 38, 3, {110, 170, 260, 55, 30, 75, 55}, {8, 14, 21, 4, 2, 6, 4}, {9, 7, 8, 7, 7, 5, 4}},
        {"Raj Británico (India)", "india", "Asia del Sur", OutmapPoliticalStatus::Colony, "Reino Unido", ResourceId::Grain,
         34000, 120, 3, {560, 210, 360, 240, 380, 110, 95}, {44, 16, 26, 19, 32, 8, 7}, {24, 14, 20, 15, 18, 12, 10}},
        {"Birmania Británica", "birmania", "Sudeste Asiático", OutmapPoliticalStatus::Colony, "Reino Unido", ResourceId::Oil,
         17000, 74, 3, {280, 150, 310, 80, 70, 340, 250}, {22, 12, 25, 6, 5, 30, 22}, {13, 9, 10, 9, 10, 8, 7}},
        {"Malasia Británica y Ceilán", "malasia", "Sudeste Asiático", OutmapPoliticalStatus::Colony, "Reino Unido", ResourceId::Iron,
         18000, 78, 2, {160, 220, 340, 310, 90, 95, 80}, {12, 18, 28, 26, 7, 7, 6}, {13, 9, 10, 10, 10, 8, 7}},
        {"Borneo Británico (Sarawak)", "borneo", "Sudeste Asiático", OutmapPoliticalStatus::Protectorate, "Reino Unido", ResourceId::Oil,
         14000, 60, 3, {100, 140, 260, 65, 80, 290, 220}, {7, 11, 21, 5, 6, 25, 19}, {10, 7, 9, 8, 8, 6, 5}},
        {"Indias Or. Neerlandesas", "indias orientales", "Sudeste Asiático", OutmapPoliticalStatus::Colony, "Países Bajos", ResourceId::Oil,
         28000, 105, 3, {250, 210, 350, 130, 170, 520, 390}, {20, 16, 28, 10, 14, 46, 34}, {15, 11, 13, 12, 12, 10, 8}},
        {"Indochina Francesa", "indochina", "Sudeste Asiático", OutmapPoliticalStatus::Colony, "República francesa", ResourceId::Coal,
         19000, 80, 3, {360, 210, 290, 120, 340, 60, 55}, {30, 17, 24, 9, 28, 4, 4}, {14, 10, 11, 10, 11, 9, 7}},
        {"Reino de Siam (Tailandia)", "siam", "Sudeste Asiático", OutmapPoliticalStatus::Sovereign, "", ResourceId::Grain,
         14500, 62, 3, {360, 180, 280, 75, 50, 55, 50}, {30, 14, 23, 5, 3, 4, 4}, {12, 9, 10, 8, 9, 7, 6}},
        {"Imperio Qing (China)", "china", "Asia Oriental", OutmapPoliticalStatus::Sovereign, "", ResourceId::Coal,
         31000, 110, 3, {460, 210, 260, 210, 540, 95, 120}, {36, 16, 19, 17, 46, 7, 9}, {24, 16, 18, 15, 20, 12, 10}},
        {"Imperio del Japón", "japon", "Asia Oriental", OutmapPoliticalStatus::Sovereign, "", ResourceId::Fish,
         34000, 120, 3, {180, 500, 220, 140, 310, 85, 75}, {12, 42, 17, 11, 25, 6, 5}, {20, 15, 18, 16, 20, 14, 12}},
        {"Imperio de Corea", "corea", "Asia Oriental", OutmapPoliticalStatus::Protectorate, "Imperio del Japón", ResourceId::Coal,
         11500, 52, 3, {190, 240, 160, 180, 230, 40, 35}, {15, 19, 12, 15, 19, 2, 2}, {12, 9, 10, 9, 10, 7, 6}},
        {"Filipinas (EE.UU.)", "filipinas", "Sudeste Asiático", OutmapPoliticalStatus::Colony, "Estados Unidos", ResourceId::Wood,
         14000, 60, 3, {230, 260, 310, 120, 65, 50, 45}, {18, 21, 25, 9, 5, 3, 3}, {12, 9, 10, 9, 9, 7, 6}},
        {"Australia", "australia", "Oceanía", OutmapPoliticalStatus::Dominion, "Reino Unido", ResourceId::Coal,
         26000, 98, 2, {420, 200, 210, 280, 390, 70, 90}, {34, 16, 16, 24, 33, 5, 7}, {15, 10, 12, 13, 14, 10, 9}},
        {"Nueva Zelanda", "nueva zelanda", "Oceanía", OutmapPoliticalStatus::Dominion, "Reino Unido", ResourceId::Grain,
         16000, 66, 2, {340, 260, 260, 80, 140, 50, 55}, {28, 21, 21, 6, 11, 3, 4}, {11, 8, 9, 8, 9, 7, 6}},
        {"Pacífico y Nueva Guinea", "nueva guinea", "Oceanía", OutmapPoliticalStatus::Colony, "Imperio alemán", ResourceId::Wood,
         9500, 42, 3, {120, 210, 310, 95, 45, 70, 55}, {9, 17, 26, 7, 3, 5, 4}, {9, 7, 8, 7, 7, 6, 5}},
    };

    std::array<std::string, kMaxMarketOnMapNations> onmap_folded;
    for (std::size_t n = 0; n < onmap_nation_count_; ++n) {
        onmap_folded[n] = fold_es_lower(onmap_names_[n].c_str());
    }

    outmap_nations_.reserve(kMaxOutmapNations);
    for (const PresetOutmap& pre : kPresets) {
        if (outmap_nations_.size() >= kMaxOutmapNations) break;
        bool on_map_duplicate = false;
        for (std::size_t n = 0; n < onmap_nation_count_; ++n) {
            if (folded_contains(onmap_folded[n], pre.collision_key) ||
                folded_contains(onmap_folded[n], pre.name_es)) {
                on_map_duplicate = true;
                break;
            }
        }
        if (on_map_duplicate) continue;

        OutmapNation om;
        om.actor_id = static_cast<std::uint16_t>(kOutmapActorBaseId + outmap_nations_.size());
        om.active = true;
        om.ai_controlled = true;
        om.fiscal_crisis = false;
        copy_cstr(om.name_es, sizeof(om.name_es), pre.name_es);
        copy_cstr(om.region_es, sizeof(om.region_es), pre.region_es);
        om.specialty = pre.specialty;
        if (config_.all_outmap_independent) {
            om.status = OutmapPoliticalStatus::Sovereign;
            om.overlord_name_es[0] = '\0';
            om.overlord_actor_id = kInvalidTraderActorId;
            om.overlord_efficiency_bonus_pct = 0;
            om.overlord_fee_discount_pct = 0;
            // Renombrado temático post-Gran Guerra para ex-colonias y protectorados
            const char* key = pre.collision_key;
            if (std::strcmp(key, "canada") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "República de Canadá");
            else if (std::strcmp(key, "terranova") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "Estado Libre de Terranova");
            else if (std::strcmp(key, "cuba") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "República Libre de Cuba");
            else if (std::strcmp(key, "panama") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "República Soberana de Panamá");
            else if (std::strcmp(key, "dominicana") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "República Dominicana Libre");
            else if (std::strcmp(key, "trinidad") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "Federación del Caribe");
            else if (std::strcmp(key, "surinam") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "República de las Guayanas");
            else if (std::strcmp(key, "oman") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "Sultanato Libre de Omán");
            else if (std::strcmp(key, "afganistan") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "Reino de Afganistán");
            else if (std::strcmp(key, "bujara") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "República de Turquestán");
            else if (std::strcmp(key, "sudafrica") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "República Sudafricana");
            else if (std::strcmp(key, "nigeria") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "República Federal de Nigeria");
            else if (std::strcmp(key, "kenia") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "Federación de África Oriental");
            else if (std::strcmp(key, "rodesia") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "República del Zambeze");
            else if (std::strcmp(key, "aof") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "Unión de África Occidental");
            else if (std::strcmp(key, "aef") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "República Ecuatorial Libre");
            else if (std::strcmp(key, "madagascar") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "República de Madagascar");
            else if (std::strcmp(key, "tanganica") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "República de Tanganica");
            else if (std::strcmp(key, "camerun") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "República de Camerún");
            else if (std::strcmp(key, "namibia") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "Estado Libre de Namibia");
            else if (std::strcmp(key, "congo") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "República del Congo");
            else if (std::strcmp(key, "angola") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "República de Angola");
            else if (std::strcmp(key, "mozambique") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "República de Mozambique");
            else if (std::strcmp(key, "eritrea") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "República de Eritrea y Somalia");
            else if (std::strcmp(key, "guinea espanola") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "República de Guinea y Sáhara");
            else if (std::strcmp(key, "india") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "Unión de la India");
            else if (std::strcmp(key, "birmania") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "República de Birmania");
            else if (std::strcmp(key, "malasia") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "Federación Malaya y Ceilán");
            else if (std::strcmp(key, "borneo") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "Estado de Borneo Libre");
            else if (std::strcmp(key, "indias orientales") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "República de Nusantara");
            else if (std::strcmp(key, "indochina") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "Unión de Indochina");
            else if (std::strcmp(key, "china") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "República de China");
            else if (std::strcmp(key, "corea") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "República de Corea");
            else if (std::strcmp(key, "filipinas") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "República Filipina");
            else if (std::strcmp(key, "australia") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "República de Australia");
            else if (std::strcmp(key, "nueva zelanda") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "República de Aotearoa");
            else if (std::strcmp(key, "nueva guinea") == 0) copy_cstr(om.name_es, sizeof(om.name_es), "Estado de Papúa y Pacífico");
            // Golpe de gripe española y dislocación comercial global (1920): -20% reservas
            om.money = (pre.money * 80LL) / 100LL;
            for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
                om.stock[r] = (pre.stock[r] * 80LL) / 100LL;
            }
        } else {
            om.status = pre.status;
            copy_cstr(om.overlord_name_es, sizeof(om.overlord_name_es), pre.overlord_es);
            om.money = pre.money;
            om.stock = pre.stock;
        }
        om.base_daily_income = pre.daily_income;
        om.tariff_pct = pre.tariff_pct;
        om.is_maritime_only = true;
        om.daily_prod = pre.prod;
        om.daily_cons = pre.cons;
        om.policy = DarkestHourTradePolicy::make_default(config_.enable_outmap_auto_trade);
        om.policy.max_cash_spend_pct = config_.default_max_cash_spend_pct;
        om.policy.min_efficiency_pct = config_.min_new_trade_efficiency_pct;
        om.policy.cancel_efficiency_pct = config_.cancel_trade_efficiency_pct;
        om.policy.critical_stock_days = 4;
        om.policy.desired_stock_days = 12;
        om.last_auto_trade_time = -1000000000LL;
        for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
            om.critical_reserve[r] = std::max<std::int64_t>(20, pre.cons[r] * 4LL);
            om.target_reserve[r] = std::max<std::int64_t>(om.critical_reserve[r] + 20, pre.cons[r] * 12LL);
            om.max_reserve[r] = std::max<std::int64_t>(om.target_reserve[r] + 60, pre.cons[r] * 35LL);
            om.policy.rules[r].stockpile_cap = om.max_reserve[r];
            om.policy.rules[r].auto_policy = true;
            if (r == res_to_idx(pre.specialty)) {
                om.policy.rules[r].intent = ResourceTradeIntent::Export;
            }
        }
        copy_cstr(om.policy.last_action_es, sizeof(om.policy.last_action_es),
                  config_.all_outmap_independent ? "Soberanía 1920" : "Autonomía Outmap");
        om.relation_score.fill(config_.all_outmap_independent ? 0 : 10);
        om.embargo_onmap.fill(false);
        om.restriction_onmap.fill(false);
        om.blockade_onmap.fill(false);
        outmap_nations_.push_back(om);
    }

    resolve_outmap_overlords();
    for (OutmapNation& om : outmap_nations_) {
        if (om.overlord_actor_id < onmap_nation_count_) {
            const std::size_t u = static_cast<std::size_t>(om.overlord_actor_id);
            om.relation_score[u] = (om.status == OutmapPoliticalStatus::Colony) ? 75
                : ((om.status == OutmapPoliticalStatus::Dominion) ? 65 : 62);
        }
    }
}

core::Error WorldMarket::initialize(
    EconomySystem& econ,
    simulation::SimulationManager& sim,
    const MarketConfig& config,
    const ai::DiplomaticSystem* diplo,
    const std::vector<std::string>* onmap_nation_names) {
    reset();
    config_ = config;
    if (config_.cycle_interval_seconds <= 0) {
        config_.cycle_interval_seconds = simulation::kSecondsPerDay;
    }
    if (config_.proposal_lifetime_seconds <= 0) {
        config_.proposal_lifetime_seconds = simulation::kSecondsPerDay * 7LL;
    }
    if (config_.spot_offer_lifetime_seconds <= 0) {
        config_.spot_offer_lifetime_seconds = simulation::kSecondsPerDay * 5LL;
    }
    config_.min_new_trade_efficiency_pct = clamp_i32(config_.min_new_trade_efficiency_pct, 10, 95);
    config_.cancel_trade_efficiency_pct = clamp_i32(
        config_.cancel_trade_efficiency_pct, 5, config_.min_new_trade_efficiency_pct);
    config_.restriction_efficiency_penalty_pct = clamp_i32(config_.restriction_efficiency_penalty_pct, 10, 80);
    config_.transit_intermediary_penalty_pct = clamp_i32(config_.transit_intermediary_penalty_pct, 0, 40);
    config_.default_max_cash_spend_pct = clamp_i32(config_.default_max_cash_spend_pct, 5, 60);
    config_.default_wartime_stockpile_mult_pct = clamp_i32(config_.default_wartime_stockpile_mult_pct, 100, 250);
    if (config_.max_agreements_per_actor == 0U) config_.max_agreements_per_actor = 16U;
    if (config_.max_missed_agreement_days == 0U) config_.max_missed_agreement_days = 3U;
    if (config_.default_stockpile_cap < 100) config_.default_stockpile_cap = 1500;
    for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
        if (config_.reference_weights[r] <= 0) config_.reference_weights[r] = 10;
    }

    econ_ = &econ;
    sim_ = &sim;
    diplo_ = diplo;
    onmap_nation_count_ = std::min<std::size_t>(econ.nation_count(), kMaxMarketOnMapNations);
    for (std::size_t i = 0; i < onmap_nation_count_; ++i) {
        if (onmap_nation_names != nullptr && i < onmap_nation_names->size() && !(*onmap_nation_names)[i].empty()) {
            onmap_names_[i] = (*onmap_nation_names)[i];
        } else {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "Nación #%zu", i + 1U);
            onmap_names_[i] = buf;
        }
        onmap_ai_fallback_[i] = (i > 0U);
        dh_policies_[i] = DarkestHourTradePolicy::make_default(false);
        dh_policies_[i].max_cash_spend_pct = config_.default_max_cash_spend_pct;
        dh_policies_[i].wartime_stockpile_mult_pct = config_.default_wartime_stockpile_mult_pct;
        dh_policies_[i].min_efficiency_pct = config_.min_new_trade_efficiency_pct;
        dh_policies_[i].cancel_efficiency_pct = config_.cancel_trade_efficiency_pct;
        for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
            dh_policies_[i].rules[r].stockpile_cap = config_.default_stockpile_cap;
            dh_policies_[i].rules[r].auto_policy = true;
        }
        copy_cstr(dh_policies_[i].last_action_es, sizeof(dh_policies_[i].last_action_es), "Bilateral DH");
    }

    init_default_outmap_nations();

    sim_->scheduler().unregister_subsystem(kMarketSubsystemId);
    sim_->scheduler().register_subsystem(this);
    initialized_ = true;

    schedule_next_cycle(sim_->current_time());
    diagnostics_.market_checksum = compute_checksum();

    ENGINE_LOG_INFO(
        "trade",
        "Comercio Internacional Bilateral inicializado | naciones_mapa=%zu | outmap=%zu",
        onmap_nation_count_,
        outmap_nations_.size());
    return core::Error::ok();
}

void WorldMarket::set_onmap_ai_trader(std::uint8_t nation_id, bool enabled) noexcept {
    if (nation_id < kMaxMarketOnMapNations) {
        onmap_ai_fallback_[nation_id] = enabled;
        dh_policies_[nation_id].auto_initiate = enabled;
        dh_policies_[nation_id].auto_respond = enabled;
    }
}

bool WorldMarket::is_onmap_ai_trader(std::uint8_t nation_id) const noexcept {
    if (nation_id >= onmap_nation_count_) return false;
    if (ai_pred_ != nullptr) {
        return ai_pred_(ai_pred_ctx_, nation_id);
    }
    return onmap_ai_fallback_[nation_id];
}

void WorldMarket::schedule_next_cycle(simulation::WorldTime from_time) {
    if (sim_ == nullptr) return;
    const simulation::WorldTime next_time = from_time + config_.cycle_interval_seconds;
    const simulation::EventId ev_id = sim_->schedule_event(
        next_time,
        kMarketCycleEventType,
        kMarketSubsystemId,
        45,
        next_cycle_number_,
        0,
        "Ciclo Comercio Bilateral");
    diagnostics_.next_cycle_event_id = ev_id;
    diagnostics_.next_cycle_time = next_time;
}

void WorldMarket::on_simulation_event(
    const simulation::SimulationEvent& event,
    const simulation::SimulationTick& tick) {
    if (!initialized_ || event.type != kMarketCycleEventType) {
        return;
    }
    apply_cycle(event.id, event.payload_a, tick.world_time);
    schedule_next_cycle(tick.world_time);
}

void WorldMarket::run_cycle_now(simulation::WorldTime world_time) {
    if (!initialized_) return;
    apply_cycle(simulation::kInvalidEventId, next_cycle_number_, world_time);
}

void WorldMarket::sync_eliminated_from_world() noexcept {
    if (world_ == nullptr || world_->provinces.empty()) return;
    const std::size_t n = std::min(world_->nations.size(), kMaxMarketOnMapNations);
    for (std::size_t i = 0; i < n; ++i) {
        if (world_->nations[i].provinces.empty()) {
            eliminated_onmap_[i] = true;
        }
    }
}

void WorldMarket::on_nation_eliminated(std::uint16_t actor_id, simulation::WorldTime now) noexcept {
    if (actor_id < kMaxMarketOnMapNations) {
        eliminated_onmap_[actor_id] = true;
        dh_policies_[actor_id].auto_initiate = false;
        dh_policies_[actor_id].auto_respond = false;
    }
    for (TradeAgreement& ag : agreements_) {
        if (ag.actor_a != actor_id && ag.actor_b != actor_id) continue;
        if (ag.is_open_contract() || ag.is_pending_proposal()) {
            ag.state = ContractState::Cancelled;
            ag.active = false;
            ag.end_reason = AgreementEndReason::ManualCancel;
            ag.last_settled_time = now;
            copy_cstr(ag.last_note_es, sizeof(ag.last_note_es), "Cancelado por desaparición de nación.");
        }
    }
    for (SpotExchangeOffer& sp : spot_offers_) {
        if (sp.actor_a != actor_id && sp.actor_b != actor_id) continue;
        if (sp.is_pending()) {
            sp.state = SpotExchangeState::Cancelled;
            sp.resolved_time = now;
            copy_cstr(sp.note_es, sizeof(sp.note_es), "Nación eliminada.");
        }
    }
    invalidate_route_cache();
}

bool WorldMarket::is_valid_actor(std::uint16_t actor_id) const noexcept {
    if (actor_id < onmap_nation_count_) {
        if (actor_id < kMaxMarketOnMapNations && eliminated_onmap_[actor_id]) return false;
        if (world_ != nullptr && !world_->provinces.empty() &&
            actor_id < world_->nations.size() && world_->nations[actor_id].provinces.empty()) {
            return false;
        }
        return true;
    }
    if (is_outmap_actor(actor_id)) {
        const std::size_t idx = static_cast<std::size_t>(actor_id - kOutmapActorBaseId);
        return idx < outmap_nations_.size() && outmap_nations_[idx].active;
    }
    return false;
}

const char* WorldMarket::actor_name_es(std::uint16_t actor_id) const noexcept {
    if (actor_id < onmap_nation_count_) {
        return onmap_names_[actor_id].c_str();
    }
    if (const OutmapNation* om = outmap_nation_by_actor(actor_id)) {
        return om->name_es;
    }
    return "Desconocido";
}

std::int64_t WorldMarket::actor_money(std::uint16_t actor_id) const noexcept {
    if (actor_id < onmap_nation_count_ && econ_ != nullptr) {
        const NationalEconomy* ne = econ_->nation_economy(static_cast<std::uint8_t>(actor_id));
        return (ne != nullptr) ? ne->resources[res_to_idx(ResourceId::Money)].stock : 0;
    }
    if (const OutmapNation* om = outmap_nation_by_actor(actor_id)) {
        return om->money;
    }
    return 0;
}

std::int64_t WorldMarket::actor_stock(std::uint16_t actor_id, ResourceId r) const noexcept {
    if (!is_any_resource(r)) return 0;
    if (r == ResourceId::Money) return actor_money(actor_id);
    const std::size_t ridx = res_to_idx(r);
    if (actor_id < onmap_nation_count_ && econ_ != nullptr) {
        const NationalEconomy* ne = econ_->nation_economy(static_cast<std::uint8_t>(actor_id));
        return (ne != nullptr) ? ne->resources[ridx].stock : 0;
    }
    if (const OutmapNation* om = outmap_nation_by_actor(actor_id)) {
        return om->stock[ridx];
    }
    return 0;
}

const OutmapNation* WorldMarket::outmap_nation(std::size_t idx) const noexcept {
    return (idx < outmap_nations_.size()) ? &outmap_nations_[idx] : nullptr;
}

const OutmapNation* WorldMarket::outmap_nation_by_actor(std::uint16_t actor_id) const noexcept {
    if (!is_outmap_actor(actor_id)) return nullptr;
    const std::size_t idx = static_cast<std::size_t>(actor_id - kOutmapActorBaseId);
    return (idx < outmap_nations_.size()) ? &outmap_nations_[idx] : nullptr;
}

bool WorldMarket::set_outmap_relation(std::size_t outmap_idx, std::uint8_t onmap_nid, std::int32_t score) noexcept {
    if (!initialized_ || outmap_idx >= outmap_nations_.size() || onmap_nid >= onmap_nation_count_) {
        return false;
    }
    OutmapNation& om = outmap_nations_[outmap_idx];
    std::int32_t clamped = clamp_i32(score, -100, 100);
    if (om.status == OutmapPoliticalStatus::Colony && om.overlord_actor_id == onmap_nid) {
        clamped = std::max<std::int32_t>(35, clamped);
    }
    om.relation_score[onmap_nid] = clamped;
    if (om.relation_score[onmap_nid] <= -65 &&
        !(om.status == OutmapPoliticalStatus::Colony && om.overlord_actor_id == onmap_nid)) {
        om.embargo_onmap[onmap_nid] = true;
    } else if (om.relation_score[onmap_nid] >= -30) {
        om.embargo_onmap[onmap_nid] = false;
    }
    refresh_restriction_states((sim_ != nullptr) ? sim_->current_time() : 0);
    diagnostics_.market_checksum = compute_checksum();
    return true;
}

bool WorldMarket::set_outmap_stock_safe(std::size_t outmap_idx, ResourceId r, std::int64_t amount) noexcept {
    if (!initialized_ || outmap_idx >= outmap_nations_.size() || !is_tradable_resource(r)) return false;
    outmap_nations_[outmap_idx].stock[res_to_idx(r)] = clamp_i64(amount, 0, 1000000000000LL);
    diagnostics_.market_checksum = compute_checksum();
    return true;
}

bool WorldMarket::set_outmap_money_safe(std::size_t outmap_idx, std::int64_t amount) noexcept {
    if (!initialized_ || outmap_idx >= outmap_nations_.size()) return false;
    outmap_nations_[outmap_idx].money = clamp_i64(amount, 0, 1000000000000LL);
    diagnostics_.market_checksum = compute_checksum();
    return true;
}

bool WorldMarket::has_stock_for_bundle(std::uint16_t actor_id, const ResourceBundle& bundle) const noexcept {
    if (!is_valid_actor(actor_id) || !bundle.is_valid()) return false;
    for (std::size_t r = 0; r < kResourceCount; ++r) {
        if (bundle.amounts[r] <= 0) continue;
        if (actor_stock(actor_id, static_cast<ResourceId>(r)) < bundle.amounts[r]) {
            return false;
        }
    }
    return true;
}

bool WorldMarket::debit_bundle(
    std::uint16_t actor_id,
    const ResourceBundle& bundle,
    simulation::WorldTime now) noexcept {
    if (!has_stock_for_bundle(actor_id, bundle)) return false;
    if (bundle.is_empty()) return true;

    if (actor_id < onmap_nation_count_ && econ_ != nullptr) {
        return econ_->spend_resources(
            static_cast<std::uint8_t>(actor_id),
            bundle.amounts,
            now,
            simulation::kInvalidEventId,
            TransactionKind::Trade);
    }
    if (is_outmap_actor(actor_id)) {
        const std::size_t idx = static_cast<std::size_t>(actor_id - kOutmapActorBaseId);
        OutmapNation& om = outmap_nations_[idx];
        for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
            om.stock[r] -= bundle.amounts[r];
        }
        om.money -= bundle.money();
        return true;
    }
    return false;
}

bool WorldMarket::credit_bundle(
    std::uint16_t actor_id,
    const ResourceBundle& bundle,
    simulation::WorldTime now) noexcept {
    if (!is_valid_actor(actor_id) || !bundle.is_valid()) return false;
    if (bundle.is_empty()) return true;

    if (actor_id < onmap_nation_count_ && econ_ != nullptr) {
        return econ_->refund_resources(
            static_cast<std::uint8_t>(actor_id),
            bundle.amounts,
            now,
            TransactionKind::Trade);
    }
    if (is_outmap_actor(actor_id)) {
        const std::size_t idx = static_cast<std::size_t>(actor_id - kOutmapActorBaseId);
        OutmapNation& om = outmap_nations_[idx];
        for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
            om.stock[r] = std::min<std::int64_t>(1000000000000LL, om.stock[r] + bundle.amounts[r]);
        }
        om.money = std::min<std::int64_t>(1000000000000LL, om.money + bundle.money());
        return true;
    }
    return false;
}

// ============================================================================
// Políticas comerciales Darkest Hour
// ============================================================================

const DarkestHourTradePolicy* WorldMarket::trade_policy(std::uint8_t nation_id) const noexcept {
    if (!initialized_ || nation_id >= onmap_nation_count_) return nullptr;
    return &dh_policies_[nation_id];
}

const DarkestHourTradePolicy* WorldMarket::trade_policy_for_actor(std::uint16_t actor_id) const noexcept {
    if (!initialized_) return nullptr;
    if (actor_id < onmap_nation_count_) return &dh_policies_[actor_id];
    if (const OutmapNation* om = outmap_nation_by_actor(actor_id)) {
        return om->active ? &om->policy : nullptr;
    }
    return nullptr;
}

DarkestHourTradePolicy* WorldMarket::mutable_policy_for_actor(std::uint16_t actor_id) noexcept {
    if (!initialized_) return nullptr;
    if (actor_id < onmap_nation_count_) return &dh_policies_[actor_id];
    if (is_outmap_actor(actor_id)) {
        const std::size_t idx = static_cast<std::size_t>(actor_id - kOutmapActorBaseId);
        if (idx < outmap_nations_.size() && outmap_nations_[idx].active) {
            return &outmap_nations_[idx].policy;
        }
    }
    return nullptr;
}

bool WorldMarket::set_trade_policy(std::uint8_t nation_id, const DarkestHourTradePolicy& policy) noexcept {
    return set_trade_policy_for_actor(nation_id, policy);
}

bool WorldMarket::set_trade_policy_for_actor(std::uint16_t actor_id, const DarkestHourTradePolicy& policy) noexcept {
    DarkestHourTradePolicy* dst_ptr = mutable_policy_for_actor(actor_id);
    if (dst_ptr == nullptr) return false;
    DarkestHourTradePolicy& dst = *dst_ptr;
    dst.auto_initiate = policy.auto_initiate;
    dst.auto_respond = policy.auto_respond;
    dst.auto_cancel_inefficient = policy.auto_cancel_inefficient;
    dst.help_allies = policy.help_allies;
    dst.critical_stock_days = clamp_i32(policy.critical_stock_days, 1, 60);
    dst.desired_stock_days = clamp_i32(policy.desired_stock_days, dst.critical_stock_days + 1, 120);
    dst.max_cash_spend_pct = clamp_i32(policy.max_cash_spend_pct, 5, 60);
    dst.wartime_stockpile_mult_pct = clamp_i32(policy.wartime_stockpile_mult_pct, 100, 250);
    dst.min_efficiency_pct = clamp_i32(policy.min_efficiency_pct, 10, 95);
    dst.cancel_efficiency_pct = clamp_i32(policy.cancel_efficiency_pct, 5, dst.min_efficiency_pct);
    for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
        dst.rules[r] = policy.rules[r];
        dst.enforce_rule_invariants(r);
    }
    if (policy.last_action_es[0] != '\0') {
        copy_cstr(dst.last_action_es, sizeof(dst.last_action_es), policy.last_action_es);
    }
    diagnostics_.market_checksum = compute_checksum();
    return true;
}

bool WorldMarket::set_resource_trade_rule(
    std::uint8_t nation_id,
    ResourceId r,
    bool allow_import,
    bool allow_export,
    bool stockpile,
    bool auto_policy) noexcept {
    if (!initialized_ || nation_id >= onmap_nation_count_ || !is_tradable_resource(r)) return false;
    const std::size_t ridx = res_to_idx(r);
    ResourceTradeRule& rl = dh_policies_[nation_id].rules[ridx];
    const bool prev_stockpile = rl.stockpile;
    rl.allow_import = allow_import;
    rl.allow_export = allow_export;
    rl.stockpile = stockpile;
    rl.auto_policy = auto_policy;
    if (stockpile && !prev_stockpile) {
        rl.allow_import = true;
        rl.allow_export = false;
        rl.intent = ResourceTradeIntent::Stockpile;
    } else if (!allow_import) {
        rl.stockpile = false;
        rl.intent = allow_export ? ResourceTradeIntent::Export : ResourceTradeIntent::Neutral;
    } else if (allow_export && !allow_import) {
        rl.intent = ResourceTradeIntent::Export;
    } else if (allow_import && !allow_export) {
        rl.intent = stockpile ? ResourceTradeIntent::Stockpile : ResourceTradeIntent::Import;
    } else {
        rl.intent = ResourceTradeIntent::Neutral;
    }
    dh_policies_[nation_id].enforce_rule_invariants(ridx);
    diagnostics_.market_checksum = compute_checksum();
    return true;
}

bool WorldMarket::set_resource_trade_rule_auto(std::uint8_t nation_id, ResourceId r, bool auto_policy) noexcept {
    if (!initialized_ || nation_id >= onmap_nation_count_ || !is_tradable_resource(r)) return false;
    dh_policies_[nation_id].rules[res_to_idx(r)].auto_policy = auto_policy;
    diagnostics_.market_checksum = compute_checksum();
    return true;
}

bool WorldMarket::set_trade_auto_initiate(std::uint8_t nation_id, bool enabled) noexcept {
    if (!initialized_ || nation_id >= onmap_nation_count_) return false;
    dh_policies_[nation_id].auto_initiate = enabled;
    dh_policies_[nation_id].auto_respond = enabled;
    diagnostics_.market_checksum = compute_checksum();
    return true;
}

bool WorldMarket::is_trade_auto_initiate(std::uint8_t nation_id) const noexcept {
    if (!initialized_ || nation_id >= onmap_nation_count_) return false;
    return dh_policies_[nation_id].auto_initiate;
}

bool WorldMarket::set_outmap_auto_trade(std::size_t outmap_idx, bool enabled) noexcept {
    if (!initialized_ || outmap_idx >= outmap_nations_.size()) return false;
    OutmapNation& om = outmap_nations_[outmap_idx];
    om.ai_controlled = enabled;
    om.policy.auto_initiate = enabled;
    om.policy.auto_respond = enabled;
    diagnostics_.market_checksum = compute_checksum();
    return true;
}

// ============================================================================
// Embargos, restricciones comerciales, bloqueos marítimos y guerra
// ============================================================================

bool WorldMarket::set_embargo(std::uint16_t source_actor, std::uint16_t target_actor, bool active) noexcept {
    if (!initialized_ || source_actor == target_actor || !is_valid_actor(source_actor) || !is_valid_actor(target_actor)) {
        return false;
    }
    const simulation::WorldTime now = (sim_ != nullptr) ? sim_->current_time() : 0;

    if (source_actor < onmap_nation_count_ && target_actor < onmap_nation_count_) {
        if (embargo_sync_fn_ != nullptr) {
            manual_embargo_onmap_[source_actor][target_actor] = false;
            embargo_sync_fn_(
                embargo_sync_ctx_,
                static_cast<std::uint8_t>(source_actor),
                static_cast<std::uint8_t>(target_actor),
                active);
        } else {
            manual_embargo_onmap_[source_actor][target_actor] = active;
        }
    } else if (source_actor < onmap_nation_count_ && is_outmap_actor(target_actor)) {
        const std::size_t oidx = static_cast<std::size_t>(target_actor - kOutmapActorBaseId);
        if (active && outmap_nations_[oidx].status == OutmapPoliticalStatus::Colony &&
            root_onmap_overlord(target_actor) == source_actor) {
            return false;
        }
        manual_embargo_to_outmap_[source_actor][oidx] = active;
    } else if (is_outmap_actor(source_actor) && target_actor < onmap_nation_count_) {
        const std::size_t oidx = static_cast<std::size_t>(source_actor - kOutmapActorBaseId);
        if (active && outmap_nations_[oidx].status == OutmapPoliticalStatus::Colony &&
            root_onmap_overlord(source_actor) == target_actor) {
            return false;
        }
        outmap_nations_[oidx].embargo_onmap[target_actor] = active;
    } else {
        return false;
    }

    char msg[160];
    std::snprintf(msg, sizeof(msg), "%s %s embargo comercial contra %s",
                  actor_name_es(source_actor), active ? "impone" : "levanta", actor_name_es(target_actor));
    push_alert(now, ResourceId::Money, source_actor, msg);
    invalidate_route_cache();
    refresh_restriction_states(now);
    diagnostics_.market_checksum = compute_checksum();
    return true;
}

bool WorldMarket::set_trade_restriction(std::uint16_t source_actor, std::uint16_t target_actor, bool active) noexcept {
    if (!initialized_ || source_actor == target_actor || !is_valid_actor(source_actor) || !is_valid_actor(target_actor)) {
        return false;
    }
    const simulation::WorldTime now = (sim_ != nullptr) ? sim_->current_time() : 0;
    if (source_actor < onmap_nation_count_ && target_actor < onmap_nation_count_) {
        restriction_onmap_[source_actor][target_actor] = active;
    } else if (source_actor < onmap_nation_count_ && is_outmap_actor(target_actor)) {
        restriction_to_outmap_[source_actor][target_actor - kOutmapActorBaseId] = active;
    } else if (is_outmap_actor(source_actor) && target_actor < onmap_nation_count_) {
        outmap_nations_[source_actor - kOutmapActorBaseId].restriction_onmap[target_actor] = active;
    } else {
        return false;
    }
    char msg[160];
    std::snprintf(msg, sizeof(msg), "%s %s restricción comercial sobre %s",
                  actor_name_es(source_actor), active ? "aplica" : "retira", actor_name_es(target_actor));
    push_alert(now, ResourceId::Money, source_actor, msg);
    invalidate_route_cache();
    refresh_restriction_states(now);
    diagnostics_.market_checksum = compute_checksum();
    return true;
}

bool WorldMarket::set_maritime_blockade(std::uint16_t source_actor, std::uint16_t target_actor, bool active) noexcept {
    if (!initialized_ || source_actor == target_actor || !is_valid_actor(source_actor) || !is_valid_actor(target_actor)) {
        return false;
    }
    if (physical_blockade_tracking_) {
        const simulation::WorldTime now = (sim_ != nullptr) ? sim_->current_time() : 0;
        push_alert(now, ResourceId::Money, source_actor,
                   "El bloqueo marítimo requiere flotas navales frente a los puertos enemigos.");
        return false;
    }
    const simulation::WorldTime now = (sim_ != nullptr) ? sim_->current_time() : 0;
    if (source_actor < onmap_nation_count_ && target_actor < onmap_nation_count_) {
        blockade_onmap_[source_actor][target_actor] = active;
    } else if (source_actor < onmap_nation_count_ && is_outmap_actor(target_actor)) {
        blockade_to_outmap_[source_actor][target_actor - kOutmapActorBaseId] = active;
    } else if (is_outmap_actor(source_actor) && target_actor < onmap_nation_count_) {
        outmap_nations_[source_actor - kOutmapActorBaseId].blockade_onmap[target_actor] = active;
    } else {
        return false;
    }
    char msg[160];
    std::snprintf(msg, sizeof(msg), "%s %s bloqueo marítimo sobre rutas de %s",
                  actor_name_es(source_actor), active ? "establece" : "levanta", actor_name_es(target_actor));
    push_alert(now, ResourceId::Money, source_actor, msg);
    invalidate_route_cache();
    refresh_restriction_states(now);
    diagnostics_.market_checksum = compute_checksum();
    return true;
}

void WorldMarket::sync_physical_port_blockades(
    const std::vector<PhysicalPortBlockade>& blockaded_ports,
    const std::array<std::uint16_t, kMaxMarketOnMapNations>& total_coastal_ports,
    simulation::WorldTime now) noexcept {
    const bool first_enable = !physical_blockade_tracking_;
    physical_blockade_tracking_ = true;

    bool changed = first_enable || (blockaded_ports.size() != blockaded_ports_.size());
    if (!changed) {
        for (std::size_t i = 0U; i < blockaded_ports.size(); ++i) {
            if (blockaded_ports[i].province_id != blockaded_ports_[i].province_id ||
                blockaded_ports[i].owner_nation != blockaded_ports_[i].owner_nation ||
                blockaded_ports[i].blockader_nation != blockaded_ports_[i].blockader_nation) {
                changed = true;
                break;
            }
        }
    }
    if (!changed) {
        for (std::size_t i = 0U; i < onmap_nation_count_ && i < kMaxMarketOnMapNations; ++i) {
            if (total_coastal_ports[i] != total_coastal_ports_[i]) {
                changed = true;
                break;
            }
        }
    }
    if (!changed) return;

    const auto prev_pct = nation_blockade_pct_;
    blockaded_ports_ = blockaded_ports;
    total_coastal_ports_ = total_coastal_ports;
    blockaded_port_counts_.fill(0U);
    nation_blockade_pct_.fill(0);

    for (const auto& bp : blockaded_ports_) {
        if (bp.owner_nation < kMaxMarketOnMapNations) {
            ++blockaded_port_counts_[bp.owner_nation];
        }
    }
    for (std::size_t i = 0U; i < onmap_nation_count_ && i < kMaxMarketOnMapNations; ++i) {
        if (total_coastal_ports_[i] > 0U && blockaded_port_counts_[i] > 0U) {
            nation_blockade_pct_[i] = clamp_i32(
                (static_cast<std::int32_t>(blockaded_port_counts_[i]) * 100) /
                    static_cast<std::int32_t>(total_coastal_ports_[i]),
                1, 100);
        }
        if (prev_pct[i] == 0 && nation_blockade_pct_[i] > 0) {
            char msg[160];
            std::snprintf(msg, sizeof(msg), "Flotas enemigas bloquean puertos de %s (%d%%).",
                          actor_name_es(static_cast<std::uint16_t>(i)), nation_blockade_pct_[i]);
            push_alert(now, ResourceId::Money, static_cast<std::uint16_t>(i), msg);
        } else if (prev_pct[i] > 0 && nation_blockade_pct_[i] == 0) {
            char msg[160];
            std::snprintf(msg, sizeof(msg), "Bloqueo naval levantado en puertos de %s.",
                          actor_name_es(static_cast<std::uint16_t>(i)));
            push_alert(now, ResourceId::Money, static_cast<std::uint16_t>(i), msg);
        }
    }

    invalidate_route_cache();
    refresh_restriction_states(now);
}

bool WorldMarket::is_port_blockaded(std::uint16_t province_id, std::uint8_t* out_blockader) const noexcept {
    for (const auto& bp : blockaded_ports_) {
        if (bp.province_id == province_id) {
            if (out_blockader != nullptr) *out_blockader = bp.blockader_nation;
            return true;
        }
    }
    return false;
}

std::int32_t WorldMarket::nation_blockade_pct(std::uint16_t actor_id) const noexcept {
    if (!physical_blockade_tracking_ || actor_id >= kMaxMarketOnMapNations) return 0;
    return nation_blockade_pct_[actor_id];
}

bool WorldMarket::is_nation_physically_blockaded(std::uint16_t actor_id) const noexcept {
    return nation_blockade_pct(actor_id) > 0;
}

bool WorldMarket::is_war_blocked(std::uint16_t a, std::uint16_t b) const noexcept {
    if (diplo_ == nullptr || a == b) return false;
    if (a < onmap_nation_count_ && b < onmap_nation_count_) {
        return diplo_->is_at_war(static_cast<std::uint8_t>(a), static_cast<std::uint8_t>(b));
    }
    const std::uint16_t root_a = root_onmap_overlord(a);
    const std::uint16_t root_b = root_onmap_overlord(b);
    if (root_a < onmap_nation_count_ && root_b < onmap_nation_count_ && root_a != root_b) {
        return diplo_->is_at_war(static_cast<std::uint8_t>(root_a), static_cast<std::uint8_t>(root_b));
    }
    return false;
}

bool WorldMarket::is_embargoed(std::uint16_t a, std::uint16_t b) const noexcept {
    if (a == b) return false;
    auto direct_onmap_embargo = [&](std::uint16_t x, std::uint16_t y) noexcept -> bool {
        if (x >= onmap_nation_count_ || y >= onmap_nation_count_ || x == y) return false;
        if (manual_embargo_onmap_[x][y] || manual_embargo_onmap_[y][x]) return true;
        if (diplo_ != nullptr &&
            diplo_->is_embargoed(static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(y))) {
            return true;
        }
        return false;
    };

    if (a < onmap_nation_count_ && b < onmap_nation_count_) return direct_onmap_embargo(a, b);
    if (a < onmap_nation_count_ && is_outmap_actor(b)) {
        const std::size_t oidx = static_cast<std::size_t>(b - kOutmapActorBaseId);
        if (oidx >= outmap_nations_.size()) return true;
        if (manual_embargo_to_outmap_[a][oidx] || outmap_nations_[oidx].embargo_onmap[a]) return true;
        const std::uint16_t ov_b = root_onmap_overlord(b);
        return (ov_b < onmap_nation_count_ && ov_b != a && direct_onmap_embargo(a, ov_b));
    }
    if (is_outmap_actor(a) && b < onmap_nation_count_) {
        const std::size_t oidx = static_cast<std::size_t>(a - kOutmapActorBaseId);
        if (oidx >= outmap_nations_.size()) return true;
        if (manual_embargo_to_outmap_[b][oidx] || outmap_nations_[oidx].embargo_onmap[b]) return true;
        const std::uint16_t ov_a = root_onmap_overlord(a);
        return (ov_a < onmap_nation_count_ && ov_a != b && direct_onmap_embargo(b, ov_a));
    }
    if (is_outmap_actor(a) && is_outmap_actor(b)) {
        const std::uint16_t ov_a = root_onmap_overlord(a);
        const std::uint16_t ov_b = root_onmap_overlord(b);
        if (ov_a < onmap_nation_count_ && ov_b < onmap_nation_count_ && ov_a != ov_b) {
            return direct_onmap_embargo(ov_a, ov_b);
        }
    }
    return false;
}

bool WorldMarket::is_restricted(std::uint16_t a, std::uint16_t b) const noexcept {
    if (a == b) return false;
    if (a < onmap_nation_count_ && b < onmap_nation_count_) {
        return restriction_onmap_[a][b] || restriction_onmap_[b][a];
    }
    if (a < onmap_nation_count_ && is_outmap_actor(b)) {
        const std::size_t oidx = static_cast<std::size_t>(b - kOutmapActorBaseId);
        return oidx < outmap_nations_.size() &&
               (restriction_to_outmap_[a][oidx] || outmap_nations_[oidx].restriction_onmap[a]);
    }
    if (is_outmap_actor(a) && b < onmap_nation_count_) {
        const std::size_t oidx = static_cast<std::size_t>(a - kOutmapActorBaseId);
        return oidx < outmap_nations_.size() &&
               (restriction_to_outmap_[b][oidx] || outmap_nations_[oidx].restriction_onmap[b]);
    }
    return false;
}

bool WorldMarket::is_blockaded(std::uint16_t a, std::uint16_t b) const noexcept {
    if (a == b) return false;
    if (physical_blockade_tracking_) {
        if (a < onmap_nation_count_ && b < onmap_nation_count_) {
            if (route_cache_dirty_) rebuild_route_cache();
            if (cached_direct_border_[a][b]) return false;
        }
        return (nation_blockade_pct(a) > 0) || (nation_blockade_pct(b) > 0);
    }
    if (a < onmap_nation_count_ && b < onmap_nation_count_) {
        if (blockade_onmap_[a][b] || blockade_onmap_[b][a]) return true;
        for (std::size_t c = 0; c < onmap_nation_count_; ++c) {
            if (blockade_onmap_[c][a] || blockade_onmap_[c][b]) return true;
        }
        return false;
    }
    if (a < onmap_nation_count_ && is_outmap_actor(b)) {
        const std::size_t oidx = static_cast<std::size_t>(b - kOutmapActorBaseId);
        if (oidx >= outmap_nations_.size()) return false;
        if (blockade_to_outmap_[a][oidx] || outmap_nations_[oidx].blockade_onmap[a]) return true;
        for (std::size_t c = 0; c < onmap_nation_count_; ++c) {
            if (blockade_onmap_[c][a] || blockade_to_outmap_[c][oidx]) return true;
        }
        return false;
    }
    if (is_outmap_actor(a) && b < onmap_nation_count_) {
        const std::size_t oidx = static_cast<std::size_t>(a - kOutmapActorBaseId);
        if (oidx >= outmap_nations_.size()) return false;
        if (blockade_to_outmap_[b][oidx] || outmap_nations_[oidx].blockade_onmap[b]) return true;
        for (std::size_t c = 0; c < onmap_nation_count_; ++c) {
            if (blockade_onmap_[c][b] || blockade_to_outmap_[c][oidx]) return true;
        }
        return false;
    }
    return false;
}

TradeRestrictionKind WorldMarket::restriction_between(std::uint16_t a, std::uint16_t b) const noexcept {
    if (is_war_blocked(a, b)) return TradeRestrictionKind::WarSuspension;
    if (is_embargoed(a, b)) return TradeRestrictionKind::BilateralEmbargo;
    const TradeEfficiencyBreakdown ef = compute_trade_efficiency_detail(a, b);
    if (ef.restriction != TradeRestrictionKind::None) return ef.restriction;
    return TradeRestrictionKind::None;
}

bool WorldMarket::can_trade(
    std::uint16_t a,
    std::uint16_t b,
    TradeRejectReason* out_reason) const noexcept {
    if (a == b || !is_valid_actor(a) || !is_valid_actor(b)) {
        if (out_reason != nullptr) *out_reason = TradeRejectReason::InvalidTrader;
        return false;
    }
    if (is_war_blocked(a, b)) {
        if (out_reason != nullptr) *out_reason = TradeRejectReason::WarBlockade;
        return false;
    }
    if (is_embargoed(a, b)) {
        if (out_reason != nullptr) *out_reason = TradeRejectReason::EmbargoBlocked;
        return false;
    }
    const TradeEfficiencyBreakdown ef = compute_trade_efficiency_detail(a, b);
    if (!ef.route_viable || ef.total_pct <= 0) {
        if (out_reason != nullptr) {
            *out_reason = (ef.restriction == TradeRestrictionKind::MaritimeBlockade)
                ? TradeRejectReason::MaritimeBlockade
                : TradeRejectReason::RouteUnavailable;
        }
        return false;
    }
    if (out_reason != nullptr) *out_reason = TradeRejectReason::None;
    return true;
}

// ============================================================================
// Geografía, rutas y eficiencia comercial internacional (abstracta)
// ============================================================================

bool WorldMarket::has_direct_land_border(std::uint8_t a, std::uint8_t b) const noexcept {
    if (world_ == nullptr || a >= world_->nations.size() || b >= world_->nations.size()) {
        return false;
    }
    for (std::uint16_t pid : world_->nations[a].provinces) {
        if (pid >= world_->provinces.size()) continue;
        for (const auto& nb : world_->provinces[pid].neighbors) {
            if (nb.province_id < world_->provinces.size() &&
                world_->provinces[nb.province_id].nation_id == b) {
                return true;
            }
        }
    }
    return false;
}

bool WorldMarket::nation_has_port(std::uint16_t actor_id, std::int32_t* out_harbor_levels) const noexcept {
    if (out_harbor_levels != nullptr) *out_harbor_levels = 0;
    if (is_outmap_actor(actor_id)) {
        if (out_harbor_levels != nullptr) *out_harbor_levels = 2;
        return true;
    }
    if (world_ == nullptr || actor_id >= world_->nations.size()) {
        return true; // Sin mapa vinculado (tests abstractos), asumimos conectividad disponible
    }
    bool coastal = false;
    std::int32_t harbors = 0;
    for (std::uint16_t pid : world_->nations[actor_id].provinces) {
        if (pid >= world_->provinces.size()) continue;
        if (world_->provinces[pid].is_coastal) coastal = true;
        if (provinces_ != nullptr) {
            harbors += static_cast<std::int32_t>(
                provinces_->building_level(pid, province::BuildingType::Harbor));
        }
    }
    if (out_harbor_levels != nullptr) *out_harbor_levels = harbors;
    return coastal;
}

std::int32_t WorldMarket::nation_rail_bonus_pct(std::uint8_t nid) const noexcept {
    if (world_ == nullptr || provinces_ == nullptr || nid >= world_->nations.size()) return 0;
    std::int32_t rail_lvls = 0;
    for (std::uint16_t pid : world_->nations[nid].provinces) {
        rail_lvls += static_cast<std::int32_t>(
            provinces_->building_level(pid, province::BuildingType::Railroad));
    }
    return clamp_i32(rail_lvls * 2, 0, 12);
}

bool WorldMarket::has_land_transit_corridor(std::uint8_t a, std::uint8_t b) const noexcept {
    if (world_ == nullptr || a >= world_->nations.size() || b >= world_->nations.size()) return true;
    // Busca un intermediario que comparta frontera con ambas naciones y no esté en guerra con ninguna.
    for (std::size_t mid = 0; mid < world_->nations.size(); ++mid) {
        const auto m = static_cast<std::uint8_t>(mid);
        if (m == a || m == b || world_->nations[m].provinces.empty()) continue;
        if (diplo_ != nullptr && (diplo_->is_at_war(a, m) || diplo_->is_at_war(b, m))) continue;
        if (has_direct_land_border(a, m) && has_direct_land_border(m, b)) {
            return true;
        }
    }
    return false;
}

void WorldMarket::rebuild_route_cache() const noexcept {
    cached_has_port_.fill(false);
    cached_harbor_levels_.fill(0);
    cached_rail_bonus_.fill(0);
    for (auto& row : cached_direct_border_) row.fill(false);
    for (auto& row : cached_transit_corridor_) row.fill(false);

    const std::size_t ncount = std::min<std::size_t>(onmap_nation_count_, kMaxMarketOnMapNations);
    for (std::size_t a = 0; a < ncount; ++a) {
        const auto na = static_cast<std::uint8_t>(a);
        std::int32_t harbors = 0;
        cached_has_port_[a] = nation_has_port(static_cast<std::uint16_t>(a), &harbors);
        cached_harbor_levels_[a] = harbors;
        cached_rail_bonus_[a] = nation_rail_bonus_pct(na);
        for (std::size_t b = a + 1U; b < ncount; ++b) {
            const auto nb = static_cast<std::uint8_t>(b);
            const bool direct = has_direct_land_border(na, nb);
            cached_direct_border_[a][b] = direct;
            cached_direct_border_[b][a] = direct;
        }
    }
    for (std::size_t a = 0; a < ncount; ++a) {
        const auto na = static_cast<std::uint8_t>(a);
        for (std::size_t b = a + 1U; b < ncount; ++b) {
            const auto nb = static_cast<std::uint8_t>(b);
            bool transit = (world_ == nullptr) ? true : false;
            if (!transit && !cached_direct_border_[a][b]) {
                for (std::size_t mid = 0; mid < ncount; ++mid) {
                    if (mid == a || mid == b) continue;
                    const auto m = static_cast<std::uint8_t>(mid);
                    if (world_ != nullptr && (mid >= world_->nations.size() || world_->nations[mid].provinces.empty())) {
                        continue;
                    }
                    if (diplo_ != nullptr && (diplo_->is_at_war(na, m) || diplo_->is_at_war(nb, m))) continue;
                    if (cached_direct_border_[a][mid] && cached_direct_border_[mid][b]) {
                        transit = true;
                        break;
                    }
                }
            }
            cached_transit_corridor_[a][b] = transit;
            cached_transit_corridor_[b][a] = transit;
        }
    }
    route_cache_dirty_ = false;
}

TradeEfficiencyBreakdown WorldMarket::compute_trade_efficiency_detail(
    std::uint16_t actor_a,
    std::uint16_t actor_b) const noexcept {
    TradeEfficiencyBreakdown out{};
    if (actor_a == actor_b || !is_valid_actor(actor_a) || !is_valid_actor(actor_b)) {
        copy_cstr(out.reason_es, sizeof(out.reason_es), "Socio inválido");
        return out;
    }
    if (is_war_blocked(actor_a, actor_b)) {
        out.restriction = TradeRestrictionKind::WarSuspension;
        out.route_kind = TradeRouteKind::Blocked;
        copy_cstr(out.reason_es, sizeof(out.reason_es), "Guerra activa entre socios");
        return out;
    }
    if (is_embargoed(actor_a, actor_b)) {
        out.restriction = TradeRestrictionKind::BilateralEmbargo;
        out.route_kind = TradeRouteKind::Blocked;
        copy_cstr(out.reason_es, sizeof(out.reason_es), "Embargo bilateral vigente");
        return out;
    }

    if (route_cache_dirty_) {
        ++diagnostics_.route_cache_misses;
        rebuild_route_cache();
    } else {
        ++diagnostics_.route_cache_hits;
    }

    const bool restricted = is_restricted(actor_a, actor_b);
    const std::int32_t phys_blk_pct = physical_blockade_tracking_
        ? std::max(nation_blockade_pct(actor_a), nation_blockade_pct(actor_b))
        : 0;
    const bool blockaded = physical_blockade_tracking_ ? (phys_blk_pct >= 100) : is_blockaded(actor_a, actor_b);
    const bool partial_blockade = physical_blockade_tracking_ && (phys_blk_pct > 0) && (phys_blk_pct < 100);

    // 1) Ambos en el mapa europeo (usando caché compacta de topología).
    if (actor_a < onmap_nation_count_ && actor_b < onmap_nation_count_) {
        const auto na = static_cast<std::uint8_t>(actor_a);
        const auto nb = static_cast<std::uint8_t>(actor_b);
        const bool direct_land = cached_direct_border_[actor_a][actor_b];
        const std::int32_t harbors_a = cached_harbor_levels_[actor_a];
        const std::int32_t harbors_b = cached_harbor_levels_[actor_b];
        const bool sea_ok = cached_has_port_[actor_a] && cached_has_port_[actor_b];

        if (direct_land) {
            out.route_kind = TradeRouteKind::LandDirect;
            out.base_pct = 86;
            out.infrastructure_mod = (cached_rail_bonus_[actor_a] + cached_rail_bonus_[actor_b]) / 2;
        } else if (sea_ok && !blockaded) {
            out.route_kind = TradeRouteKind::Maritime;
            out.base_pct = 78;
            out.maritime_mod = clamp_i32((harbors_a + harbors_b) * 2, 0, 12);
            if (partial_blockade) {
                out.restriction = TradeRestrictionKind::MaritimeBlockade;
                out.blockade_penalty = clamp_i32(10 + (phys_blk_pct * 52) / 100, 12, 62);
            }
        } else if (world_ == nullptr || cached_transit_corridor_[actor_a][actor_b]) {
            out.route_kind = TradeRouteKind::LandTransit;
            out.base_pct = 74;
            out.transit_penalty = config_.transit_intermediary_penalty_pct;
            out.infrastructure_mod = (cached_rail_bonus_[actor_a] + cached_rail_bonus_[actor_b]) / 3;
            if (blockaded && sea_ok) {
                out.blockade_penalty = 20;
                out.restriction = TradeRestrictionKind::MaritimeBlockade;
            }
        } else if (blockaded && sea_ok) {
            out.route_kind = TradeRouteKind::Blocked;
            out.restriction = TradeRestrictionKind::MaritimeBlockade;
            out.blockade_penalty = 100;
            copy_cstr(out.reason_es, sizeof(out.reason_es), "Ruta marítima bloqueada por flotas y sin paso terrestre");
            return out;
        } else {
            out.route_kind = TradeRouteKind::Blocked;
            out.restriction = TradeRestrictionKind::LogisticsInterruption;
            copy_cstr(out.reason_es, sizeof(out.reason_es), "Sin frontera, puertos ni corredor terrestre");
            return out;
        }

        if (diplo_ != nullptr) {
            const auto& rel = diplo_->relation(na, nb);
            out.diplomatic_mod = clamp_i32(rel.opinion / 5, -20, 20);
            if (diplo_->are_allied(na, nb)) {
                out.diplomatic_mod += 12;
            } else if (diplo_->has_non_aggression(na, nb) || diplo_->can_transit(na, nb) || diplo_->can_transit(nb, na)) {
                out.diplomatic_mod += 6;
            }
            if (rel.trust >= 60) out.diplomatic_mod += 4;
            else if (rel.trust <= 25) out.diplomatic_mod -= 6;
        }

        if (restricted) {
            out.restriction = TradeRestrictionKind::TradeRestriction;
            out.restriction_penalty = config_.restriction_efficiency_penalty_pct;
        }

        out.total_pct = clamp_i32(
            out.base_pct + out.diplomatic_mod + out.infrastructure_mod + out.maritime_mod -
                out.transit_penalty - out.restriction_penalty - out.blockade_penalty,
            15, 100);
        out.route_viable = true;
        if (partial_blockade && out.route_kind == TradeRouteKind::Maritime) {
            char msg[96];
            std::snprintf(msg, sizeof(msg), "Bloqueo naval parcial (%d%% de puertos)", phys_blk_pct);
            copy_cstr(out.reason_es, sizeof(out.reason_es), msg);
        } else {
            copy_cstr(out.reason_es, sizeof(out.reason_es),
                      restricted ? "Restricción comercial reduce eficiencia"
                                 : (blockaded ? "Bloqueo marítimo desvía ruta por tierra"
                                              : trade_route_kind_es(out.route_kind)));
        }
        return out;
    }

    // 2) Al menos una parte es nación Outmap (ruta marítima o imperial).
    const std::uint16_t onmap_id = (actor_a < onmap_nation_count_) ? actor_a : actor_b;
    const std::uint16_t outmap_id = is_outmap_actor(actor_a) ? actor_a : actor_b;
    const OutmapNation* om = outmap_nation_by_actor(outmap_id);
    if (om == nullptr) {
        copy_cstr(out.reason_es, sizeof(out.reason_es), "Entidad Outmap inválida");
        return out;
    }

    if (blockaded) {
        out.route_kind = TradeRouteKind::Blocked;
        out.restriction = TradeRestrictionKind::MaritimeBlockade;
        out.blockade_penalty = 100;
        copy_cstr(out.reason_es, sizeof(out.reason_es), "Ruta oceánica cerrada por bloqueo naval");
        return out;
    }
    if (partial_blockade) {
        out.restriction = TradeRestrictionKind::MaritimeBlockade;
        out.blockade_penalty = clamp_i32(10 + (phys_blk_pct * 55) / 100, 12, 65);
    }

    std::int32_t harbors = 2;
    bool has_port = true;
    if (onmap_id < onmap_nation_count_) {
        has_port = cached_has_port_[onmap_id];
        harbors = cached_harbor_levels_[onmap_id];
    }
    if (onmap_id < onmap_nation_count_ && world_ != nullptr && !has_port) {
        out.route_kind = TradeRouteKind::LandTransit;
        out.base_pct = 62;
        out.transit_penalty = config_.transit_intermediary_penalty_pct + 8;
    } else {
        out.route_kind = TradeRouteKind::Maritime;
        out.base_pct = 74;
        out.maritime_mod = clamp_i32(harbors * 2, 0, 10);
    }

    if (onmap_id < onmap_nation_count_) {
        const std::int32_t rel = clamp_i32(om->relation_score[onmap_id], -100, 100);
        const std::uint16_t root_ov = root_onmap_overlord(outmap_id);
        const bool is_overlord = (om->overlord_actor_id == onmap_id) || (root_ov == onmap_id);
        if (is_overlord) {
            out.route_kind = TradeRouteKind::Colonial;
            out.colonial_bonus = om->overlord_efficiency_bonus_pct;
            out.diplomatic_mod = (rel / 5);
        } else {
            out.diplomatic_mod = (rel / 5) - (om->tariff_pct * 2);
            if (diplo_ != nullptr && root_ov < onmap_nation_count_) {
                if (diplo_->are_allied(static_cast<std::uint8_t>(onmap_id), static_cast<std::uint8_t>(root_ov))) {
                    out.diplomatic_mod += 8;
                } else if (diplo_->relation(static_cast<std::uint8_t>(onmap_id), static_cast<std::uint8_t>(root_ov)).opinion < -20) {
                    out.diplomatic_mod -= 8;
                }
            }
        }
    }

    if (restricted) {
        out.restriction = TradeRestrictionKind::TradeRestriction;
        out.restriction_penalty = config_.restriction_efficiency_penalty_pct;
    }

    out.total_pct = clamp_i32(
        out.base_pct + out.diplomatic_mod + out.maritime_mod + out.colonial_bonus -
            out.transit_penalty - out.restriction_penalty - out.blockade_penalty,
        15, 100);
    out.route_viable = true;
    if (partial_blockade) {
        char msg[96];
        std::snprintf(msg, sizeof(msg), "Bloqueo naval parcial (%d%% de puertos)", phys_blk_pct);
        copy_cstr(out.reason_es, sizeof(out.reason_es), msg);
    } else {
        copy_cstr(out.reason_es, sizeof(out.reason_es),
                  restricted ? "Restricción comercial activa" : trade_route_kind_es(out.route_kind));
    }
    return out;
}

std::int32_t WorldMarket::compute_trade_efficiency_pct(
    std::uint16_t actor_a,
    std::uint16_t actor_b) const noexcept {
    return compute_trade_efficiency_detail(actor_a, actor_b).total_pct;
}

bool WorldMarket::is_vassal_of(std::uint16_t subject_actor, std::uint16_t overlord_actor) const noexcept {
    if (subject_actor == overlord_actor) return false;
    if (is_outmap_actor(subject_actor)) {
        const OutmapNation* om = outmap_nation_by_actor(subject_actor);
        if (om == nullptr || !om->active || !om->is_colonial_subject()) return false;
        return om->overlord_actor_id == overlord_actor || root_onmap_overlord(subject_actor) == overlord_actor;
    }
    if (subject_actor < onmap_nation_count_ && overlord_actor < onmap_nation_count_ && diplo_ != nullptr) {
        return diplo_->is_vassal_of(
            static_cast<std::uint8_t>(subject_actor),
            static_cast<std::uint8_t>(overlord_actor));
    }
    return false;
}

// ============================================================================
// Integración con reservas críticas, deseadas, máximas y compromisos (Prompt 1)
// ============================================================================

std::int64_t WorldMarket::actor_critical_reserve(std::uint16_t actor_id, ResourceId r) const noexcept {
    if (!is_any_resource(r)) return 0;
    const std::size_t ridx = res_to_idx(r);
    if (actor_id < onmap_nation_count_ && econ_ != nullptr) {
        const NationalEconomy* ne = econ_->nation_economy(static_cast<std::uint8_t>(actor_id));
        if (ne == nullptr) return 0;
        return std::max<std::int64_t>(0, ne->forecast.critical_reserve[ridx]);
    }
    if (const OutmapNation* om = outmap_nation_by_actor(actor_id)) {
        return (r == ResourceId::Money) ? 200 : om->critical_reserve[ridx];
    }
    return 0;
}

std::int64_t WorldMarket::actor_desired_reserve(std::uint16_t actor_id, ResourceId r) const noexcept {
    if (!is_any_resource(r)) return 0;
    const std::size_t ridx = res_to_idx(r);
    if (actor_id < onmap_nation_count_ && econ_ != nullptr) {
        const NationalEconomy* ne = econ_->nation_economy(static_cast<std::uint8_t>(actor_id));
        if (ne == nullptr) return 0;
        return std::max<std::int64_t>(0, ne->forecast.desired_reserve[ridx]);
    }
    if (const OutmapNation* om = outmap_nation_by_actor(actor_id)) {
        return (r == ResourceId::Money) ? 1000 : om->target_reserve[ridx];
    }
    return 0;
}

std::int64_t WorldMarket::actor_max_reserve(std::uint16_t actor_id, ResourceId r) const noexcept {
    if (!is_any_resource(r)) return 0;
    const std::size_t ridx = res_to_idx(r);
    if (actor_id < onmap_nation_count_ && econ_ != nullptr) {
        const NationalEconomy* ne = econ_->nation_economy(static_cast<std::uint8_t>(actor_id));
        if (ne == nullptr) return 0;
        return std::max<std::int64_t>(0, ne->forecast.max_reserve[ridx]);
    }
    if (const OutmapNation* om = outmap_nation_by_actor(actor_id)) {
        return (r == ResourceId::Money) ? 50000 : om->max_reserve[ridx];
    }
    return 0;
}

std::int64_t WorldMarket::actor_daily_net_before_trade(std::uint16_t actor_id, ResourceId r) const noexcept {
    if (!is_any_resource(r)) return 0;
    const std::size_t ridx = res_to_idx(r);
    if (actor_id < onmap_nation_count_ && econ_ != nullptr) {
        const NationalEconomy* ne = econ_->nation_economy(static_cast<std::uint8_t>(actor_id));
        if (ne == nullptr) return 0;
        if (r == ResourceId::Money) return ne->balance;
        return ne->resources[ridx].production - ne->resources[ridx].consumption;
    }
    if (const OutmapNation* om = outmap_nation_by_actor(actor_id)) {
        return (r == ResourceId::Money) ? om->base_daily_income : om->net_daily_resource(ridx);
    }
    return 0;
}

std::int64_t WorldMarket::committed_daily_export(
    std::uint16_t actor_id,
    ResourceId r,
    bool include_proposed) const noexcept {
    if (!is_any_resource(r)) return 0;
    std::int64_t total = 0;
    for (const TradeAgreement& ag : agreements_) {
        const bool counted = (ag.state == ContractState::Active) ||
                             (include_proposed && ag.state == ContractState::Proposed);
        if (!counted) continue;
        if (ag.actor_a == actor_id) {
            const std::int64_t amt = ag.a_gives.get(r);
            if (amt > 0) total += amt;
        } else if (ag.actor_b == actor_id) {
            const std::int64_t amt = ag.b_gives.get(r);
            if (amt > 0) total += amt;
        }
    }
    return total;
}

std::int64_t WorldMarket::committed_daily_import(std::uint16_t actor_id, ResourceId r) const noexcept {
    if (!is_any_resource(r)) return 0;
    std::int64_t total = 0;
    for (const TradeAgreement& ag : agreements_) {
        if (ag.state != ContractState::Active) continue;
        if (ag.actor_b == actor_id) {
            const ResourceBundle a_in = ag.a_gives.scaled_by_pct(ag.efficiency_pct, false);
            const std::int64_t amt = a_in.get(r);
            if (amt > 0) total += amt;
        } else if (ag.actor_a == actor_id) {
            const ResourceBundle b_in = ag.b_gives.scaled_by_pct(ag.efficiency_pct, false);
            const std::int64_t amt = b_in.get(r);
            if (amt > 0) total += amt;
        }
    }
    return total;
}

std::int64_t WorldMarket::available_daily_export_surplus(std::uint16_t actor_id, ResourceId r) const noexcept {
    if (!is_valid_actor(actor_id) || !is_any_resource(r)) return 0;
    // Regla Darkest Hour: los contratos recurrentes solo pueden usar el excedente neto diario
    // (producción - consumo - compromisos diarios ya firmados), nunca las reservas acumuladas.
    const std::int64_t daily_net = actor_daily_net_before_trade(actor_id, r);
    const std::int64_t committed = committed_daily_export(actor_id, r, false);
    const std::int64_t usable = daily_net - committed;
    return (usable > 0) ? usable : 0;
}

std::int64_t WorldMarket::available_spot_stock(std::uint16_t actor_id, ResourceId r) const noexcept {
    if (!is_valid_actor(actor_id) || !is_any_resource(r)) return 0;
    const std::int64_t stock = actor_stock(actor_id, r);
    if (r == ResourceId::Money) {
        return (stock > 0) ? stock : 0;
    }
    const std::int64_t reserve_floor = config_.protect_critical_reserves ? actor_critical_reserve(actor_id, r) : 0;
    const std::int64_t usable = stock - reserve_floor;
    return (usable > 0) ? usable : 0;
}

std::int64_t WorldMarket::available_exportable_surplus(std::uint16_t actor_id, ResourceId r) const noexcept {
    return available_daily_export_surplus(actor_id, r);
}

std::int64_t WorldMarket::internal_unit_value_for(std::uint16_t actor_id, ResourceId r) const noexcept {
    if (r == ResourceId::Money) return 1;
    if (!is_tradable_resource(r)) return 0;
    const std::int64_t base = std::max<std::int64_t>(1, config_.reference_weights[res_to_idx(r)]);
    const std::int64_t stock = actor_stock(actor_id, r);
    const std::int64_t crit = std::max<std::int64_t>(10, actor_critical_reserve(actor_id, r));
    const std::int64_t desired = std::max<std::int64_t>(crit + 10, actor_desired_reserve(actor_id, r));
    const std::int64_t net = actor_daily_net_before_trade(actor_id, r);

    // Valoración subjetiva según escasez propia (NO es precio global obligatorio).
    std::int32_t mult_pct = 100;
    if (stock <= crit) mult_pct += 55;
    else if (stock < desired) mult_pct += 20;
    else if (stock > actor_max_reserve(actor_id, r)) mult_pct -= 25;
    if (net < 0) mult_pct += 20;
    else if (net > 0 && stock >= desired) mult_pct -= 15;
    mult_pct = clamp_i32(mult_pct, 55, 190);
    return std::max<std::int64_t>(1, (base * static_cast<std::int64_t>(mult_pct) + 50LL) / 100LL);
}

std::int64_t WorldMarket::suggested_daily_money_counterpart(
    std::uint16_t exporter_id,
    std::uint16_t importer_id,
    const ResourceBundle& exporter_gives) const noexcept {
    std::int64_t total = 0;
    for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
        if (exporter_gives.amounts[r] <= 0) continue;
        const auto rid = static_cast<ResourceId>(r);
        const std::int64_t u_exp = internal_unit_value_for(exporter_id, rid);
        const std::int64_t u_imp = internal_unit_value_for(importer_id, rid);
        total += exporter_gives.amounts[r] * ((u_exp + u_imp + 1LL) / 2LL);
    }
    return total;
}

bool WorldMarket::check_reserve_safety(
    std::uint16_t actor_id,
    const ResourceBundle& outgoing,
    bool is_permanent,
    std::int32_t /*frequency_days*/,
    std::uint64_t ignore_agreement_id,
    TradeRejectReason* out_reason,
    char* out_reason_es,
    std::size_t out_reason_sz) const noexcept {
    if (outgoing.is_empty()) return true;

    for (std::size_t r = 0; r < kResourceCount; ++r) {
        const std::int64_t amt = outgoing.amounts[r];
        if (amt <= 0) continue;
        const auto rid = static_cast<ResourceId>(r);
        const std::int64_t stock = actor_stock(actor_id, rid);
        std::int64_t already_committed = 0;
        if (is_permanent) {
            for (const TradeAgreement& ag : agreements_) {
                if (ag.agreement_id == ignore_agreement_id || ag.state != ContractState::Active) continue;
                if (ag.actor_a == actor_id && ag.a_gives.amounts[r] > 0) {
                    already_committed += ag.a_gives.amounts[r];
                } else if (ag.actor_b == actor_id && ag.b_gives.amounts[r] > 0) {
                    already_committed += ag.b_gives.amounts[r];
                }
            }
        }
        const std::int64_t needed_now = amt;

        if (r == res_to_idx(ResourceId::Money)) {
            if (stock < already_committed + needed_now) {
                char msg[160];
                std::snprintf(msg, sizeof(msg), "%s sin dinero suficiente (caja %lld, req %lld)",
                              actor_name_es(actor_id), static_cast<long long>(stock),
                              static_cast<long long>(already_committed + needed_now));
                set_reason(TradeRejectReason::InsufficientFunds, msg, out_reason, out_reason_es, out_reason_sz);
                return false;
            }
            continue;
        }

        if (is_permanent) {
            // Modelo Darkest Hour: los acuerdos recurrentes dependen exclusivamente del flujo diario
            // disponible (producción - consumo - compromisos activos), nunca de la reserva acumulada.
            const std::int64_t daily_net = actor_daily_net_before_trade(actor_id, rid);
            const std::int64_t daily_avail = daily_net - already_committed;
            if (daily_avail < needed_now) {
                char msg[160];
                std::snprintf(msg, sizeof(msg),
                              "%s sin excedente diario de %s (disp %+lld/d, req %lld/d)",
                              actor_name_es(actor_id), resource_name_es(rid),
                              static_cast<long long>(daily_avail),
                              static_cast<long long>(needed_now));
                set_reason(TradeRejectReason::InsufficientDailySurplus, msg, out_reason, out_reason_es, out_reason_sz);
                return false;
            }
            continue;
        }

        // Operación puntual (Spot): transacción única respaldada por existencias acumuladas.
        if (stock < needed_now) {
            char msg[160];
            std::snprintf(msg, sizeof(msg), "%s sin existencias de %s",
                          actor_name_es(actor_id), resource_name_es(rid));
            set_reason(TradeRejectReason::InsufficientStock, msg, out_reason, out_reason_es, out_reason_sz);
            return false;
        }

        if (config_.protect_critical_reserves) {
            const std::int64_t crit = actor_critical_reserve(actor_id, rid);
            if (stock - needed_now < crit) {
                char msg[160];
                std::snprintf(msg, sizeof(msg), "%s protege su reserva crítica de %s (%lld)",
                              actor_name_es(actor_id), resource_name_es(rid), static_cast<long long>(crit));
                set_reason(TradeRejectReason::CriticalReserveProtected, msg, out_reason, out_reason_es, out_reason_sz);
                return false;
            }
        }
    }
    return true;
}

bool WorldMarket::actor_at_war(std::uint16_t actor_id) const noexcept {
    if (diplo_ == nullptr) return false;
    if (actor_id < onmap_nation_count_) {
        return diplo_->count_active_wars(static_cast<std::uint8_t>(actor_id)) > 0U;
    }
    const std::uint16_t ov = root_onmap_overlord(actor_id);
    if (ov < onmap_nation_count_) {
        return diplo_->count_active_wars(static_cast<std::uint8_t>(ov)) > 0U;
    }
    return false;
}

bool WorldMarket::actor_in_fiscal_crisis(std::uint16_t actor_id) const noexcept {
    if (actor_id < onmap_nation_count_ && econ_ != nullptr) {
        const NationalEconomy* ne = econ_->nation_economy(static_cast<std::uint8_t>(actor_id));
        if (ne == nullptr) return false;
        const std::int64_t cash = ne->resources[res_to_idx(ResourceId::Money)].stock;
        return ne->forecast.insolvency_risk == InsolvencyRisk::Insolvent ||
               ne->forecast.insolvency_risk == InsolvencyRisk::Critical ||
               ne->crisis.stage >= CrisisStage::SuspendOptionalExpenses ||
               (ne->balance < -10 && cash < 300);
    }
    if (const OutmapNation* om = outmap_nation_by_actor(actor_id)) {
        return om->fiscal_crisis || om->money < 250;
    }
    return false;
}

const WorldMarket::PairTradeStat* WorldMarket::find_pair_stat(std::uint16_t a, std::uint16_t b) const noexcept {
    const std::size_t sa = actor_to_cache_slot(a);
    const std::size_t sb = actor_to_cache_slot(b);
    if (sa >= kMaxCachedMarketActors || sb >= kMaxCachedMarketActors || sa == sb) return nullptr;
    const std::size_t lo = std::min(sa, sb);
    const std::size_t hi = std::max(sa, sb);
    const std::uint32_t key = static_cast<std::uint32_t>((lo << 8U) | hi);
    for (const PairStatEntry& e : pair_stats_) {
        if (e.key == key) return &e.stat;
    }
    return nullptr;
}

WorldMarket::PairTradeStat* WorldMarket::find_or_create_pair_stat(std::uint16_t a, std::uint16_t b) noexcept {
    const std::size_t sa = actor_to_cache_slot(a);
    const std::size_t sb = actor_to_cache_slot(b);
    if (sa >= kMaxCachedMarketActors || sb >= kMaxCachedMarketActors || sa == sb) return nullptr;
    const std::size_t lo = std::min(sa, sb);
    const std::size_t hi = std::max(sa, sb);
    const std::uint32_t key = static_cast<std::uint32_t>((lo << 8U) | hi);
    for (PairStatEntry& e : pair_stats_) {
        if (e.key == key) return &e.stat;
    }
    if (pair_stats_.size() >= 1024U) return nullptr;
    PairStatEntry entry{};
    entry.key = key;
    for (auto& cd : entry.stat.res_cooldown_until) cd = -1000000000LL;
    pair_stats_.push_back(entry);
    return &pair_stats_.back().stat;
}

std::int32_t WorldMarket::pair_reliability_pct(std::uint16_t actor_a, std::uint16_t actor_b) const noexcept {
    const PairTradeStat* st = find_pair_stat(actor_a, actor_b);
    if (st == nullptr) return 85;
    const std::int32_t total = static_cast<std::int32_t>(st->fulfilled + st->missed + st->rejected);
    if (total == 0) return 85;
    const std::int32_t raw = static_cast<std::int32_t>(
        ((static_cast<std::int64_t>(st->fulfilled) * 100LL + 120LL) -
         static_cast<std::int64_t>(st->missed) * 85LL -
         static_cast<std::int64_t>(st->rejected) * 35LL) /
        std::max<std::int32_t>(1, total + 1));
    return clamp_i32(raw, 10, 100);
}

bool WorldMarket::is_pair_on_cooldown(
    std::uint16_t a,
    std::uint16_t b,
    ResourceId r,
    simulation::WorldTime now) const noexcept {
    const PairTradeStat* st = find_pair_stat(a, b);
    if (st == nullptr) return false;
    if (now < st->cooldown_until) return true;
    const std::size_t ridx = res_to_idx(r);
    if (ridx < kTradableResourceCount && now < st->res_cooldown_until[ridx]) return true;
    return false;
}

void WorldMarket::set_pair_cooldown(
    std::uint16_t a,
    std::uint16_t b,
    ResourceId r,
    simulation::WorldTime until) noexcept {
    PairTradeStat* st = find_or_create_pair_stat(a, b);
    if (st == nullptr) return;
    if (r == ResourceId::Money || !is_tradable_resource(r)) {
        if (until > st->cooldown_until) st->cooldown_until = until;
    } else {
        const std::size_t ridx = res_to_idx(r);
        if (until > st->res_cooldown_until[ridx]) st->res_cooldown_until[ridx] = until;
    }
}

TradeEvaluation WorldMarket::evaluate_proposal(
    std::uint16_t evaluating_actor,
    std::uint16_t counterparty_actor,
    const ResourceBundle& evaluator_gives,
    const ResourceBundle& evaluator_receives,
    bool is_permanent,
    std::int32_t frequency_days,
    bool is_allied_aid) const noexcept {
    TradeEvaluation ev{};
    if (!is_valid_actor(evaluating_actor) || !is_valid_actor(counterparty_actor) ||
        evaluating_actor == counterparty_actor) {
        ev.blocker = TradeRejectReason::InvalidTrader;
        copy_cstr(ev.reason_es, sizeof(ev.reason_es), "Actor inválido");
        return ev;
    }

    TradeRejectReason can_r = TradeRejectReason::None;
    if (!can_trade(evaluating_actor, counterparty_actor, &can_r)) {
        ev.blocker = can_r;
        copy_cstr(ev.reason_es, sizeof(ev.reason_es), trade_reject_reason_es(can_r));
        return ev;
    }

    const TradeEfficiencyBreakdown ef = compute_trade_efficiency_detail(evaluating_actor, counterparty_actor);
    ev.efficiency_pct = ef.total_pct;
    const DarkestHourTradePolicy* pol = trade_policy_for_actor(evaluating_actor);
    const std::int32_t min_eff = (pol != nullptr) ? pol->min_efficiency_pct : config_.min_new_trade_efficiency_pct;
    if (!is_allied_aid && ef.total_pct < min_eff && !is_vassal_of(evaluating_actor, counterparty_actor)) {
        ev.blocker = TradeRejectReason::LowEfficiency;
        copy_cstr(ev.reason_es, sizeof(ev.reason_es), "Eficiencia comercial insuficiente");
        return ev;
    }

    TradeRejectReason res_r = TradeRejectReason::None;
    char res_msg[96] = {};
    if (!check_reserve_safety(evaluating_actor, evaluator_gives, is_permanent, frequency_days,
                              0ULL, &res_r, res_msg, sizeof(res_msg))) {
        ev.blocker = res_r;
        copy_cstr(ev.reason_es, sizeof(ev.reason_es), res_msg);
        return ev;
    }

    // Reglas comerciales de Darkest Hour del evaluador (si no es ayuda aliada explícita).
    if (pol != nullptr && !is_allied_aid) {
        for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
            const ResourceTradeRule& rl = pol->rules[r];
            if (evaluator_gives.amounts[r] > 0 && (!rl.allow_export || rl.stockpile)) {
                ev.blocker = TradeRejectReason::CriticalReserveProtected;
                copy_cstr(ev.reason_es, sizeof(ev.reason_es), "Política protege existencias contra exportación");
                return ev;
            }
            if (evaluator_receives.amounts[r] > 0 && !rl.allow_import) {
                ev.blocker = TradeRejectReason::PartnerDeclined;
                copy_cstr(ev.reason_es, sizeof(ev.reason_es), "Política comercial bloquea importación");
                return ev;
            }
        }
        // Tope de gasto monetario respecto a liquidez y estado fiscal.
        if (evaluator_gives.money() > 0) {
            const std::int64_t daily_cash_out = evaluator_gives.money();
            const std::int64_t stock_m = actor_money(evaluating_actor);
            const std::int64_t max_budget = std::max<std::int64_t>(
                25LL, (stock_m * static_cast<std::int64_t>(pol->max_cash_spend_pct)) / 100LL);
            const bool urgent_need = [&]() noexcept {
                for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
                    if (evaluator_receives.amounts[r] > 0 &&
                        actor_stock(evaluating_actor, static_cast<ResourceId>(r)) <
                            actor_desired_reserve(evaluating_actor, static_cast<ResourceId>(r))) {
                        return true;
                    }
                }
                return false;
            }();
            if (stock_m < 2500 && daily_cash_out > max_budget && !urgent_need) {
                ev.blocker = TradeRejectReason::InsufficientFunds;
                copy_cstr(ev.reason_es, sizeof(ev.reason_es), "Supera el presupuesto monetario comercial");
                return ev;
            }
        }
    }

    // Si alguien nos solicita ayuda aliada (entregamos sin recibir equivalente), exigir alianza y reservas sanas.
    const bool receiving_free_aid = is_allied_aid && evaluator_gives.is_empty() && !evaluator_receives.is_empty();
    const bool donating_allied_aid = is_allied_aid && !evaluator_gives.is_empty() &&
                                     evaluator_receives.total_physical() == 0 && evaluator_receives.money() <= 5;
    if (donating_allied_aid) {
        bool allied_pair = is_vassal_of(counterparty_actor, evaluating_actor) ||
                           is_vassal_of(evaluating_actor, counterparty_actor);
        if (!allied_pair && evaluating_actor < onmap_nation_count_ && counterparty_actor < onmap_nation_count_ && diplo_ != nullptr) {
            allied_pair = diplo_->are_allied(static_cast<std::uint8_t>(evaluating_actor),
                                             static_cast<std::uint8_t>(counterparty_actor));
        }
        if (!allied_pair || (pol != nullptr && !pol->help_allies) || actor_in_fiscal_crisis(evaluating_actor)) {
            ev.blocker = TradeRejectReason::PartnerDeclined;
            copy_cstr(ev.reason_es, sizeof(ev.reason_es), "Donante no puede conceder ayuda aliada");
            return ev;
        }
        for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
            if (evaluator_gives.amounts[r] <= 0) continue;
            const auto rid = static_cast<ResourceId>(r);
            if (actor_stock(evaluating_actor, rid) - evaluator_gives.amounts[r] < actor_desired_reserve(evaluating_actor, rid)) {
                ev.blocker = TradeRejectReason::CriticalReserveProtected;
                copy_cstr(ev.reason_es, sizeof(ev.reason_es), "Donación compromete reserva deseada");
                return ev;
            }
        }
    }

    // Valorar subjetivamente lo que entrega y recibe esta nación (con eficiencia aplicada).
    const ResourceBundle recv_eff = evaluator_receives.scaled_by_pct(ef.total_pct, false);
    for (std::size_t r = 0; r < kResourceCount; ++r) {
        const auto rid = static_cast<ResourceId>(r);
        const std::int64_t uval = internal_unit_value_for(evaluating_actor, rid);
        ev.given_value += evaluator_gives.amounts[r] * uval;
        ev.received_value += recv_eff.amounts[r] * uval;
    }

    // Bloqueo de acuerdos absurdamente ruinosos incluso entre aliados (salvo ayuda aliada explícita).
    if (!is_allied_aid && ev.given_value > 0 && (ev.received_value * 100LL < ev.given_value * 70LL)) {
        ev.score = -65;
        ev.acceptable = false;
        ev.blocker = TradeRejectReason::PartnerDeclined;
        copy_cstr(ev.reason_es, sizeof(ev.reason_es), "Intercambio ruinoso bajo valor mínimo");
        return ev;
    }

    std::int32_t score = 0;
    if (receiving_free_aid) {
        score = 65;
    } else if (donating_allied_aid) {
        score = 22;
    } else if (ev.given_value > 0) {
        score = clamp_i32(static_cast<std::int32_t>(((ev.received_value - ev.given_value) * 100LL) / ev.given_value), -80, 80);
    } else if (ev.received_value > 0) {
        score = 60;
    }

    // Ajustes diplomáticos y de fiabilidad histórica bilateral.
    if (evaluating_actor < onmap_nation_count_ && counterparty_actor < onmap_nation_count_ && diplo_ != nullptr) {
        const auto& rel = diplo_->relation(static_cast<std::uint8_t>(evaluating_actor),
                                           static_cast<std::uint8_t>(counterparty_actor));
        score += clamp_i32(rel.opinion / 10, -15, 15);
        if (diplo_->are_allied(static_cast<std::uint8_t>(evaluating_actor),
                               static_cast<std::uint8_t>(counterparty_actor))) {
            score += 18;
        }
        if (rel.trust < 30) score -= 12;
    } else if (const OutmapNation* om = outmap_nation_by_actor(evaluating_actor)) {
        if (counterparty_actor < onmap_nation_count_) {
            score += clamp_i32(om->relation_score[counterparty_actor] / 8, -15, 15);
        }
        if (om->overlord_actor_id == counterparty_actor || root_onmap_overlord(evaluating_actor) == counterparty_actor) {
            score += 25;
        }
    }

    const std::int32_t rel_pct = pair_reliability_pct(evaluating_actor, counterparty_actor);
    if (rel_pct < 55) score -= (55 - rel_pct) / 2;

    ev.score = clamp_i32(score, -100, 100);
    ev.acceptable = (ev.score >= -12);
    if (ev.acceptable) {
        copy_cstr(ev.reason_es, sizeof(ev.reason_es),
                  is_allied_aid ? "Ayuda aliada aprobada"
                                : ((ev.score >= 15) ? "Acuerdo muy favorable" : "Condiciones aceptables"));
    } else {
        ev.blocker = TradeRejectReason::PartnerDeclined;
        copy_cstr(ev.reason_es, sizeof(ev.reason_es), "Condiciones desfavorables para el socio");
    }
    return ev;
}

// ============================================================================
// Acuerdos comerciales permanentes multi-recurso
// ============================================================================

const TradeAgreement* WorldMarket::find_agreement(std::uint64_t agreement_id) const noexcept {
    for (const TradeAgreement& ag : agreements_) {
        if (ag.agreement_id == agreement_id) return &ag;
    }
    return nullptr;
}

std::size_t WorldMarket::active_agreement_count_for(std::uint16_t actor_id) const noexcept {
    std::size_t cnt = 0;
    for (const TradeAgreement& ag : agreements_) {
        if (ag.is_open_contract() && (ag.actor_a == actor_id || ag.actor_b == actor_id)) {
            ++cnt;
        }
    }
    return cnt;
}

std::size_t WorldMarket::pending_agreement_count_for(std::uint16_t actor_id) const noexcept {
    std::size_t cnt = 0;
    for (const TradeAgreement& ag : agreements_) {
        if (ag.is_pending_proposal() && (ag.actor_a == actor_id || ag.actor_b == actor_id)) {
            ++cnt;
        }
    }
    return cnt;
}

std::int64_t WorldMarket::net_daily_trade_flow(std::uint16_t actor_id, ResourceId r) const noexcept {
    if (!is_any_resource(r)) return 0;
    std::int64_t net = 0;
    for (const TradeAgreement& ag : agreements_) {
        if (ag.state != ContractState::Active) continue;
        // El exportador compromete el 100% pactado; el importador recibe la cantidad escalada por eficiencia.
        const ResourceBundle a_out = ag.a_gives;
        const ResourceBundle b_out = ag.b_gives;
        const ResourceBundle a_in  = ag.a_gives.scaled_by_pct(ag.efficiency_pct, false);
        const ResourceBundle b_in  = ag.b_gives.scaled_by_pct(ag.efficiency_pct, false);
        if (ag.actor_a == actor_id) {
            net += (b_in.get(r) - a_out.get(r));
        } else if (ag.actor_b == actor_id) {
            net += (a_in.get(r) - b_out.get(r));
        }
    }
    return net;
}

std::int64_t WorldMarket::net_daily_trade_money(std::uint16_t actor_id) const noexcept {
    return net_daily_trade_flow(actor_id, ResourceId::Money);
}

bool WorldMarket::propose_trade_agreement(
    std::uint16_t actor_a,
    std::uint16_t actor_b,
    const ResourceBundle& a_gives,
    const ResourceBundle& b_gives,
    std::int32_t frequency_days,
    std::int32_t duration_days,
    std::int32_t priority,
    bool auto_created,
    bool is_allied_aid,
    bool immediate_ai_eval,
    std::uint64_t* out_agreement_id,
    TradeRejectReason* out_reason,
    char* out_reason_es,
    std::size_t out_reason_sz) noexcept {
    if (!initialized_ || !is_valid_actor(actor_a) || !is_valid_actor(actor_b) || actor_a == actor_b) {
        set_reason(TradeRejectReason::InvalidTrader, "Socios comerciales inválidos", out_reason, out_reason_es, out_reason_sz);
        return false;
    }
    if (!a_gives.is_valid() || !b_gives.is_valid() || (a_gives.is_empty() && b_gives.is_empty())) {
        set_reason(TradeRejectReason::InvalidTerms, "El contrato debe incluir al menos un recurso", out_reason, out_reason_es, out_reason_sz);
        return false;
    }
    if (active_agreement_count_for(actor_a) >= config_.max_agreements_per_actor ||
        active_agreement_count_for(actor_b) >= config_.max_agreements_per_actor) {
        set_reason(TradeRejectReason::TooManyAgreements, "Se alcanzó el máximo de acuerdos activos", out_reason, out_reason_es, out_reason_sz);
        return false;
    }

    TradeRejectReason blk = TradeRejectReason::None;
    if (!can_trade(actor_a, actor_b, &blk)) {
        if (blk == TradeRejectReason::WarBlockade) ++diagnostics_.trades_blocked_war;
        else if (blk == TradeRejectReason::EmbargoBlocked) ++diagnostics_.trades_blocked_embargo;
        else if (blk == TradeRejectReason::MaritimeBlockade) ++diagnostics_.trades_blocked_blockade;
        set_reason(blk, trade_reject_reason_es(blk), out_reason, out_reason_es, out_reason_sz);
        return false;
    }

    const TradeEfficiencyBreakdown ef = compute_trade_efficiency_detail(actor_a, actor_b);
    if (!is_allied_aid && ef.total_pct < config_.min_new_trade_efficiency_pct) {
        set_reason(TradeRejectReason::LowEfficiency, "Eficiencia inferior al mínimo permitido", out_reason, out_reason_es, out_reason_sz);
        return false;
    }
    if (!is_allied_aid && ef.restriction == TradeRestrictionKind::TradeRestriction) {
        set_reason(TradeRejectReason::TradeRestricted, "Restricción comercial impide nuevos acuerdos", out_reason, out_reason_es, out_reason_sz);
        return false;
    }

    (void)frequency_days;
    constexpr std::int32_t safe_freq = 1; // Ejecución estrictamente diaria (modelo Darkest Hour).
    const std::int32_t safe_dur = clamp_i32(duration_days, 0, 1825);
    const std::int32_t safe_prio = clamp_i32(priority, 1, 5);

    // Verificar reservas críticas y compromisos existentes del proponente.
    TradeRejectReason res_r = TradeRejectReason::None;
    char res_msg[96] = {};
    if (!check_reserve_safety(actor_a, a_gives, true, safe_freq, 0ULL, &res_r, res_msg, sizeof(res_msg))) {
        if (res_r == TradeRejectReason::CriticalReserveProtected) ++diagnostics_.critical_reserve_blocks;
        set_reason(res_r, res_msg, out_reason, out_reason_es, out_reason_sz);
        return false;
    }

    const simulation::WorldTime now = (sim_ != nullptr) ? sim_->current_time() : 0;
    TradeAgreement ag{};
    ag.agreement_id = next_agreement_id_++;
    ag.actor_a = actor_a;
    ag.actor_b = actor_b;
    ag.a_gives = a_gives;
    ag.b_gives = b_gives;
    ag.frequency_days = safe_freq;
    ag.duration_days = safe_dur;
    ag.priority = safe_prio;
    ag.efficiency_pct = ef.total_pct;
    ag.route_kind = ef.route_kind;
    ag.state = ContractState::Proposed;
    ag.active = false;
    ag.auto_created = auto_created;
    ag.is_allied_aid = is_allied_aid;
    ag.is_unilateral_tribute = (b_gives.is_empty() && !a_gives.is_empty()) || (a_gives.is_empty() && !b_gives.is_empty());
    ag.created_time = now;
    ag.offer_expires_at = now + config_.proposal_lifetime_seconds;
    copy_cstr(ag.last_note_es, sizeof(ag.last_note_es), "Pendiente de aceptación");

    ++diagnostics_.agreements_proposed;
    agreements_.push_back(ag);
    prune_closed_records();

    if (out_agreement_id != nullptr) *out_agreement_id = ag.agreement_id;

    if (immediate_ai_eval) {
        const TradeEvaluation eval = evaluate_proposal(actor_b, actor_a, b_gives, a_gives, true, safe_freq, is_allied_aid);
        if (eval.acceptable) {
            return accept_trade_agreement(actor_b, ag.agreement_id, out_reason, out_reason_es, out_reason_sz);
        }
        (void)reject_trade_agreement(actor_b, ag.agreement_id, eval.reason_es);
        set_reason(eval.blocker == TradeRejectReason::None ? TradeRejectReason::PartnerDeclined : eval.blocker,
                   eval.reason_es, out_reason, out_reason_es, out_reason_sz);
        return false;
    }

    char alert_msg[160];
    std::snprintf(alert_msg, sizeof(alert_msg), "%s propone acuerdo comercial a %s",
                  actor_name_es(actor_a), actor_name_es(actor_b));
    push_alert(now, ag.primary_resource(), actor_b, alert_msg);
    set_reason(TradeRejectReason::None, "Oferta de acuerdo enviada", out_reason, out_reason_es, out_reason_sz);
    diagnostics_.market_checksum = compute_checksum();
    return true;
}

bool WorldMarket::accept_trade_agreement(
    std::uint16_t accepting_actor,
    std::uint64_t agreement_id,
    TradeRejectReason* out_reason,
    char* out_reason_es,
    std::size_t out_reason_sz) noexcept {
    if (!initialized_) return false;
    TradeAgreement* ag = nullptr;
    for (TradeAgreement& item : agreements_) {
        if (item.agreement_id == agreement_id) { ag = &item; break; }
    }
    if (ag == nullptr) {
        set_reason(TradeRejectReason::OfferNotFound, "Acuerdo no encontrado", out_reason, out_reason_es, out_reason_sz);
        return false;
    }
    if (!ag->is_pending_proposal()) {
        set_reason(TradeRejectReason::InvalidTerms, "El acuerdo no está pendiente", out_reason, out_reason_es, out_reason_sz);
        return false;
    }
    if (accepting_actor != ag->actor_b) {
        set_reason(TradeRejectReason::NotRecipient, "Solo la nación destinataria puede aceptar", out_reason, out_reason_es, out_reason_sz);
        return false;
    }

    const simulation::WorldTime now = (sim_ != nullptr) ? sim_->current_time() : 0;
    TradeRejectReason blk = TradeRejectReason::None;
    if (!can_trade(ag->actor_a, ag->actor_b, &blk)) {
        set_reason(blk, trade_reject_reason_es(blk), out_reason, out_reason_es, out_reason_sz);
        return false;
    }
    const std::uint64_t sup_id = ag->supersedes_agreement_id;
    TradeRejectReason res_r = TradeRejectReason::None;
    char res_msg[96] = {};
    if (!check_reserve_safety(ag->actor_a, ag->a_gives, true, ag->frequency_days, sup_id, &res_r, res_msg, sizeof(res_msg)) ||
        !check_reserve_safety(ag->actor_b, ag->b_gives, true, ag->frequency_days, sup_id, &res_r, res_msg, sizeof(res_msg))) {
        if (res_r == TradeRejectReason::CriticalReserveProtected) ++diagnostics_.critical_reserve_blocks;
        set_reason(res_r, res_msg, out_reason, out_reason_es, out_reason_sz);
        return false;
    }

    // Si este acuerdo modifica uno anterior, archivar el anterior de forma atómica.
    if (sup_id != 0ULL) {
        for (TradeAgreement& old_ag : agreements_) {
            if (old_ag.agreement_id == sup_id && old_ag.is_open_contract()) {
                old_ag.state = ContractState::Modified;
                old_ag.active = false;
                old_ag.end_reason = AgreementEndReason::ReplacedByModification;
                copy_cstr(old_ag.last_note_es, sizeof(old_ag.last_note_es), "Sustituido por renegociación");
                ++diagnostics_.agreements_modified;
                break;
            }
        }
    }

    const TradeEfficiencyBreakdown ef = compute_trade_efficiency_detail(ag->actor_a, ag->actor_b);
    ag->frequency_days = 1;
    ag->efficiency_pct = ef.total_pct;
    ag->route_kind = ef.route_kind;
    ag->state = ContractState::Active;
    ag->active = true;
    ag->end_reason = AgreementEndReason::None;
    ag->next_settlement_time = now + config_.cycle_interval_seconds;
    ag->expires_at = (ag->duration_days > 0)
        ? (now + static_cast<std::int64_t>(ag->duration_days) * config_.cycle_interval_seconds)
        : 0;
    copy_cstr(ag->last_note_es, sizeof(ag->last_note_es), "Acuerdo diario activo");

    ++diagnostics_.agreements_created;
    if (ag->is_allied_aid) ++diagnostics_.allied_aid_agreements;

    char alert_msg[160];
    std::snprintf(alert_msg, sizeof(alert_msg), "Acuerdo firmado entre %s y %s (%d%% ef.)",
                  actor_name_es(ag->actor_a), actor_name_es(ag->actor_b), ag->efficiency_pct);
    push_alert(now, ag->primary_resource(), ag->actor_a, alert_msg);
    set_reason(TradeRejectReason::None, "Acuerdo comercial activado", out_reason, out_reason_es, out_reason_sz);
    diagnostics_.market_checksum = compute_checksum();
    return true;
}

bool WorldMarket::reject_trade_agreement(
    std::uint16_t rejecting_actor,
    std::uint64_t agreement_id,
    const char* note_es) noexcept {
    if (!initialized_) return false;
    for (TradeAgreement& ag : agreements_) {
        if (ag.agreement_id != agreement_id || !ag.is_pending_proposal()) continue;
        if (rejecting_actor != ag.actor_b && rejecting_actor != ag.actor_a) return false;
        ag.state = ContractState::Rejected;
        ag.active = false;
        ag.end_reason = AgreementEndReason::Rejected;
        copy_cstr(ag.last_note_es, sizeof(ag.last_note_es), (note_es && note_es[0]) ? note_es : "Rechazado por socio");
        ++diagnostics_.agreements_rejected;
        const simulation::WorldTime now = (sim_ != nullptr) ? sim_->current_time() : 0;
        if (PairTradeStat* st = find_or_create_pair_stat(ag.actor_a, ag.actor_b)) {
            if (st->rejected < 65000U) ++st->rejected;
        }
        set_pair_cooldown(
            ag.actor_a, ag.actor_b, ag.primary_resource(),
            now + static_cast<std::int64_t>(config_.partner_weights.pair_rejection_cooldown_days) *
                      std::max<std::int64_t>(1LL, config_.cycle_interval_seconds));
        diagnostics_.market_checksum = compute_checksum();
        return true;
    }
    return false;
}

bool WorldMarket::modify_trade_agreement(
    std::uint16_t proposing_actor,
    std::uint64_t original_agreement_id,
    const ResourceBundle& new_proposer_gives,
    const ResourceBundle& new_partner_gives,
    std::int32_t frequency_days,
    std::int32_t duration_days,
    std::int32_t priority,
    std::uint64_t* out_new_agreement_id,
    TradeRejectReason* out_reason,
    char* out_reason_es,
    std::size_t out_reason_sz) noexcept {
    const TradeAgreement* orig = find_agreement(original_agreement_id);
    if (orig == nullptr || !orig->is_open_contract()) {
        set_reason(TradeRejectReason::OfferNotFound, "Contrato original no disponible", out_reason, out_reason_es, out_reason_sz);
        return false;
    }
    if (proposing_actor != orig->actor_a && proposing_actor != orig->actor_b) {
        set_reason(TradeRejectReason::InvalidTrader, "No pertenece a este contrato", out_reason, out_reason_es, out_reason_sz);
        return false;
    }
    const std::uint16_t partner = (proposing_actor == orig->actor_a) ? orig->actor_b : orig->actor_a;
    (void)frequency_days;
    std::uint64_t new_id = 0ULL;
    const bool ok = propose_trade_agreement(
        proposing_actor, partner, new_proposer_gives, new_partner_gives,
        1, duration_days, priority, false, orig->is_allied_aid, false,
        &new_id, out_reason, out_reason_es, out_reason_sz);
    if (!ok) return false;
    for (TradeAgreement& ag : agreements_) {
        if (ag.agreement_id == new_id) {
            ag.supersedes_agreement_id = original_agreement_id;
            copy_cstr(ag.last_note_es, sizeof(ag.last_note_es), "Propuesta de modificación");
            break;
        }
    }
    if (out_new_agreement_id != nullptr) *out_new_agreement_id = new_id;
    diagnostics_.market_checksum = compute_checksum();
    return true;
}

bool WorldMarket::cancel_trade_agreement(
    std::uint16_t actor_id,
    std::uint64_t agreement_id,
    AgreementEndReason reason) noexcept {
    if (!initialized_) return false;
    for (TradeAgreement& ag : agreements_) {
        if (ag.agreement_id != agreement_id) continue;
        if (!ag.is_open_contract() && !ag.is_pending_proposal()) return false;
        if (actor_id != kInvalidTraderActorId && ag.actor_a != actor_id && ag.actor_b != actor_id) {
            return false;
        }
        ag.state = ContractState::Cancelled;
        ag.active = false;
        ag.end_reason = reason;
        copy_cstr(ag.last_note_es, sizeof(ag.last_note_es), agreement_end_reason_es(reason));
        ++diagnostics_.agreements_cancelled;
        diagnostics_.market_checksum = compute_checksum();
        return true;
    }
    return false;
}

bool WorldMarket::suspend_trade_agreement(
    std::uint16_t actor_id,
    std::uint64_t agreement_id,
    ContractState state,
    const char* note_es) noexcept {
    if (!initialized_) return false;
    if (state != ContractState::SuspendedWar &&
        state != ContractState::SuspendedEmbargo &&
        state != ContractState::SuspendedBlockade &&
        state != ContractState::SuspendedLogistics &&
        state != ContractState::SuspendedShortage) {
        return false;
    }
    for (TradeAgreement& ag : agreements_) {
        if (ag.agreement_id != agreement_id || ag.state != ContractState::Active) continue;
        if (actor_id != kInvalidTraderActorId && ag.actor_a != actor_id && ag.actor_b != actor_id) return false;
        ag.state = state;
        ag.active = false;
        copy_cstr(ag.last_note_es, sizeof(ag.last_note_es), (note_es && note_es[0]) ? note_es : contract_state_es(state));
        ++diagnostics_.agreements_suspended;
        diagnostics_.market_checksum = compute_checksum();
        return true;
    }
    return false;
}

bool WorldMarket::resume_trade_agreement(
    std::uint16_t actor_id,
    std::uint64_t agreement_id,
    TradeRejectReason* out_reason) noexcept {
    if (!initialized_) return false;
    for (TradeAgreement& ag : agreements_) {
        if (ag.agreement_id != agreement_id || !ag.is_open_contract()) continue;
        if (actor_id != kInvalidTraderActorId && ag.actor_a != actor_id && ag.actor_b != actor_id) return false;
        TradeRejectReason blk = TradeRejectReason::None;
        if (!can_trade(ag.actor_a, ag.actor_b, &blk)) {
            if (out_reason != nullptr) *out_reason = blk;
            return false;
        }
        const TradeEfficiencyBreakdown ef = compute_trade_efficiency_detail(ag.actor_a, ag.actor_b);
        ag.efficiency_pct = ef.total_pct;
        ag.route_kind = ef.route_kind;
        if (ag.state == ContractState::Active) {
            if (out_reason != nullptr) *out_reason = TradeRejectReason::None;
            return true;
        }
        if (ag.state == ContractState::SuspendedShortage) {
            TradeRejectReason res_r = TradeRejectReason::None;
            char res_msg[96] = {};
            if (!check_reserve_safety(ag.actor_a, ag.a_gives, true, 1, ag.agreement_id, &res_r, res_msg, sizeof(res_msg)) ||
                !check_reserve_safety(ag.actor_b, ag.b_gives, true, 1, ag.agreement_id, &res_r, res_msg, sizeof(res_msg))) {
                if (out_reason != nullptr) *out_reason = res_r;
                return false;
            }
        }
        ag.frequency_days = 1;
        ag.state = ContractState::Active;
        ag.active = true;
        ag.consecutive_missed = 0;
        copy_cstr(ag.last_note_es, sizeof(ag.last_note_es), "Acuerdo reanudado");
        if (out_reason != nullptr) *out_reason = TradeRejectReason::None;
        diagnostics_.market_checksum = compute_checksum();
        return true;
    }
    return false;
}

// ============================================================================
// Intercambios puntuales atómicos multi-recurso
// ============================================================================

const SpotExchangeOffer* WorldMarket::find_spot_offer(std::uint64_t offer_id) const noexcept {
    for (const SpotExchangeOffer& o : spot_offers_) {
        if (o.offer_id == offer_id) return &o;
    }
    return nullptr;
}

std::size_t WorldMarket::pending_spot_count_for(std::uint16_t actor_id) const noexcept {
    std::size_t c = 0;
    for (const SpotExchangeOffer& o : spot_offers_) {
        if (o.is_pending() && (o.actor_a == actor_id || o.actor_b == actor_id)) ++c;
    }
    return c;
}

bool WorldMarket::propose_spot_exchange(
    std::uint16_t actor_a,
    std::uint16_t actor_b,
    const ResourceBundle& a_gives,
    const ResourceBundle& b_gives,
    std::int32_t expiration_days,
    bool immediate_ai_eval,
    std::uint64_t* out_offer_id,
    TradeRejectReason* out_reason,
    char* out_reason_es,
    std::size_t out_reason_sz) noexcept {
    if (!initialized_ || !is_valid_actor(actor_a) || !is_valid_actor(actor_b) || actor_a == actor_b) {
        set_reason(TradeRejectReason::InvalidTrader, "Socios inválidos", out_reason, out_reason_es, out_reason_sz);
        return false;
    }
    if (!a_gives.is_valid() || !b_gives.is_valid() || (a_gives.is_empty() && b_gives.is_empty())) {
        set_reason(TradeRejectReason::InvalidTerms, "Oferta vacía o inválida", out_reason, out_reason_es, out_reason_sz);
        return false;
    }

    TradeRejectReason blk = TradeRejectReason::None;
    if (!can_trade(actor_a, actor_b, &blk)) {
        if (blk == TradeRejectReason::WarBlockade) ++diagnostics_.trades_blocked_war;
        else if (blk == TradeRejectReason::EmbargoBlocked) ++diagnostics_.trades_blocked_embargo;
        else if (blk == TradeRejectReason::MaritimeBlockade) ++diagnostics_.trades_blocked_blockade;
        set_reason(blk, trade_reject_reason_es(blk), out_reason, out_reason_es, out_reason_sz);
        return false;
    }

    TradeRejectReason res_r = TradeRejectReason::None;
    char res_msg[96] = {};
    if (!check_reserve_safety(actor_a, a_gives, false, 1, 0ULL, &res_r, res_msg, sizeof(res_msg))) {
        if (res_r == TradeRejectReason::CriticalReserveProtected) ++diagnostics_.critical_reserve_blocks;
        set_reason(res_r, res_msg, out_reason, out_reason_es, out_reason_sz);
        return false;
    }

    const simulation::WorldTime now = (sim_ != nullptr) ? sim_->current_time() : 0;
    const std::int32_t safe_exp = clamp_i32(expiration_days, 1, 30);
    SpotExchangeOffer offer{};
    offer.offer_id = next_spot_offer_id_++;
    offer.actor_a = actor_a;
    offer.actor_b = actor_b;
    offer.a_gives = a_gives;
    offer.b_gives = b_gives;
    offer.efficiency_pct = compute_trade_efficiency_pct(actor_a, actor_b);
    offer.state = SpotExchangeState::Proposed;
    offer.created_time = now;
    offer.expires_at = now + static_cast<std::int64_t>(safe_exp) * simulation::kSecondsPerDay;
    copy_cstr(offer.note_es, sizeof(offer.note_es), "Intercambio puntual pendiente");

    ++diagnostics_.spot_offers_proposed;
    spot_offers_.push_back(offer);
    prune_closed_records();
    if (out_offer_id != nullptr) *out_offer_id = offer.offer_id;

    if (immediate_ai_eval) {
        const TradeEvaluation eval = evaluate_proposal(actor_b, actor_a, b_gives, a_gives, false, 1);
        if (eval.acceptable) {
            return accept_spot_exchange(actor_b, offer.offer_id, out_reason, out_reason_es, out_reason_sz);
        }
        (void)reject_spot_exchange(actor_b, offer.offer_id, eval.reason_es);
        set_reason(eval.blocker == TradeRejectReason::None ? TradeRejectReason::PartnerDeclined : eval.blocker,
                   eval.reason_es, out_reason, out_reason_es, out_reason_sz);
        return false;
    }

    char msg[160];
    std::snprintf(msg, sizeof(msg), "%s propone intercambio puntual a %s",
                  actor_name_es(actor_a), actor_name_es(actor_b));
    push_alert(now, ResourceId::Money, actor_b, msg);
    set_reason(TradeRejectReason::None, "Oferta puntual enviada", out_reason, out_reason_es, out_reason_sz);
    diagnostics_.market_checksum = compute_checksum();
    return true;
}

bool WorldMarket::accept_spot_exchange(
    std::uint16_t accepting_actor,
    std::uint64_t offer_id,
    TradeRejectReason* out_reason,
    char* out_reason_es,
    std::size_t out_reason_sz) noexcept {
    if (!initialized_) return false;
    SpotExchangeOffer* offer = nullptr;
    for (SpotExchangeOffer& o : spot_offers_) {
        if (o.offer_id == offer_id) { offer = &o; break; }
    }
    if (offer == nullptr) {
        set_reason(TradeRejectReason::OfferNotFound, "Oferta puntual no encontrada", out_reason, out_reason_es, out_reason_sz);
        return false;
    }
    if (!offer->is_pending()) {
        set_reason(TradeRejectReason::InvalidTerms, "La oferta ya fue resuelta", out_reason, out_reason_es, out_reason_sz);
        return false;
    }
    if (accepting_actor != offer->actor_b) {
        set_reason(TradeRejectReason::NotRecipient, "Solo el destinatario puede confirmar", out_reason, out_reason_es, out_reason_sz);
        return false;
    }

    const simulation::WorldTime now = (sim_ != nullptr) ? sim_->current_time() : 0;
    if (offer->expires_at > 0 && now >= offer->expires_at) {
        offer->state = SpotExchangeState::Expired;
        offer->last_reason = TradeRejectReason::OfferExpired;
        ++diagnostics_.spot_offers_expired;
        set_reason(TradeRejectReason::OfferExpired, "La oferta ha expirado", out_reason, out_reason_es, out_reason_sz);
        return false;
    }

    TradeRejectReason blk = TradeRejectReason::None;
    if (!can_trade(offer->actor_a, offer->actor_b, &blk)) {
        offer->last_reason = blk;
        set_reason(blk, trade_reject_reason_es(blk), out_reason, out_reason_es, out_reason_sz);
        return false;
    }

    const TradeEfficiencyBreakdown ef = compute_trade_efficiency_detail(offer->actor_a, offer->actor_b);
    const ResourceBundle a_send = offer->a_gives.scaled_by_pct(ef.total_pct, false);
    const ResourceBundle b_send = offer->b_gives.scaled_by_pct(ef.total_pct, false);

    // Comprobación ATÓMICA antes de modificar una sola existencia.
    TradeRejectReason res_r = TradeRejectReason::None;
    char res_msg[96] = {};
    if (!check_reserve_safety(offer->actor_a, a_send, false, 1, 0ULL, &res_r, res_msg, sizeof(res_msg)) ||
        !check_reserve_safety(offer->actor_b, b_send, false, 1, 0ULL, &res_r, res_msg, sizeof(res_msg))) {
        offer->last_reason = res_r;
        if (res_r == TradeRejectReason::CriticalReserveProtected) ++diagnostics_.critical_reserve_blocks;
        set_reason(res_r, res_msg, out_reason, out_reason_es, out_reason_sz);
        return false;
    }
    if (!has_stock_for_bundle(offer->actor_a, a_send)) {
        set_reason(TradeRejectReason::InsufficientStock, "Proponente sin reservas suficientes", out_reason, out_reason_es, out_reason_sz);
        return false;
    }
    if (!has_stock_for_bundle(offer->actor_b, b_send)) {
        set_reason(TradeRejectReason::InsufficientStock, "Destinatario sin reservas suficientes", out_reason, out_reason_es, out_reason_sz);
        return false;
    }

    // Ejecución exacta conservando suma total (lo que sale de A entra en B y viceversa).
    const bool deb_a = debit_bundle(offer->actor_a, a_send, now);
    if (!deb_a) {
        set_reason(TradeRejectReason::InsufficientStock, "Fallo al debitar proponente", out_reason, out_reason_es, out_reason_sz);
        return false;
    }
    const bool deb_b = debit_bundle(offer->actor_b, b_send, now);
    if (!deb_b) {
        (void)credit_bundle(offer->actor_a, a_send, now); // Reversión atómica
        set_reason(TradeRejectReason::InsufficientStock, "Fallo al debitar destinatario (revertido)", out_reason, out_reason_es, out_reason_sz);
        return false;
    }
    (void)credit_bundle(offer->actor_b, a_send, now);
    (void)credit_bundle(offer->actor_a, b_send, now);

    offer->efficiency_pct = ef.total_pct;
    offer->state = SpotExchangeState::Executed;
    offer->last_reason = TradeRejectReason::None;
    offer->resolved_time = now;
    copy_cstr(offer->note_es, sizeof(offer->note_es), "Intercambio ejecutado");
    ++diagnostics_.spot_exchanges_executed;

    TradeDeliveryRecord rec{};
    rec.delivery_id = next_delivery_id_++;
    rec.ref_id = offer->offer_id;
    rec.actor_a = offer->actor_a;
    rec.actor_b = offer->actor_b;
    rec.a_delivered = a_send;
    rec.b_delivered = b_send;
    rec.efficiency_pct = ef.total_pct;
    rec.route_kind = ef.route_kind;
    rec.is_spot_exchange = true;
    rec.succeeded = true;
    rec.world_time = now;
    push_delivery(rec);

    set_reason(TradeRejectReason::None, "Intercambio puntual completado", out_reason, out_reason_es, out_reason_sz);
    diagnostics_.market_checksum = compute_checksum();
    return true;
}

bool WorldMarket::reject_spot_exchange(
    std::uint16_t rejecting_actor,
    std::uint64_t offer_id,
    const char* note_es) noexcept {
    if (!initialized_) return false;
    for (SpotExchangeOffer& o : spot_offers_) {
        if (o.offer_id != offer_id || !o.is_pending()) continue;
        if (rejecting_actor != o.actor_a && rejecting_actor != o.actor_b) return false;
        o.state = SpotExchangeState::Rejected;
        o.last_reason = TradeRejectReason::PartnerDeclined;
        o.resolved_time = (sim_ != nullptr) ? sim_->current_time() : 0;
        copy_cstr(o.note_es, sizeof(o.note_es), (note_es && note_es[0]) ? note_es : "Rechazado");
        ++diagnostics_.spot_offers_rejected;
        if (PairTradeStat* st = find_or_create_pair_stat(o.actor_a, o.actor_b)) {
            if (st->rejected < 65000U) ++st->rejected;
        }
        diagnostics_.market_checksum = compute_checksum();
        return true;
    }
    return false;
}

bool WorldMarket::cancel_spot_exchange(std::uint16_t actor_id, std::uint64_t offer_id) noexcept {
    if (!initialized_) return false;
    for (SpotExchangeOffer& o : spot_offers_) {
        if (o.offer_id != offer_id || !o.is_pending()) continue;
        if (actor_id != o.actor_a) return false;
        o.state = SpotExchangeState::Cancelled;
        o.resolved_time = (sim_ != nullptr) ? sim_->current_time() : 0;
        copy_cstr(o.note_es, sizeof(o.note_es), "Cancelado por proponente");
        ++diagnostics_.spot_offers_cancelled;
        diagnostics_.market_checksum = compute_checksum();
        return true;
    }
    return false;
}

// ============================================================================
// Ciclo diario determinista de contratos, restricciones y países Outmap
// ============================================================================

void WorldMarket::refresh_restriction_states(simulation::WorldTime now) noexcept {
    for (TradeAgreement& ag : agreements_) {
        if (!ag.is_open_contract()) continue;
        const TradeEfficiencyBreakdown ef = compute_trade_efficiency_detail(ag.actor_a, ag.actor_b);
        ag.efficiency_pct = ef.total_pct;
        ag.route_kind = ef.route_kind;

        if (is_war_blocked(ag.actor_a, ag.actor_b)) {
            if (ag.state != ContractState::SuspendedWar) {
                ag.state = ContractState::SuspendedWar;
                ag.active = false;
                ag.end_reason = AgreementEndReason::WarDeclared;
                copy_cstr(ag.last_note_es, sizeof(ag.last_note_es), "Suspendido por guerra");
                ++diagnostics_.agreements_suspended;
                ++diagnostics_.agreements_broken_war;
                push_alert(now, ag.primary_resource(), ag.actor_a, "Acuerdo suspendido por guerra");
            }
        } else if (is_embargoed(ag.actor_a, ag.actor_b)) {
            if (ag.state != ContractState::SuspendedEmbargo) {
                ag.state = ContractState::SuspendedEmbargo;
                ag.active = false;
                ag.end_reason = AgreementEndReason::EmbargoImposed;
                copy_cstr(ag.last_note_es, sizeof(ag.last_note_es), "Suspendido por embargo bilateral");
                ++diagnostics_.agreements_suspended;
                ++diagnostics_.agreements_broken_embargo;
                push_alert(now, ag.primary_resource(), ag.actor_a, "Acuerdo suspendido por embargo");
            }
        } else if (ef.restriction == TradeRestrictionKind::MaritimeBlockade && !ef.route_viable) {
            if (ag.state != ContractState::SuspendedBlockade) {
                ag.state = ContractState::SuspendedBlockade;
                ag.active = false;
                ag.end_reason = AgreementEndReason::Blockade;
                copy_cstr(ag.last_note_es, sizeof(ag.last_note_es), "Suspendido por bloqueo marítimo");
                ++diagnostics_.agreements_suspended;
                ++diagnostics_.agreements_broken_blockade;
                push_alert(now, ag.primary_resource(), ag.actor_a, "Acuerdo suspendido por bloqueo marítimo");
            }
        } else if (!ef.route_viable) {
            if (ag.state != ContractState::SuspendedLogistics) {
                ag.state = ContractState::SuspendedLogistics;
                ag.active = false;
                ag.end_reason = AgreementEndReason::LogisticsInterrupted;
                copy_cstr(ag.last_note_es, sizeof(ag.last_note_es), "Suspendido: ruta no viable");
                ++diagnostics_.agreements_suspended;
            }
        } else if (ag.state == ContractState::SuspendedWar ||
                   ag.state == ContractState::SuspendedEmbargo ||
                   ag.state == ContractState::SuspendedBlockade ||
                   ag.state == ContractState::SuspendedLogistics) {
            ag.state = ContractState::Active;
            ag.active = true;
            ag.end_reason = AgreementEndReason::None;
            copy_cstr(ag.last_note_es, sizeof(ag.last_note_es), "Ruta restaurada: acuerdo activo");
        }
    }
}

void WorldMarket::settle_trade_agreements(simulation::WorldTime now) noexcept {
    refresh_restriction_states(now);

    // Orden determinista por (priority DESC, agreement_id ASC).
    std::vector<std::size_t> order;
    order.reserve(agreements_.size());
    for (std::size_t i = 0; i < agreements_.size(); ++i) {
        if (agreements_[i].is_open_contract()) order.push_back(i);
    }
    std::sort(order.begin(), order.end(), [&](std::size_t ia, std::size_t ib) {
        const auto& a = agreements_[ia];
        const auto& b = agreements_[ib];
        if (a.priority != b.priority) return a.priority > b.priority;
        return a.agreement_id < b.agreement_id;
    });

    // Seguimiento del excedente diario ya consumido en este ciclo (impide respaldar contratos con stockpile).
    std::vector<std::array<std::int64_t, kTradableResourceCount>> used_daily_export(kMaxCachedMarketActors);
    auto has_daily_surplus_for = [&](std::uint16_t actor_id, const ResourceBundle& out_b) noexcept -> bool {
        const std::size_t slot = actor_to_cache_slot(actor_id);
        for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
            const std::int64_t req = out_b.amounts[r];
            if (req <= 0) continue;
            const std::int64_t daily_net = actor_daily_net_before_trade(actor_id, static_cast<ResourceId>(r));
            const std::int64_t already = (slot < kMaxCachedMarketActors) ? used_daily_export[slot][r] : 0;
            if (daily_net - already < req) return false;
        }
        return true;
    };
    auto consume_daily_surplus = [&](std::uint16_t actor_id, const ResourceBundle& out_b) noexcept {
        const std::size_t slot = actor_to_cache_slot(actor_id);
        if (slot >= kMaxCachedMarketActors) return;
        for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
            if (out_b.amounts[r] > 0) used_daily_export[slot][r] += out_b.amounts[r];
        }
    };

    for (const std::size_t idx : order) {
        TradeAgreement& ag = agreements_[idx];
        ag.frequency_days = 1; // Ejecución estrictamente diaria (modelo Darkest Hour).
        if (ag.expires_at > 0 && now >= ag.expires_at) {
            ag.state = ContractState::Expired;
            ag.active = false;
            ag.end_reason = AgreementEndReason::Expired;
            copy_cstr(ag.last_note_es, sizeof(ag.last_note_es), "Contrato expirado");
            ++diagnostics_.agreements_expired;
            continue;
        }
        if (ag.state == ContractState::SuspendedWar ||
            ag.state == ContractState::SuspendedEmbargo ||
            ag.state == ContractState::SuspendedBlockade ||
            ag.state == ContractState::SuspendedLogistics) {
            continue;
        }

        if (ag.next_settlement_time > 0 && now < ag.next_settlement_time) {
            ++ag.days_active;
            continue;
        }

        const TradeEfficiencyBreakdown ef = compute_trade_efficiency_detail(ag.actor_a, ag.actor_b);
        ag.efficiency_pct = ef.total_pct;
        ag.route_kind = ef.route_kind;
        if (!ef.route_viable || ef.total_pct <= 0) {
            ag.state = (ef.restriction == TradeRestrictionKind::MaritimeBlockade)
                ? ContractState::SuspendedBlockade
                : ContractState::SuspendedLogistics;
            ag.active = false;
            ++diagnostics_.agreements_suspended;
            continue;
        }

        // Exportador entrega el 100% pactado del flujo diario; importador recibe escalado por eficiencia.
        const ResourceBundle a_out = ag.a_gives;
        const ResourceBundle b_out = ag.b_gives;
        const ResourceBundle a_in  = a_out.scaled_by_pct(ef.total_pct, false);
        const ResourceBundle b_in  = b_out.scaled_by_pct(ef.total_pct, false);

        const bool flow_ok_a = has_daily_surplus_for(ag.actor_a, a_out);
        const bool flow_ok_b = has_daily_surplus_for(ag.actor_b, b_out);
        const bool stock_ok_a = has_stock_for_bundle(ag.actor_a, a_out);
        const bool stock_ok_b = has_stock_for_bundle(ag.actor_b, b_out);
        if (!flow_ok_a || !flow_ok_b || !stock_ok_a || !stock_ok_b) {
            ++ag.cycles_missed;
            ++ag.consecutive_missed;
            ag.state = ContractState::SuspendedShortage;
            ag.active = false;
            const bool is_flow_fail = (!flow_ok_a || !flow_ok_b);
            if (!flow_ok_a) copy_cstr(ag.last_note_es, sizeof(ag.last_note_es), "Suspendido: A sin excedente diario");
            else if (!flow_ok_b) copy_cstr(ag.last_note_es, sizeof(ag.last_note_es), "Suspendido: B sin excedente diario");
            else if (!stock_ok_a) copy_cstr(ag.last_note_es, sizeof(ag.last_note_es), "Suspendido: A sin flujo/caja del día");
            else copy_cstr(ag.last_note_es, sizeof(ag.last_note_es), "Suspendido: B sin flujo/caja del día");

            TradeDeliveryRecord fail{};
            fail.delivery_id = next_delivery_id_++;
            fail.ref_id = ag.agreement_id;
            fail.actor_a = ag.actor_a;
            fail.actor_b = ag.actor_b;
            fail.efficiency_pct = ef.total_pct;
            fail.route_kind = ef.route_kind;
            fail.is_spot_exchange = false;
            fail.succeeded = false;
            fail.fail_reason = is_flow_fail ? TradeRejectReason::InsufficientDailySurplus : TradeRejectReason::InsufficientStock;
            fail.world_time = now;
            push_delivery(fail);

            if (PairTradeStat* pst = find_or_create_pair_stat(ag.actor_a, ag.actor_b)) {
                if (pst->missed < 65000U) ++pst->missed;
            }
            if (ag.consecutive_missed >= config_.max_missed_agreement_days) {
                ag.state = ContractState::Cancelled;
                ag.active = false;
                ag.end_reason = AgreementEndReason::MissedPayments;
                ++diagnostics_.agreements_cancelled;
                ++diagnostics_.agreements_broken_missed;
            }
            ag.next_settlement_time = now + config_.cycle_interval_seconds;
            continue;
        }

        // Ejecución estricta conservadora: nunca llega más de lo que salió; las mermas de ruta se pierden en tránsito.
        if (!debit_bundle(ag.actor_a, a_out, now)) continue;
        if (!debit_bundle(ag.actor_b, b_out, now)) {
            (void)credit_bundle(ag.actor_a, a_out, now);
            continue;
        }
        (void)credit_bundle(ag.actor_b, a_in, now);
        (void)credit_bundle(ag.actor_a, b_in, now);
        consume_daily_surplus(ag.actor_a, a_out);
        consume_daily_surplus(ag.actor_b, b_out);

        ag.state = ContractState::Active;
        ag.active = true;
        ag.consecutive_missed = 0;
        ++ag.days_active;
        ++ag.cycles_settled;
        ag.last_settled_time = now;
        ag.next_settlement_time = now + config_.cycle_interval_seconds;
        ag.last_a_delivered = a_in;
        ag.last_b_delivered = b_in;
        for (std::size_t r = 0; r < kResourceCount; ++r) {
            ag.total_a_delivered.amounts[r] += a_in.amounts[r];
            ag.total_b_delivered.amounts[r] += b_in.amounts[r];
        }
        std::snprintf(ag.last_note_es, sizeof(ag.last_note_es), "Entrega diaria (ef. %d%%)", ef.total_pct);
        ++diagnostics_.agreement_daily_settlements;
        if (PairTradeStat* pst = find_or_create_pair_stat(ag.actor_a, ag.actor_b)) {
            if (pst->fulfilled < 65000U) ++pst->fulfilled;
        }
        if (DarkestHourTradePolicy* pa = mutable_policy_for_actor(ag.actor_a)) {
            ++pa->daily_settlements;
            pa->net_cash_flow += (b_in.money() - a_out.money());
        }
        if (DarkestHourTradePolicy* pb = mutable_policy_for_actor(ag.actor_b)) {
            ++pb->daily_settlements;
            pb->net_cash_flow += (a_in.money() - b_out.money());
        }

        TradeDeliveryRecord rec{};
        rec.delivery_id = next_delivery_id_++;
        rec.ref_id = ag.agreement_id;
        rec.actor_a = ag.actor_a;
        rec.actor_b = ag.actor_b;
        rec.a_delivered = a_in;
        rec.b_delivered = b_in;
        rec.efficiency_pct = ef.total_pct;
        rec.route_kind = ef.route_kind;
        rec.is_spot_exchange = false;
        rec.succeeded = true;
        rec.world_time = now;
        push_delivery(rec);
    }
}

void WorldMarket::step_outmap_economy(simulation::WorldTime /*now*/) noexcept {
    // Economía real finita de países Outmap (producción/consumo base y detección de crisis fiscal).
    for (OutmapNation& om : outmap_nations_) {
        if (!om.active) continue;
        om.money = clamp_i64(om.money + om.base_daily_income, 0, 1000000000000LL);
        for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
            const std::int64_t cap = std::max<std::int64_t>(200, om.max_reserve[r] * 2LL);
            om.stock[r] = clamp_i64(om.stock[r] + om.daily_prod[r] - om.daily_cons[r], 0, cap);
        }
        om.fiscal_crisis = (om.money < 300 || om.base_daily_income < 0);
    }
}

void WorldMarket::expire_pending_offers(simulation::WorldTime now) noexcept {
    for (TradeAgreement& ag : agreements_) {
        if (ag.is_pending_proposal() && ag.offer_expires_at > 0 && now >= ag.offer_expires_at) {
            ag.state = ContractState::Expired;
            ag.active = false;
            ag.end_reason = AgreementEndReason::Expired;
            copy_cstr(ag.last_note_es, sizeof(ag.last_note_es), "Propuesta expirada");
            ++diagnostics_.agreements_expired;
        }
    }
    for (SpotExchangeOffer& o : spot_offers_) {
        if (o.is_pending() && o.expires_at > 0 && now >= o.expires_at) {
            o.state = SpotExchangeState::Expired;
            o.last_reason = TradeRejectReason::OfferExpired;
            o.resolved_time = now;
            copy_cstr(o.note_es, sizeof(o.note_es), "Oferta expirada");
            ++diagnostics_.spot_offers_expired;
        }
    }
}

void WorldMarket::prune_closed_records() noexcept {
    if (agreements_.size() > kMaxTradeAgreements) {
        std::size_t excess = agreements_.size() - kMaxTradeAgreements;
        auto it = agreements_.begin();
        while (it != agreements_.end() && excess > 0U) {
            if (!it->is_open_contract() && !it->is_pending_proposal()) {
                it = agreements_.erase(it);
                --excess;
            } else {
                ++it;
            }
        }
    }
    if (spot_offers_.size() > kMaxSpotExchanges) {
        std::size_t excess = spot_offers_.size() - kMaxSpotExchanges;
        auto it = spot_offers_.begin();
        while (it != spot_offers_.end() && excess > 0U) {
            if (!it->is_pending()) {
                it = spot_offers_.erase(it);
                --excess;
            } else {
                ++it;
            }
        }
    }
}

void WorldMarket::push_delivery(const TradeDeliveryRecord& rec) noexcept {
    delivery_log_[delivery_head_] = rec;
    delivery_head_ = (delivery_head_ + 1U) % kMarketTradeHistoryCapacity;
    if (delivery_count_ < kMarketTradeHistoryCapacity) ++delivery_count_;
}

const TradeDeliveryRecord* WorldMarket::recent_delivery(std::size_t reverse_index) const noexcept {
    if (reverse_index >= delivery_count_) return nullptr;
    const std::size_t idx =
        (delivery_head_ + kMarketTradeHistoryCapacity - 1U - reverse_index) %
        kMarketTradeHistoryCapacity;
    return &delivery_log_[idx];
}

void WorldMarket::record_trade_decision(
    simulation::WorldTime now,
    std::uint16_t actor_id,
    std::uint16_t partner_id,
    ResourceId resource,
    TradeDecisionKind kind,
    std::uint64_t ref_agreement_id,
    std::int32_t score,
    const char* decision_es,
    const char* reason_es,
    const char* expected_es,
    const char* real_es) noexcept {
    TradeDecisionRecord& rec = decision_log_[decision_head_];
    rec.world_time = now;
    rec.actor_id = actor_id;
    rec.partner_id = partner_id;
    rec.resource = resource;
    rec.kind = kind;
    rec.ref_agreement_id = ref_agreement_id;
    rec.score = score;
    copy_cstr(rec.decision_es, sizeof(rec.decision_es), decision_es);
    copy_cstr(rec.reason_es, sizeof(rec.reason_es), reason_es);
    copy_cstr(rec.expected_result_es, sizeof(rec.expected_result_es), expected_es);
    copy_cstr(rec.real_result_es, sizeof(rec.real_result_es), real_es);
    decision_head_ = (decision_head_ + 1U) % kMarketDecisionLogCapacity;
    if (decision_count_ < kMarketDecisionLogCapacity) ++decision_count_;
    ++diagnostics_.trade_decision_logs_written;
}

const TradeDecisionRecord* WorldMarket::recent_decision(std::size_t reverse_index) const noexcept {
    if (reverse_index >= decision_count_) return nullptr;
    const std::size_t idx =
        (decision_head_ + kMarketDecisionLogCapacity - 1U - reverse_index) %
        kMarketDecisionLogCapacity;
    return &decision_log_[idx];
}

void WorldMarket::push_alert(
    simulation::WorldTime now,
    ResourceId r,
    std::uint16_t actor_id,
    const char* msg_es) noexcept {
    MarketAlert& a = alerts_[alert_head_];
    a.world_time = now;
    a.resource = r;
    a.actor_id = actor_id;
    copy_cstr(a.message_es, sizeof(a.message_es), msg_es);
    alert_head_ = (alert_head_ + 1U) % kMarketAlertCapacity;
    if (alert_count_ < kMarketAlertCapacity) ++alert_count_;
}

const MarketAlert* WorldMarket::recent_alert(std::size_t reverse_index) const noexcept {
    if (reverse_index >= alert_count_) return nullptr;
    const std::size_t idx =
        (alert_head_ + kMarketAlertCapacity - 1U - reverse_index) %
        kMarketAlertCapacity;
    return &alerts_[idx];
}

// ============================================================================
// Evaluación de reservas, política comercial dinámica, socios y automatización DH
// ============================================================================

bool WorldMarket::assess_actor_resources(
    std::uint16_t actor_id,
    bool at_war,
    std::array<ResourceTradeAssessment, kTradableResourceCount>& out_assessments) const noexcept {
    if (!initialized_ || !is_valid_actor(actor_id)) return false;
    const DarkestHourTradePolicy* pol = trade_policy_for_actor(actor_id);
    const std::int32_t war_mult_pct = (at_war && pol != nullptr) ? pol->wartime_stockpile_mult_pct : 100;
    const NationalEconomy* ne = (actor_id < onmap_nation_count_ && econ_ != nullptr)
        ? econ_->nation_economy(static_cast<std::uint8_t>(actor_id))
        : nullptr;
    const OutmapNation* om = outmap_nation_by_actor(actor_id);

    for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
        const auto rid = static_cast<ResourceId>(r);
        ResourceTradeAssessment a{};
        a.stock = actor_stock(actor_id, rid);
        a.critical = actor_critical_reserve(actor_id, rid);
        const std::int64_t base_desired = std::max<std::int64_t>(a.critical + 10LL, actor_desired_reserve(actor_id, rid));
        a.desired = (base_desired * static_cast<std::int64_t>(war_mult_pct) + 50LL) / 100LL;
        a.maximum = std::max<std::int64_t>(a.desired + 40LL, actor_max_reserve(actor_id, rid));
        if (ne != nullptr) {
            a.daily_prod = ne->resources[r].production;
            a.daily_cons = ne->resources[r].consumption;
        } else if (om != nullptr) {
            a.daily_prod = om->daily_prod[r];
            a.daily_cons = om->daily_cons[r];
        }
        a.committed_in = committed_daily_import(actor_id, rid);
        a.committed_out = committed_daily_export(actor_id, rid, false);

        const std::int64_t daily_net_before = a.daily_prod - a.daily_cons;
        const std::int64_t net_daily = (a.daily_prod + a.committed_in) - (a.daily_cons + a.committed_out);
        a.expected_7d_balance = a.stock + 7LL * net_daily;
        a.critical_shortage = (a.stock <= a.critical) || (a.expected_7d_balance <= a.critical && net_daily < 0);
        a.foreseeable_deficit = (net_daily < 0) || (a.stock < a.desired) || (a.expected_7d_balance < a.desired);

        // Necesidad diaria de importación: déficit neto diario o reposición de reservas deseadas (independientes).
        const std::int64_t daily_deficit = std::max<std::int64_t>(0LL, -net_daily);
        const std::int64_t reserve_gap_daily = (std::max<std::int64_t>(0LL, a.desired - a.stock) + 6LL) / 7LL;
        a.import_need = std::max<std::int64_t>(daily_deficit, reserve_gap_daily);
        if (a.critical_shortage && a.import_need < 2LL) {
            a.import_need = 2LL;
        }

        // Excedente exportable (modelo Darkest Hour): EXCLUSIVAMENTE flujo diario disponible tras compromisos.
        // Una reserva acumulada de 50.000 sin excedente diario produce export_surplus = 0.
        a.export_surplus = std::max<std::int64_t>(0LL, daily_net_before - a.committed_out);

        const bool is_strategic = (rid == ResourceId::Coal || rid == ResourceId::Oil ||
                                   rid == ResourceId::Iron || rid == ResourceId::Grain);
        if (a.critical_shortage) {
            a.recommended_intent = (at_war && is_strategic)
                ? ResourceTradeIntent::PrioritizeStrategic
                : ResourceTradeIntent::Import;
        } else if (net_daily < 0 || (a.foreseeable_deficit && a.stock < a.desired && a.import_need > 0)) {
            a.recommended_intent = (at_war && is_strategic && a.stock < a.desired)
                ? ResourceTradeIntent::Stockpile
                : ResourceTradeIntent::Import;
        } else if (at_war && is_strategic && a.stock < a.desired) {
            a.recommended_intent = ResourceTradeIntent::Stockpile;
        } else if (a.export_surplus > 0) {
            a.recommended_intent = ResourceTradeIntent::Export;
        } else {
            a.recommended_intent = ResourceTradeIntent::Neutral;
        }

        out_assessments[r] = a;
    }
    return true;
}

bool WorldMarket::update_dynamic_policy_for_actor(
    std::uint16_t actor_id,
    simulation::WorldTime now,
    bool at_war,
    bool in_fiscal_crisis,
    bool log_changes) noexcept {
    DarkestHourTradePolicy* pol = mutable_policy_for_actor(actor_id);
    if (pol == nullptr) return false;

    std::array<ResourceTradeAssessment, kTradableResourceCount> assess{};
    if (!assess_actor_resources(actor_id, at_war, assess)) return false;

    pol->max_cash_spend_pct = in_fiscal_crisis ? 12 : (at_war ? 24 : config_.default_max_cash_spend_pct);
    pol->desired_stock_days = at_war ? 18 : 14;

    bool any_changed = false;
    for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
        ResourceTradeRule& rl = pol->rules[r];
        const ResourceTradeAssessment& as = assess[r];
        if (!rl.auto_policy) {
            pol->enforce_rule_invariants(r);
            continue;
        }

        const ResourceTradeIntent prev_intent = rl.intent;
        const ResourceTradeIntent next_intent = as.recommended_intent;

        switch (next_intent) {
            case ResourceTradeIntent::PrioritizeStrategic:
                rl.allow_import = true;
                rl.allow_export = false;
                rl.stockpile = true;
                break;
            case ResourceTradeIntent::Stockpile:
                rl.allow_import = true;
                rl.allow_export = false;
                rl.stockpile = true;
                break;
            case ResourceTradeIntent::Import:
                rl.allow_import = true;
                rl.allow_export = false;
                rl.stockpile = false;
                break;
            case ResourceTradeIntent::Export:
                rl.allow_import = (as.stock < as.desired);
                rl.allow_export = true;
                rl.stockpile = false;
                break;
            case ResourceTradeIntent::Neutral:
            default:
                rl.allow_import = (as.stock < as.maximum);
                rl.allow_export = (as.stock > as.desired && !as.critical_shortage);
                rl.stockpile = false;
                break;
        }
        rl.intent = next_intent;
        rl.stockpile_cap = std::max<std::int64_t>(200LL, as.maximum);
        pol->enforce_rule_invariants(r);

        if (rl.intent != prev_intent) {
            any_changed = true;
            if (log_changes) {
                char dec[48], rsn[112], exp[96];
                std::snprintf(dec, sizeof(dec), "%.20s -> %.20s",
                              resource_name_es(static_cast<ResourceId>(r)),
                              resource_trade_intent_short_es(rl.intent));
                std::snprintf(rsn, sizeof(rsn), "Stock %lld, 7d=%lld, crit=%lld, des=%lld",
                              static_cast<long long>(as.stock),
                              static_cast<long long>(as.expected_7d_balance),
                              static_cast<long long>(as.critical),
                              static_cast<long long>(as.desired));
                std::snprintf(exp, sizeof(exp), "Política: %s", resource_trade_intent_es(rl.intent));
                record_trade_decision(
                    now, actor_id, kInvalidTraderActorId, static_cast<ResourceId>(r),
                    TradeDecisionKind::PolicyChanged, 0ULL, 0, dec, rsn, exp, "Aplicada");
            }
        }
    }
    return any_changed;
}

TradePartnerCandidate WorldMarket::score_partner_for_trade(
    std::uint16_t evaluating_actor,
    std::uint16_t candidate_partner,
    ResourceId focus_resource,
    bool seeking_import,
    std::int64_t desired_qty,
    simulation::WorldTime now) const noexcept {
    TradePartnerCandidate out{};
    out.partner_id = candidate_partner;
    if (!initialized_ || !is_valid_actor(evaluating_actor) || !is_valid_actor(candidate_partner) ||
        evaluating_actor == candidate_partner || !is_tradable_resource(focus_resource)) {
        copy_cstr(out.reason_es, sizeof(out.reason_es), "Actor o recurso inválido");
        return out;
    }

    TradeRejectReason blk = TradeRejectReason::None;
    if (!can_trade(evaluating_actor, candidate_partner, &blk)) {
        copy_cstr(out.reason_es, sizeof(out.reason_es), trade_reject_reason_es(blk));
        return out;
    }

    if (is_pair_on_cooldown(evaluating_actor, candidate_partner, focus_resource, now)) {
        copy_cstr(out.reason_es, sizeof(out.reason_es), "En espera tras rechazo/renegociación");
        return out;
    }

    const TradeEfficiencyBreakdown ef = compute_trade_efficiency_detail(evaluating_actor, candidate_partner);
    out.efficiency_pct = ef.total_pct;
    const DarkestHourTradePolicy* own_pol = trade_policy_for_actor(evaluating_actor);
    const std::int32_t min_eff = (own_pol != nullptr) ? own_pol->min_efficiency_pct : config_.min_new_trade_efficiency_pct;
    const bool colonial_pair = is_vassal_of(evaluating_actor, candidate_partner) ||
                               is_vassal_of(candidate_partner, evaluating_actor);
    if (!ef.route_viable || (!colonial_pair && ef.total_pct < min_eff)) {
        copy_cstr(out.reason_es, sizeof(out.reason_es), "Eficiencia comercial insuficiente");
        return out;
    }

    const DarkestHourTradePolicy* cand_pol = trade_policy_for_actor(candidate_partner);
    const std::size_t ridx = res_to_idx(focus_resource);
    const TradePartnerWeights& W = config_.partner_weights;
    std::int32_t score = 0;

    // 1. Disponibilidad real del proveedor o necesidad real del comprador.
    if (seeking_import) {
        if (cand_pol != nullptr && (!cand_pol->rules[ridx].allow_export || cand_pol->rules[ridx].stockpile)) {
            copy_cstr(out.reason_es, sizeof(out.reason_es), "Socio protege existencias del recurso");
            return out;
        }
        const std::int64_t surplus = available_exportable_surplus(candidate_partner, focus_resource);
        if (surplus < std::max<std::int64_t>(2LL, desired_qty)) {
            copy_cstr(out.reason_es, sizeof(out.reason_es), "Proveedor sin excedente suficiente");
            return out;
        }
        const std::int64_t cand_net = actor_daily_net_before_trade(candidate_partner, focus_resource) +
                                      committed_daily_import(candidate_partner, focus_resource) -
                                      committed_daily_export(candidate_partner, focus_resource, false);
        const std::int32_t avail_pts = clamp_i32(
            static_cast<std::int32_t>((surplus * static_cast<std::int64_t>(W.availability_weight)) /
                                      std::max<std::int64_t>(desired_qty * 2LL, 10LL)),
            4, W.availability_weight);
        const std::int32_t depth_bonus = (surplus >= 40 ? 10 : (surplus >= 15 ? 5 : 0));
        score += avail_pts + depth_bonus + ((cand_net > 0) ? 8 : 0);
    } else {
        if (cand_pol != nullptr && !cand_pol->rules[ridx].allow_import) {
            copy_cstr(out.reason_es, sizeof(out.reason_es), "Comprador bloquea importación");
            return out;
        }
        const std::int64_t cand_stock = actor_stock(candidate_partner, focus_resource);
        const std::int64_t cand_desired = actor_desired_reserve(candidate_partner, focus_resource);
        const std::int64_t cand_net = actor_daily_net_before_trade(candidate_partner, focus_resource);
        const std::int64_t cand_money = actor_money(candidate_partner);
        const bool cand_needs = (cand_stock < cand_desired) || (cand_net < 0) ||
                                (cand_stock < actor_max_reserve(candidate_partner, focus_resource) && cand_money >= 250);
        if (!cand_needs) {
            copy_cstr(out.reason_es, sizeof(out.reason_es), "Comprador ya abastecido");
            return out;
        }
        std::int32_t need_pts = (cand_stock < cand_desired) ? W.need_weight : (W.need_weight / 2);
        if (cand_net < 0) need_pts += 6;
        score += need_pts;
        if (cand_money >= 300) score += W.terms_value_weight / 2;
    }

    // 2. Complementariedad de trueque bilateral (si podemos intercambiar bienes que el otro necesita).
    std::int32_t barter_match = 0;
    for (std::size_t k = 0; k < kTradableResourceCount; ++k) {
        if (k == ridx) continue;
        const auto rk = static_cast<ResourceId>(k);
        if (seeking_import) {
            if (available_daily_export_surplus(evaluating_actor, rk) >= 2 &&
                actor_stock(candidate_partner, rk) < actor_desired_reserve(candidate_partner, rk)) {
                barter_match = W.terms_value_weight;
                break;
            }
        } else {
            if (available_daily_export_surplus(candidate_partner, rk) >= 2 &&
                actor_stock(evaluating_actor, rk) < actor_desired_reserve(evaluating_actor, rk)) {
                barter_match = W.terms_value_weight;
                break;
            }
        }
    }
    score += barter_match;

    // 3. Eficiencia de ruta comercial.
    score += (ef.total_pct * W.efficiency_weight) / 100;

    // 4. Diplomacia, confianza y vínculos coloniales.
    std::int32_t dip_score = 0;
    if (evaluating_actor < onmap_nation_count_ && candidate_partner < onmap_nation_count_ && diplo_ != nullptr) {
        const auto na = static_cast<std::uint8_t>(evaluating_actor);
        const auto nb = static_cast<std::uint8_t>(candidate_partner);
        const auto& rel = diplo_->relation(na, nb);
        dip_score = clamp_i32((rel.opinion * W.diplomatic_opinion_weight) / 100,
                              -W.diplomatic_opinion_weight, W.diplomatic_opinion_weight);
        score += dip_score;
        score += ((rel.trust - 50) * W.trust_weight) / 50;
        if (diplo_->are_allied(na, nb)) score += W.colonial_treaty_bonus;
        else if (diplo_->has_non_aggression(na, nb)) score += (W.colonial_treaty_bonus / 2);
    } else if (const OutmapNation* om = outmap_nation_by_actor(
                   is_outmap_actor(evaluating_actor) ? evaluating_actor : candidate_partner)) {
        const std::uint16_t other = is_outmap_actor(evaluating_actor) ? candidate_partner : evaluating_actor;
        if (other < onmap_nation_count_) {
            dip_score = clamp_i32((om->relation_score[other] * W.diplomatic_opinion_weight) / 100,
                                  -W.diplomatic_opinion_weight, W.diplomatic_opinion_weight);
            score += dip_score;
        }
        if (colonial_pair) score += W.colonial_treaty_bonus;
    }
    out.diplomatic_score = dip_score;

    // 5. Fiabilidad histórica de entregas y riesgo de guerra / bloqueo.
    out.reliability_pct = pair_reliability_pct(evaluating_actor, candidate_partner);
    score += ((out.reliability_pct - 50) * W.reliability_weight) / 50;

    if (actor_at_war(candidate_partner)) score -= (W.war_risk_penalty / 2);
    if (ef.blockade_penalty > 0) score -= (W.blockade_penalty / 2);
    if (ef.restriction == TradeRestrictionKind::TradeRestriction) score -= (W.war_risk_penalty / 2);

    out.total_score = score;
    out.eligible = (score >= W.min_partner_score);
    std::snprintf(out.reason_es, sizeof(out.reason_es),
                  "%s | ef %d%% | fiab %d%% | pts %d",
                  barter_match > 0 ? "Trueque compatible" : (seeking_import ? "Proveedor con excedente" : "Comprador activo"),
                  ef.total_pct, out.reliability_pct, score);
    return out;
}

void WorldMarket::evaluate_pending_offers_for_actor(
    std::uint16_t actor_id,
    simulation::WorldTime now,
    AutoTradeCycleSummary& sum) noexcept {
    // 1) Evaluar propuestas de acuerdos permanentes dirigidas a `actor_id`.
    std::vector<std::uint64_t> pending_ag_ids;
    for (const TradeAgreement& ag : agreements_) {
        if (ag.is_pending_proposal() && ag.actor_b == actor_id) {
            pending_ag_ids.push_back(ag.agreement_id);
        }
    }
    for (const std::uint64_t ag_id : pending_ag_ids) {
        const TradeAgreement* ag = find_agreement(ag_id);
        if (ag == nullptr || !ag->is_pending_proposal()) continue;
        const std::uint16_t partner = ag->actor_a;
        const ResourceId prim = ag->primary_resource();

        // Evitar duplicar contrato equivalente con el mismo socio si ya estamos al límite de pareja.
        std::size_t pair_active = 0U;
        for (const TradeAgreement& ex : agreements_) {
            if (ex.agreement_id != ag_id && ex.is_open_contract() && !ex.is_allied_aid &&
                ((ex.actor_a == actor_id && ex.actor_b == partner) ||
                 (ex.actor_b == actor_id && ex.actor_a == partner))) {
                ++pair_active;
            }
        }

        const bool is_om_self = is_outmap_actor(actor_id);
        const std::size_t own_ai_cap = is_om_self
            ? std::min<std::size_t>(4U, std::max<std::size_t>(2U, config_.max_agreements_per_actor / 2U))
            : (config_.max_agreements_per_actor > 2U ? config_.max_agreements_per_actor - 2U : config_.max_agreements_per_actor);
        const bool ai_cap_hit = ag->auto_created && !ag->is_allied_aid &&
                                (active_agreement_count_for(actor_id) >= own_ai_cap);

        const TradeEvaluation ev = evaluate_proposal(
            actor_id, partner, ag->b_gives, ag->a_gives, true, ag->frequency_days, ag->is_allied_aid);
        if (!ai_cap_hit && ev.acceptable &&
            (pair_active < 2U || ag->supersedes_agreement_id != 0ULL || ag->is_allied_aid)) {
            TradeRejectReason rr = TradeRejectReason::None;
            char msg[96] = {};
            if (accept_trade_agreement(actor_id, ag_id, &rr, msg, sizeof(msg))) {
                ++sum.offers_accepted;
                ++diagnostics_.auto_agreements_accepted;
                if (ag->b_gives.total_physical() > 0) ++sum.sales_negotiated;
                if (ag->a_gives.total_physical() > 0) ++sum.purchases_negotiated;
                char dec[48], rsn[112];
                std::snprintf(dec, sizeof(dec), "Acepta #%llu (%.16s)",
                              static_cast<unsigned long long>(ag_id), resource_name_es(prim));
                std::snprintf(rsn, sizeof(rsn), "%.48s | ef=%d%% | val+%lld/-%lld",
                              ev.reason_es, ev.efficiency_pct,
                              static_cast<long long>(ev.received_value),
                              static_cast<long long>(ev.given_value));
                record_trade_decision(now, actor_id, partner, prim,
                                      TradeDecisionKind::OfferAccepted, ag_id, ev.score,
                                      dec, rsn, "Cubrir balance nacional", "Acuerdo activo");
            }
        } else {
            const char* rej_why = (pair_active >= 2U) ? "Límite de acuerdos simultáneos con socio" : ev.reason_es;
            if (reject_trade_agreement(actor_id, ag_id, rej_why)) {
                ++sum.offers_rejected;
                ++diagnostics_.auto_agreements_rejected;
                char dec[48];
                std::snprintf(dec, sizeof(dec), "Rechaza #%llu", static_cast<unsigned long long>(ag_id));
                record_trade_decision(now, actor_id, partner, prim,
                                      TradeDecisionKind::OfferRejected, ag_id, ev.score,
                                      dec, rej_why, "Proteger reservas/presupuesto", "Rechazada");
            }
        }
    }

    // 2) Evaluar intercambios puntuales pendientes dirigidos a `actor_id`.
    std::vector<std::uint64_t> pending_spot_ids;
    for (const SpotExchangeOffer& o : spot_offers_) {
        if (o.is_pending() && o.actor_b == actor_id) pending_spot_ids.push_back(o.offer_id);
    }
    for (const std::uint64_t oid : pending_spot_ids) {
        const SpotExchangeOffer* o = find_spot_offer(oid);
        if (o == nullptr || !o->is_pending()) continue;
        const std::uint16_t partner = o->actor_a;
        ResourceId prim = ResourceId::Money;
        for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
            if (o->a_gives.amounts[r] > 0 || o->b_gives.amounts[r] > 0) {
                prim = static_cast<ResourceId>(r);
                break;
            }
        }
        const TradeEvaluation ev = evaluate_proposal(actor_id, partner, o->b_gives, o->a_gives, false, 1, false);
        if (ev.acceptable) {
            TradeRejectReason rr = TradeRejectReason::None;
            char msg[96] = {};
            if (accept_spot_exchange(actor_id, oid, &rr, msg, sizeof(msg))) {
                ++sum.offers_accepted;
                char dec[48];
                std::snprintf(dec, sizeof(dec), "Ejecuta puntual #%llu", static_cast<unsigned long long>(oid));
                record_trade_decision(now, actor_id, partner, prim,
                                      TradeDecisionKind::SpotExecuted, oid, ev.score,
                                      dec, ev.reason_es, "Alivio inmediato de stock", "Completado");
            }
        } else if (reject_spot_exchange(actor_id, oid, ev.reason_es)) {
            ++sum.offers_rejected;
            record_trade_decision(now, actor_id, partner, prim,
                                  TradeDecisionKind::OfferRejected, oid, ev.score,
                                  "Rechaza puntual", ev.reason_es, "Evitar pérdida", "Rechazado");
        }
    }
}

void WorldMarket::review_open_agreements_for_actor(
    std::uint16_t actor_id,
    simulation::WorldTime now,
    const std::array<ResourceTradeAssessment, kTradableResourceCount>& assess,
    AutoTradeCycleSummary& sum) noexcept {
    DarkestHourTradePolicy* pol = mutable_policy_for_actor(actor_id);
    if (pol == nullptr) return;
    const bool fiscal_crisis = actor_in_fiscal_crisis(actor_id);
    const std::int64_t cash_stock = actor_money(actor_id);
    const std::int64_t cash_net = actor_daily_net_before_trade(actor_id, ResourceId::Money) +
                                  net_daily_trade_money(actor_id);

    std::vector<std::uint64_t> open_ids;
    for (const TradeAgreement& ag : agreements_) {
        if (ag.is_open_contract() && (ag.actor_a == actor_id || ag.actor_b == actor_id)) {
            open_ids.push_back(ag.agreement_id);
        }
    }

    const std::int64_t cd_sec = static_cast<std::int64_t>(config_.partner_weights.renegotiate_cooldown_days) *
                                std::max<std::int64_t>(1LL, config_.cycle_interval_seconds);

    for (const std::uint64_t ag_id : open_ids) {
        const TradeAgreement* ag = find_agreement(ag_id);
        if (ag == nullptr || !ag->is_open_contract()) continue;
        const bool is_a = (ag->actor_a == actor_id);
        const std::uint16_t partner = is_a ? ag->actor_b : ag->actor_a;
        const ResourceBundle& we_give = is_a ? ag->a_gives : ag->b_gives;
        const ResourceBundle& we_recv = is_a ? ag->b_gives : ag->a_gives;
        const ResourceId prim = ag->primary_resource();

        AgreementEndReason cancel_reason = AgreementEndReason::None;
        const char* why = nullptr;
        TradeDecisionKind kind = TradeDecisionKind::ContractCancelled;

        if (ag->consecutive_missed >= 2U) {
            cancel_reason = AgreementEndReason::MissedPayments;
            why = "Incumplimientos consecutivos de entrega";
        } else if (pol->auto_cancel_inefficient && !ag->is_allied_aid &&
                   ag->efficiency_pct > 0 && ag->efficiency_pct < pol->cancel_efficiency_pct) {
            cancel_reason = AgreementEndReason::LowEfficiency;
            why = "Eficiencia comercial caída bajo umbral";
        } else if (ag->state == ContractState::SuspendedWar || ag->state == ContractState::SuspendedEmbargo) {
            if (ag->days_active >= 2U) {
                cancel_reason = (ag->state == ContractState::SuspendedWar)
                    ? AgreementEndReason::WarDeclared
                    : AgreementEndReason::EmbargoImposed;
                why = "Contrato bloqueado por conflicto/embargo";
            }
        }

        // Comprobar si estamos exportando por debajo de reserva crítica.
        if (cancel_reason == AgreementEndReason::None && !ag->is_allied_aid) {
            for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
                if (we_give.amounts[r] > 0 && assess[r].stock <= assess[r].critical) {
                    cancel_reason = AgreementEndReason::AutoUnneeded;
                    why = "Reserva crítica alcanzada: detener exportación";
                    break;
                }
            }
        }

        // Comprobar ajuste fiscal si pagamos dinero sin necesidad crítica.
        if (cancel_reason == AgreementEndReason::None && !ag->is_allied_aid && we_give.money() > 0 &&
            (ag->days_active >= 2U || fiscal_crisis)) {
            bool recv_is_critical = false;
            for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
                if (we_recv.amounts[r] > 0 && (assess[r].critical_shortage || assess[r].stock < assess[r].desired)) {
                    recv_is_critical = true;
                    break;
                }
            }
            if ((fiscal_crisis || (cash_stock < 180 && cash_net < 0)) && !recv_is_critical) {
                cancel_reason = AgreementEndReason::BudgetTrim;
                kind = TradeDecisionKind::BudgetTrim;
                why = "Recorte presupuestario ante tensión de caja";
            }
        }

        // Comprobar si importamos un recurso que ya alcanzó reserva máxima con superávit propio.
        if (cancel_reason == AgreementEndReason::None && !ag->is_allied_aid &&
            ag->days_active >= 4U && we_recv.total_physical() > 0) {
            bool all_excess = true;
            for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
                if (we_recv.amounts[r] <= 0) continue;
                if (assess[r].stock < (assess[r].maximum * 90LL) / 100LL ||
                    assess[r].daily_prod < assess[r].daily_cons) {
                    all_excess = false;
                    break;
                }
            }
            if (all_excess) {
                cancel_reason = AgreementEndReason::AutoUnneeded;
                why = "Reserva máxima alcanzada con producción suficiente";
            }
        }

        // Si el acuerdo sigue en espera por bloqueo largo y necesita buscar alternativa.
        if (cancel_reason == AgreementEndReason::None && !ag->is_allied_aid &&
            ag->days_active >= 3U &&
            (ag->state == ContractState::SuspendedBlockade || ag->state == ContractState::SuspendedLogistics)) {
            cancel_reason = AgreementEndReason::Blockade;
            why = "Ruta interrumpida: liberar cupo para proveedor alterno";
        }

        if (cancel_reason != AgreementEndReason::None) {
            if (cancel_trade_agreement(actor_id, ag_id, cancel_reason)) {
                ++pol->agreements_cancelled;
                ++sum.agreements_cancelled;
                ++diagnostics_.auto_agreements_cancelled;
                set_pair_cooldown(actor_id, partner, prim, now + cd_sec);
                char dec[48];
                std::snprintf(dec, sizeof(dec), "Cancela #%llu", static_cast<unsigned long long>(ag_id));
                record_trade_decision(now, actor_id, partner, prim, kind, ag_id, 0,
                                      dec, (why != nullptr) ? why : agreement_end_reason_es(cancel_reason),
                                      "Proteger estabilidad nacional", "Contrato cerrado");
            }
        }
    }
}

void WorldMarket::seek_trade_deals_for_actor(
    std::uint16_t actor_id,
    simulation::WorldTime now,
    const std::array<ResourceTradeAssessment, kTradableResourceCount>& assess,
    AutoTradeCycleSummary& sum) noexcept {
    DarkestHourTradePolicy* pol = mutable_policy_for_actor(actor_id);
    if (pol == nullptr || !pol->auto_initiate) return;

    const bool is_om = is_outmap_actor(actor_id);
    const std::size_t max_own_ag = is_om
        ? std::min<std::size_t>(4U, std::max<std::size_t>(2U, config_.max_agreements_per_actor / 2U))
        : (config_.max_agreements_per_actor > 2U ? config_.max_agreements_per_actor - 2U : config_.max_agreements_per_actor);
    if (active_agreement_count_for(actor_id) >= max_own_ag) return;

    const std::int32_t max_props = std::max<std::int32_t>(
        1, is_om ? std::min<std::int32_t>(2, config_.partner_weights.max_proposals_per_cycle)
                 : config_.partner_weights.max_proposals_per_cycle);

    auto has_pending_or_max_pair = [&](std::uint16_t partner) noexcept -> bool {
        const bool partner_om = is_outmap_actor(partner);
        const std::size_t partner_ai_cap = partner_om
            ? std::min<std::size_t>(4U, std::max<std::size_t>(2U, config_.max_agreements_per_actor / 2U))
            : (config_.max_agreements_per_actor > 2U ? config_.max_agreements_per_actor - 2U : config_.max_agreements_per_actor);
        std::size_t open_pair = 0U;
        std::size_t partner_total = 0U;
        std::size_t om_om_count = 0U;
        for (const TradeAgreement& ag : agreements_) {
            if (ag.actor_a == partner || ag.actor_b == partner) {
                if (ag.is_pending_proposal() || ag.is_open_contract()) ++partner_total;
                if (partner_om && is_outmap_actor(ag.actor_a) && is_outmap_actor(ag.actor_b) &&
                    (ag.is_open_contract() || ag.is_pending_proposal())) {
                    ++om_om_count;
                }
            }
            const bool match = (ag.actor_a == actor_id && ag.actor_b == partner) ||
                               (ag.actor_b == actor_id && ag.actor_a == partner);
            if (!match) continue;
            if (ag.is_pending_proposal()) return true;
            if (ag.is_open_contract() && !ag.is_allied_aid) ++open_pair;
        }
        if (partner_total >= partner_ai_cap) return true;
        if (is_om && partner_om && om_om_count >= 2U) return true;
        return open_pair >= 2U;
    };

    const std::size_t total_actors_onmap = onmap_nation_count_;
    const std::size_t total_actors_outmap = outmap_nations_.size();
    const std::int64_t cash_stock = actor_money(actor_id);
    const std::int64_t committed_cash_out = committed_daily_export(actor_id, ResourceId::Money, true);
    const std::int64_t dom_cash_net = actor_daily_net_before_trade(actor_id, ResourceId::Money) +
                                      committed_daily_import(actor_id, ResourceId::Money);
    const bool has_crit_import = std::any_of(assess.begin(), assess.end(), [](const ResourceTradeAssessment& a) {
        return a.critical_shortage;
    });
    const std::int64_t daily_cash_cap = [&]() noexcept -> std::int64_t {
        std::int64_t cap = (cash_stock * static_cast<std::int64_t>(pol->max_cash_spend_pct)) / 100LL;
        const std::int64_t cash_cushion = has_crit_import
            ? std::max<std::int64_t>(30LL, cash_stock / 16LL)
            : std::max<std::int64_t>(15LL, cash_stock / 24LL);
        const std::int64_t sust_cap = has_crit_import
            ? std::max<std::int64_t>(cash_cushion / 2LL, dom_cash_net + cash_cushion)
            : std::max<std::int64_t>(10LL, dom_cash_net + cash_cushion);
        cap = std::min<std::int64_t>(cap, sust_cap);
        if (is_om) {
            if (const OutmapNation* om = outmap_nation_by_actor(actor_id)) {
                cap = std::max<std::int64_t>(cap, (std::max<std::int64_t>(0LL, om->base_daily_income) * 65LL) / 100LL);
            }
        }
        return std::max<std::int64_t>(0LL, cap - committed_cash_out);
    }();

    // Fase A: Ordenar recursos con necesidad de importación por urgencia.
    std::array<std::size_t, kTradableResourceCount> import_order{};
    for (std::size_t i = 0; i < kTradableResourceCount; ++i) import_order[i] = i;
    std::sort(import_order.begin(), import_order.end(), [&](std::size_t a, std::size_t b) {
        const auto& aa = assess[a];
        const auto& ab = assess[b];
        if (aa.critical_shortage != ab.critical_shortage) return aa.critical_shortage > ab.critical_shortage;
        if (aa.foreseeable_deficit != ab.foreseeable_deficit) return aa.foreseeable_deficit > ab.foreseeable_deficit;
        return aa.import_need > ab.import_need;
    });

    std::int64_t remaining_cash_cap = daily_cash_cap;
    std::size_t urgent_imports_left = 0U;
    for (std::size_t i = 0; i < kTradableResourceCount; ++i) {
        if (assess[i].import_need > 0 && pol->rules[i].allow_import) ++urgent_imports_left;
    }

    for (const std::size_t r : import_order) {
        if (sum.proposals_sent >= max_props || active_agreement_count_for(actor_id) >= max_own_ag) break;
        const auto rid = static_cast<ResourceId>(r);
        const auto& as = assess[r];
        if (as.import_need <= 0 || !pol->rules[r].allow_import) continue;
        const std::int64_t net_with_trade = as.daily_prod + as.committed_in - as.daily_cons - as.committed_out;
        if (!as.critical_shortage && as.stock >= as.desired && net_with_trade >= 0) continue;

        const std::int64_t want_daily = clamp_i64((as.import_need + 6LL) / 7LL, 2LL, 18LL);

        // Evaluar todos los socios posibles y elegir el mejor por heurística determinista.
        TradePartnerCandidate best{};
        auto check_cand = [&](std::uint16_t cand) noexcept {
            if (cand == actor_id || has_pending_or_max_pair(cand)) return;
            const TradePartnerCandidate sc = score_partner_for_trade(actor_id, cand, rid, true, want_daily, now);
            if (sc.eligible && sc.total_score > best.total_score) best = sc;
        };
        for (std::size_t n = 0; n < total_actors_onmap; ++n) check_cand(static_cast<std::uint16_t>(n));
        for (std::size_t o = 0; o < total_actors_outmap; ++o) {
            if (outmap_nations_[o].active) check_cand(static_cast<std::uint16_t>(kOutmapActorBaseId + o));
        }
        if (best.partner_id == kInvalidTraderActorId || !best.eligible) {
            if (urgent_imports_left > 0U) --urgent_imports_left;
            continue;
        }

        const std::int64_t max_supp = available_daily_export_surplus(best.partner_id, rid);
        std::int64_t final_import_qty = clamp_i64(std::min<std::int64_t>(want_daily, max_supp), 1LL, 30LL);
        ResourceBundle partner_gives{};
        partner_gives.set(rid, final_import_qty);
        std::int64_t fair_value = suggested_daily_money_counterpart(best.partner_id, actor_id, partner_gives);

        // Contraprestación bilateral: intentar primero TRUEQUE directo con excedentes diarios propios, y dinero solo como complemento o alternativa.
        ResourceBundle we_give{};
        std::int64_t remaining_val = fair_value;
        for (std::size_t k = 0; k < kTradableResourceCount; ++k) {
            if (k == r || remaining_val <= 15) continue;
            const auto rk = static_cast<ResourceId>(k);
            if (!pol->rules[k].allow_export || assess[k].export_surplus < 2) continue;
            const DarkestHourTradePolicy* ppol = trade_policy_for_actor(best.partner_id);
            if (ppol != nullptr && !ppol->rules[k].allow_import) continue;
            const std::int64_t unit_v = std::max<std::int64_t>(1LL, internal_unit_value_for(actor_id, rk));
            const std::int64_t max_give = std::min<std::int64_t>(30LL, assess[k].export_surplus);
            const std::int64_t want_units = std::min<std::int64_t>(max_give, (remaining_val + unit_v / 2LL) / unit_v);
            if (want_units > 0) {
                we_give.set(rk, want_units);
                remaining_val -= want_units * unit_v;
                break;
            }
        }
        const std::int64_t deal_cash_cap = (urgent_imports_left > 1U && remaining_cash_cap > 40LL)
            ? std::max<std::int64_t>(20LL, (remaining_cash_cap * 60LL) / 100LL)
            : remaining_cash_cap;
        if (remaining_val > 0 && we_give.total_physical() == 0 && deal_cash_cap > 0 && remaining_val > deal_cash_cap) {
            const std::int64_t unit_fair = std::max<std::int64_t>(1LL, fair_value / std::max<std::int64_t>(1LL, final_import_qty));
            const std::int64_t affordable_qty = deal_cash_cap / unit_fair;
            if (affordable_qty >= 1LL && affordable_qty < final_import_qty) {
                final_import_qty = affordable_qty;
                partner_gives = ResourceBundle{};
                partner_gives.set(rid, final_import_qty);
                fair_value = suggested_daily_money_counterpart(best.partner_id, actor_id, partner_gives);
                remaining_val = fair_value;
            }
        }
        if (remaining_val > 0) {
            const std::int64_t cash_offer = std::min<std::int64_t>(remaining_val, deal_cash_cap);
            if (cash_offer > 0 && cash_stock >= cash_offer + 40LL) {
                we_give.set(ResourceId::Money, cash_offer);
                remaining_val -= cash_offer;
            }
        }

        // Si el presupuesto permanente en efectivo no alcanza en una emergencia aguda, intentar intercambio puntual con stock libre.
        if (we_give.is_empty() || (remaining_val > fair_value / 2 && we_give.total_physical() == 0)) {
            if (as.critical_shortage && cash_stock >= fair_value) {
                ResourceBundle sp_give{}, sp_get{};
                sp_get.set(rid, std::min<std::int64_t>(final_import_qty * 2LL, max_supp / 2LL));
                const std::int64_t sp_cost = std::min<std::int64_t>(
                    cash_stock / 2LL, suggested_daily_money_counterpart(best.partner_id, actor_id, sp_get));
                if (sp_cost > 0) {
                    sp_give.set(ResourceId::Money, sp_cost);
                    const DarkestHourTradePolicy* ppol = trade_policy_for_actor(best.partner_id);
                    const bool p_auto = (ppol != nullptr && ppol->auto_respond);
                    std::uint64_t oid = 0ULL;
                    if (propose_spot_exchange(actor_id, best.partner_id, sp_give, sp_get, 4, p_auto, &oid)) {
                        ++sum.proposals_sent;
                        ++sum.purchases_negotiated;
                        record_trade_decision(now, actor_id, best.partner_id, rid,
                                              TradeDecisionKind::SpotExecuted, oid, best.total_score,
                                              "Compra puntual urgente", best.reason_es,
                                              "Evitar colapso de reserva crítica", p_auto ? "Ejecutada" : "Enviada");
                    }
                }
            }
            if (urgent_imports_left > 0U) --urgent_imports_left;
            continue;
        }

        const DarkestHourTradePolicy* ppol = trade_policy_for_actor(best.partner_id);
        const bool p_auto = (ppol != nullptr && ppol->auto_respond);
        std::uint64_t new_id = 0ULL;
        TradeRejectReason rr = TradeRejectReason::None;
        char msg[96] = {};
        if (propose_trade_agreement(actor_id, best.partner_id, we_give, partner_gives,
                                    1, as.critical_shortage ? 30 : 21, as.critical_shortage ? 5 : 3,
                                    true, false, p_auto, &new_id, &rr, msg, sizeof(msg))) {
            remaining_cash_cap = std::max<std::int64_t>(0LL, remaining_cash_cap - we_give.money());
            ++sum.proposals_sent;
            ++sum.purchases_negotiated;
            ++pol->agreements_created;
            ++diagnostics_.auto_agreements_proposed;
            char dec[48], exp[96];
            std::snprintf(dec, sizeof(dec), "Importar %lld %.16s",
                          static_cast<long long>(final_import_qty), resource_name_es(rid));
            std::snprintf(exp, sizeof(exp), "+%lld/d %.16s (%s)",
                          static_cast<long long>(final_import_qty), resource_name_es(rid),
                          we_give.total_physical() > 0 ? "trueque" : "efectivo");
            record_trade_decision(now, actor_id, best.partner_id, rid,
                                  TradeDecisionKind::ProposalSent, new_id, best.total_score,
                                  dec, best.reason_es, exp, p_auto ? "Aceptada" : "Propuesta enviada");
        }
        if (urgent_imports_left > 0U) --urgent_imports_left;
    }

    // Fase B: Colocar grandes excedentes exportables para financiar caja o trueque.
    std::array<std::size_t, kTradableResourceCount> export_order{};
    for (std::size_t i = 0; i < kTradableResourceCount; ++i) export_order[i] = i;
    std::sort(export_order.begin(), export_order.end(), [&](std::size_t a, std::size_t b) {
        return assess[a].export_surplus > assess[b].export_surplus;
    });

    for (const std::size_t r : export_order) {
        if (sum.proposals_sent >= max_props || active_agreement_count_for(actor_id) >= max_own_ag) break;
        const auto rid = static_cast<ResourceId>(r);
        const auto& as = assess[r];
        if (as.export_surplus < 2 || !pol->rules[r].allow_export || pol->rules[r].stockpile) continue;

        const std::int64_t offer_qty = clamp_i64(as.export_surplus, 1LL, 30LL);
        TradePartnerCandidate best{};
        auto check_buyer = [&](std::uint16_t cand) noexcept {
            if (cand == actor_id || has_pending_or_max_pair(cand)) return;
            const TradePartnerCandidate sc = score_partner_for_trade(actor_id, cand, rid, false, offer_qty, now);
            if (sc.eligible && sc.total_score > best.total_score) best = sc;
        };
        for (std::size_t n = 0; n < total_actors_onmap; ++n) check_buyer(static_cast<std::uint16_t>(n));
        if (!is_om) {
            for (std::size_t o = 0; o < total_actors_outmap; ++o) {
                if (outmap_nations_[o].active) check_buyer(static_cast<std::uint16_t>(kOutmapActorBaseId + o));
            }
        }
        if (best.partner_id == kInvalidTraderActorId || !best.eligible) continue;

        ResourceBundle we_give{};
        we_give.set(rid, offer_qty);
        const std::int64_t fair_cash = suggested_daily_money_counterpart(actor_id, best.partner_id, we_give);

        ResourceBundle partner_gives{};
        // Preferir trueque si el comprador tiene un excedente diario de algún recurso que nos falta o está bajo deseado.
        for (std::size_t k = 0; k < kTradableResourceCount; ++k) {
            if (k == r) continue;
            const auto rk = static_cast<ResourceId>(k);
            if (!pol->rules[k].allow_import) continue;
            if (assess[k].stock < assess[k].desired &&
                available_daily_export_surplus(best.partner_id, rk) >= 2) {
                const std::int64_t unit_v = std::max<std::int64_t>(1LL, internal_unit_value_for(best.partner_id, rk));
                const std::int64_t take = clamp_i64(
                    std::min<std::int64_t>(available_daily_export_surplus(best.partner_id, rk), fair_cash / unit_v),
                    1LL, 30LL);
                partner_gives.set(rk, take);
                break;
            }
        }
        if (partner_gives.is_empty()) {
            const std::int64_t cand_cash = actor_money(best.partner_id);
            const std::int64_t ask_cash = std::min<std::int64_t>(fair_cash, cand_cash / 6LL);
            if (ask_cash < 15) continue;
            partner_gives.set(ResourceId::Money, ask_cash);
        }

        const DarkestHourTradePolicy* ppol = trade_policy_for_actor(best.partner_id);
        const bool p_auto = (ppol != nullptr && ppol->auto_respond);
        std::uint64_t new_id = 0ULL;
        TradeRejectReason rr = TradeRejectReason::None;
        char msg[96] = {};
        if (propose_trade_agreement(actor_id, best.partner_id, we_give, partner_gives,
                                    1, 21, 2, true, false, p_auto, &new_id, &rr, msg, sizeof(msg))) {
            ++sum.proposals_sent;
            ++sum.sales_negotiated;
            ++pol->agreements_created;
            ++diagnostics_.auto_agreements_proposed;
            char dec[48], exp[96];
            std::snprintf(dec, sizeof(dec), "Exportar %lld %.16s",
                          static_cast<long long>(offer_qty), resource_name_es(rid));
            std::snprintf(exp, sizeof(exp), "Monetizar excedente (%s)",
                          partner_gives.total_physical() > 0 ? "trueque" : "efectivo");
            record_trade_decision(now, actor_id, best.partner_id, rid,
                                  TradeDecisionKind::ProposalSent, new_id, best.total_score,
                                  dec, best.reason_es, exp, p_auto ? "Aceptada" : "Propuesta enviada");
        }
    }
}

void WorldMarket::seek_allied_aid_for_actor(
    std::uint16_t actor_id,
    simulation::WorldTime now,
    const std::array<ResourceTradeAssessment, kTradableResourceCount>& assess,
    AutoTradeCycleSummary& sum) noexcept {
    DarkestHourTradePolicy* pol = mutable_policy_for_actor(actor_id);
    if (pol == nullptr || !pol->auto_initiate || !pol->help_allies) return;
    if (actor_in_fiscal_crisis(actor_id)) return;
    if (active_agreement_count_for(actor_id) >= config_.max_agreements_per_actor) return;

    const std::int64_t donor_cash = actor_money(actor_id);
    const std::int64_t donor_des_cash = actor_desired_reserve(actor_id, ResourceId::Money);

    auto check_ally = [&](std::uint16_t ally) noexcept {
        if (ally == actor_id || !is_valid_actor(ally)) return;
        bool is_ally = is_vassal_of(ally, actor_id) || is_vassal_of(actor_id, ally);
        if (!is_ally && actor_id < onmap_nation_count_ && ally < onmap_nation_count_ && diplo_ != nullptr) {
            is_ally = diplo_->are_allied(static_cast<std::uint8_t>(actor_id), static_cast<std::uint8_t>(ally));
        }
        if (!is_ally) return;
        if (!can_trade(actor_id, ally, nullptr)) return;

        // Evitar duplicar ayuda aliada activa hacia el mismo socio.
        for (const TradeAgreement& ex : agreements_) {
            if ((ex.is_open_contract() || ex.is_pending_proposal()) && ex.is_allied_aid &&
                ((ex.actor_a == actor_id && ex.actor_b == ally) ||
                 (ex.actor_b == actor_id && ex.actor_a == ally))) {
                return;
            }
        }

        const bool ally_distressed = actor_at_war(ally) || actor_in_fiscal_crisis(ally);
        if (!ally_distressed) return;

        ResourceBundle aid_give{};
        ResourceId aid_res = ResourceId::Money;
        for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
            const auto rid = static_cast<ResourceId>(r);
            if (assess[r].export_surplus < 2) continue;
            if (actor_stock(ally, rid) < actor_critical_reserve(ally, rid)) {
                const std::int64_t qty = clamp_i64(assess[r].export_surplus, 1LL, 15LL);
                aid_give.set(rid, qty);
                aid_res = rid;
                break;
            }
        }
        if (aid_give.is_empty() && donor_cash > donor_des_cash + 600LL && actor_money(ally) < 250LL) {
            const std::int64_t cash_grant = clamp_i64((donor_cash - donor_des_cash) / 25LL, 15LL, 80LL);
            aid_give.set(ResourceId::Money, cash_grant);
            aid_res = ResourceId::Money;
        }
        if (aid_give.is_empty()) return;

        ResourceBundle empty_ret{};
        const DarkestHourTradePolicy* apol = trade_policy_for_actor(ally);
        const bool p_auto = (apol != nullptr && apol->auto_respond);
        std::uint64_t aid_id = 0ULL;
        if (propose_trade_agreement(actor_id, ally, aid_give, empty_ret, 1, 7, 4, true, true, p_auto, &aid_id)) {
            ++sum.allied_aid_sent;
            ++sum.proposals_sent;
            record_trade_decision(now, actor_id, ally, aid_res,
                                  TradeDecisionKind::AlliedAidSent, aid_id, 50,
                                  "Enviar ayuda aliada", "Aliado en guerra o déficit agudo",
                                  "Sostener esfuerzo aliado sin comprometer reserva deseada",
                                  p_auto ? "Ayuda activa (7d)" : "Oferta de ayuda enviada");
        }
    };

    for (std::size_t n = 0; n < onmap_nation_count_; ++n) {
        check_ally(static_cast<std::uint16_t>(n));
        if (sum.allied_aid_sent >= 1) return;
    }
    for (std::size_t o = 0; o < outmap_nations_.size(); ++o) {
        if (outmap_nations_[o].active) check_ally(static_cast<std::uint16_t>(kOutmapActorBaseId + o));
        if (sum.allied_aid_sent >= 1) return;
    }
}

WorldMarket::AutoTradeCycleSummary WorldMarket::run_autonomous_trade_for_actor(
    std::uint16_t actor_id,
    simulation::WorldTime now) noexcept {
    AutoTradeCycleSummary sum{};
    if (!initialized_ || !is_valid_actor(actor_id)) return sum;
    DarkestHourTradePolicy* pol = mutable_policy_for_actor(actor_id);
    if (pol == nullptr) return sum;

    const std::int64_t cycle_len = std::max<std::int64_t>(1LL, config_.cycle_interval_seconds);
    const std::int64_t day_idx = now / cycle_len;
    const std::size_t slot = actor_to_cache_slot(actor_id);
    if (slot < kMaxCachedMarketActors) {
        last_auto_trade_day_[slot] = day_idx;
    }
    if (is_outmap_actor(actor_id)) {
        const std::size_t oi = static_cast<std::size_t>(actor_id - kOutmapActorBaseId);
        if (oi < outmap_nations_.size()) outmap_nations_[oi].last_auto_trade_time = now;
    }

    const bool at_war = actor_at_war(actor_id);
    const bool in_crisis = actor_in_fiscal_crisis(actor_id);

    std::array<ResourceTradeAssessment, kTradableResourceCount> assess{};
    if (!assess_actor_resources(actor_id, at_war, assess)) return sum;

    if (update_dynamic_policy_for_actor(actor_id, now, at_war, in_crisis, true)) {
        ++sum.policy_updates;
        (void)assess_actor_resources(actor_id, at_war, assess);
    }

    if (pol->auto_respond) {
        evaluate_pending_offers_for_actor(actor_id, now, sum);
    }
    if (pol->auto_initiate) {
        review_open_agreements_for_actor(actor_id, now, assess, sum);
        seek_trade_deals_for_actor(actor_id, now, assess, sum);
        seek_allied_aid_for_actor(actor_id, now, assess, sum);
    }

    if (sum.proposals_sent > 0 || sum.offers_accepted > 0 || sum.agreements_cancelled > 0) {
        std::snprintf(pol->last_action_es, sizeof(pol->last_action_es),
                      "Prop:%d Acep:%d Canc:%d",
                      sum.proposals_sent, sum.offers_accepted, sum.agreements_cancelled);
    }
    if (is_outmap_actor(actor_id)) {
        diagnostics_.outmap_auto_actions += static_cast<std::uint64_t>(
            sum.proposals_sent + sum.offers_accepted + sum.offers_rejected + sum.agreements_cancelled);
    }
    return sum;
}

void WorldMarket::run_autonomous_market_pass(simulation::WorldTime now) noexcept {
    const std::int64_t cycle_len = std::max<std::int64_t>(1LL, config_.cycle_interval_seconds);
    const std::int64_t day_idx = now / cycle_len;

    // 1) Naciones en el mapa que activaron auto-comercio manualmente o sin AIManager.
    for (std::size_t n = 0; n < onmap_nation_count_; ++n) {
        if (!is_valid_actor(static_cast<std::uint16_t>(n))) continue;
        if (!dh_policies_[n].auto_initiate && !dh_policies_[n].auto_respond) continue;
        if (last_auto_trade_day_[n] >= day_idx) continue;
        (void)run_autonomous_trade_for_actor(static_cast<std::uint16_t>(n), now);
    }

    // 2) Países Outmap autónomos (con reservas y caja finitas).
    if (config_.enable_outmap_auto_trade) {
        for (std::size_t o = 0; o < outmap_nations_.size(); ++o) {
            OutmapNation& om = outmap_nations_[o];
            if (!om.active || !om.ai_controlled) continue;
            if (!om.policy.auto_initiate && !om.policy.auto_respond) continue;
            const std::size_t slot = actor_to_cache_slot(om.actor_id);
            if (slot < kMaxCachedMarketActors && last_auto_trade_day_[slot] >= day_idx) continue;
            (void)run_autonomous_trade_for_actor(om.actor_id, now);
        }
    }
}

void WorldMarket::apply_cycle(
    simulation::EventId /*event_id*/,
    std::uint64_t cycle_id,
    simulation::WorldTime world_time) {
    const std::uint64_t t0 = engine::platform::get_monotonic_time_ns();

    invalidate_route_cache();
    step_outmap_economy(world_time);
    expire_pending_offers(world_time);
    settle_trade_agreements(world_time);
    run_autonomous_market_pass(world_time);
    prune_closed_records();

    last_applied_cycle_ = cycle_id;
    next_cycle_number_ = cycle_id + 1ULL;
    ++diagnostics_.cycles_processed;

    const std::uint64_t t1 = engine::platform::get_monotonic_time_ns();
    diagnostics_.last_cycle_us = (t1 - t0) / 1000ULL;
    diagnostics_.market_checksum = compute_checksum();
}

// ============================================================================
// Determinismo y serialización binaria (MKT1 v8 + lectura v7 + migración v6)
// ============================================================================

std::uint64_t WorldMarket::compute_checksum() const noexcept {
    std::uint64_t h = simulation::kFnvOffsetBasis64;
    h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(onmap_nation_count_));
    h = simulation::fnv1a_mix_u64(h, last_applied_cycle_);
    h = simulation::fnv1a_mix_u64(h, next_agreement_id_);
    h = simulation::fnv1a_mix_u64(h, next_spot_offer_id_);
    h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(outmap_nations_.size()));
    for (const OutmapNation& om : outmap_nations_) {
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(om.actor_id));
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(om.money));
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(om.ai_controlled ? 1 : 0));
        for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
            h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(om.stock[r]));
            h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(om.policy.rules[r].intent));
        }
    }
    for (std::size_t n = 0; n < onmap_nation_count_; ++n) {
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(dh_policies_[n].auto_initiate ? 1 : 0));
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(dh_policies_[n].auto_respond ? 1 : 0));
        for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
            h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(dh_policies_[n].rules[r].intent));
        }
    }
    for (const TradeAgreement& ag : agreements_) {
        h = simulation::fnv1a_mix_u64(h, ag.agreement_id);
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(ag.actor_a));
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(ag.actor_b));
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(ag.state));
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(ag.efficiency_pct));
        mix_bundle(h, ag.a_gives);
        mix_bundle(h, ag.b_gives);
        mix_bundle(h, ag.total_a_delivered);
        mix_bundle(h, ag.total_b_delivered);
    }
    for (const SpotExchangeOffer& o : spot_offers_) {
        h = simulation::fnv1a_mix_u64(h, o.offer_id);
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(o.state));
        mix_bundle(h, o.a_gives);
        mix_bundle(h, o.b_gives);
    }
    h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(pair_stats_.size()));
    for (const PairStatEntry& e : pair_stats_) {
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(e.key));
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(e.stat.fulfilled));
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(e.stat.missed));
        h = simulation::fnv1a_mix_u64(h, static_cast<std::uint64_t>(e.stat.rejected));
    }
    return h;
}

bool WorldMarket::export_binary(std::vector<std::uint8_t>& out) const noexcept {
    out.clear();
    persistence::BinaryWriter w(out);
    w.write_u32(kMarketBinaryMagic);
    w.write_u32(kMarketSchemaVersion);
    w.write_u32(static_cast<std::uint32_t>(onmap_nation_count_));
    w.write_u64(next_agreement_id_);
    w.write_u64(next_spot_offer_id_);
    w.write_u64(next_delivery_id_);
    w.write_u64(next_cycle_number_);
    w.write_u64(last_applied_cycle_);

    // Matrices de embargos, restricciones y bloqueos.
    for (std::size_t a = 0; a < kMaxMarketOnMapNations; ++a) {
        for (std::size_t b = 0; b < kMaxMarketOnMapNations; ++b) {
            w.write_bool(manual_embargo_onmap_[a][b]);
            w.write_bool(restriction_onmap_[a][b]);
            w.write_bool(blockade_onmap_[a][b]);
        }
        for (std::size_t o = 0; o < kMaxOutmapNations; ++o) {
            w.write_bool(manual_embargo_to_outmap_[a][o]);
            w.write_bool(restriction_to_outmap_[a][o]);
            w.write_bool(blockade_to_outmap_[a][o]);
        }
    }

    // Países Outmap (base v7).
    w.write_u32(static_cast<std::uint32_t>(outmap_nations_.size()));
    for (const OutmapNation& om : outmap_nations_) {
        w.write_u16(om.actor_id);
        w.write_bool(om.active);
        w.write_str(om.name_es);
        w.write_str(om.region_es);
        w.write_u8(static_cast<std::uint8_t>(om.specialty));
        w.write_u8(static_cast<std::uint8_t>(om.status));
        w.write_str(om.overlord_name_es);
        w.write_u16(om.overlord_actor_id);
        w.write_i32(om.overlord_efficiency_bonus_pct);
        w.write_i32(om.overlord_fee_discount_pct);
        w.write_i64(om.money);
        w.write_i64(om.base_daily_income);
        w.write_i32(om.tariff_pct);
        w.write_bool(om.is_maritime_only);
        for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
            w.write_i64(om.stock[r]);
            w.write_i64(om.daily_prod[r]);
            w.write_i64(om.daily_cons[r]);
            w.write_i64(om.critical_reserve[r]);
            w.write_i64(om.target_reserve[r]);
            w.write_i64(om.max_reserve[r]);
        }
        for (std::size_t n = 0; n < kMaxMarketOnMapNations; ++n) {
            w.write_i32(om.relation_score[n]);
            w.write_bool(om.embargo_onmap[n]);
            w.write_bool(om.restriction_onmap[n]);
            w.write_bool(om.blockade_onmap[n]);
        }
    }

    // Políticas por nación (base v7).
    for (std::size_t n = 0; n < onmap_nation_count_; ++n) {
        const auto& dp = dh_policies_[n];
        w.write_bool(dp.auto_initiate);
        w.write_bool(dp.auto_respond);
        w.write_bool(dp.auto_cancel_inefficient);
        w.write_bool(dp.help_allies);
        w.write_i32(dp.critical_stock_days);
        w.write_i32(dp.desired_stock_days);
        w.write_i32(dp.max_cash_spend_pct);
        w.write_i32(dp.wartime_stockpile_mult_pct);
        w.write_i32(dp.min_efficiency_pct);
        w.write_i32(dp.cancel_efficiency_pct);
        for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
            w.write_bool(dp.rules[r].allow_import);
            w.write_bool(dp.rules[r].allow_export);
            w.write_bool(dp.rules[r].stockpile);
            w.write_i64(dp.rules[r].stockpile_cap);
        }
    }

    // Acuerdos permanentes.
    w.write_u32(static_cast<std::uint32_t>(agreements_.size()));
    for (const TradeAgreement& ag : agreements_) {
        w.write_u64(ag.agreement_id);
        w.write_u64(ag.supersedes_agreement_id);
        w.write_u16(ag.actor_a);
        w.write_u16(ag.actor_b);
        write_bundle(w, ag.a_gives);
        write_bundle(w, ag.b_gives);
        w.write_i32(ag.frequency_days);
        w.write_i32(ag.duration_days);
        w.write_i32(ag.priority);
        w.write_i32(ag.efficiency_pct);
        w.write_u8(static_cast<std::uint8_t>(ag.route_kind));
        w.write_u8(static_cast<std::uint8_t>(ag.state));
        w.write_u8(static_cast<std::uint8_t>(ag.end_reason));
        w.write_u32(ag.days_active);
        w.write_u32(ag.cycles_settled);
        w.write_u32(ag.cycles_missed);
        w.write_u32(ag.consecutive_missed);
        w.write_bool(ag.active);
        w.write_bool(ag.auto_created);
        w.write_bool(ag.is_allied_aid);
        w.write_bool(ag.is_unilateral_tribute);
        w.write_i64(ag.created_time);
        w.write_i64(ag.expires_at);
        w.write_i64(ag.next_settlement_time);
        w.write_i64(ag.last_settled_time);
        w.write_i64(ag.offer_expires_at);
        write_bundle(w, ag.last_a_delivered);
        write_bundle(w, ag.last_b_delivered);
        write_bundle(w, ag.total_a_delivered);
        write_bundle(w, ag.total_b_delivered);
        w.write_str(ag.last_note_es);
    }

    // Ofertas puntuales.
    w.write_u32(static_cast<std::uint32_t>(spot_offers_.size()));
    for (const SpotExchangeOffer& o : spot_offers_) {
        w.write_u64(o.offer_id);
        w.write_u16(o.actor_a);
        w.write_u16(o.actor_b);
        write_bundle(w, o.a_gives);
        write_bundle(w, o.b_gives);
        w.write_i32(o.efficiency_pct);
        w.write_u8(static_cast<std::uint8_t>(o.state));
        w.write_u8(static_cast<std::uint8_t>(o.last_reason));
        w.write_i64(o.created_time);
        w.write_i64(o.expires_at);
        w.write_i64(o.resolved_time);
        w.write_str(o.note_es);
    }

    // Historial de entregas.
    w.write_u32(static_cast<std::uint32_t>(delivery_count_));
    for (std::size_t i = 0; i < delivery_count_; ++i) {
        const TradeDeliveryRecord* rec = recent_delivery(delivery_count_ - 1U - i);
        if (rec == nullptr) continue;
        w.write_u64(rec->delivery_id);
        w.write_u64(rec->ref_id);
        w.write_u16(rec->actor_a);
        w.write_u16(rec->actor_b);
        write_bundle(w, rec->a_delivered);
        write_bundle(w, rec->b_delivered);
        w.write_i32(rec->efficiency_pct);
        w.write_u8(static_cast<std::uint8_t>(rec->route_kind));
        w.write_bool(rec->is_spot_exchange);
        w.write_bool(rec->succeeded);
        w.write_u8(static_cast<std::uint8_t>(rec->fail_reason));
        w.write_i64(rec->world_time);
    }

    // Extensiones v8: autonomía Outmap, intenciones por recurso, fiabilidad/cooldowns e historial de decisiones.
    auto write_policy_ext = [&](const DarkestHourTradePolicy& dp) {
        w.write_u64(dp.agreements_created);
        w.write_u64(dp.agreements_cancelled);
        w.write_u64(dp.daily_settlements);
        w.write_i64(dp.net_cash_flow);
        w.write_str(dp.last_action_es);
        for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
            w.write_bool(dp.rules[r].auto_policy);
            w.write_u8(static_cast<std::uint8_t>(dp.rules[r].intent));
        }
    };
    for (std::size_t n = 0; n < onmap_nation_count_; ++n) {
        write_policy_ext(dh_policies_[n]);
    }
    for (const OutmapNation& om : outmap_nations_) {
        w.write_bool(om.ai_controlled);
        w.write_bool(om.fiscal_crisis);
        w.write_i64(om.last_auto_trade_time);
        w.write_bool(om.policy.auto_initiate);
        w.write_bool(om.policy.auto_respond);
        w.write_bool(om.policy.auto_cancel_inefficient);
        w.write_bool(om.policy.help_allies);
        w.write_i32(om.policy.critical_stock_days);
        w.write_i32(om.policy.desired_stock_days);
        w.write_i32(om.policy.max_cash_spend_pct);
        w.write_i32(om.policy.wartime_stockpile_mult_pct);
        w.write_i32(om.policy.min_efficiency_pct);
        w.write_i32(om.policy.cancel_efficiency_pct);
        for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
            w.write_bool(om.policy.rules[r].allow_import);
            w.write_bool(om.policy.rules[r].allow_export);
            w.write_bool(om.policy.rules[r].stockpile);
            w.write_i64(om.policy.rules[r].stockpile_cap);
        }
        write_policy_ext(om.policy);
    }
    for (std::size_t i = 0; i < kMaxCachedMarketActors; ++i) {
        w.write_i64(last_auto_trade_day_[i]);
    }
    w.write_u32(static_cast<std::uint32_t>(pair_stats_.size()));
    for (const PairStatEntry& e : pair_stats_) {
        w.write_u32(e.key);
        w.write_u16(e.stat.fulfilled);
        w.write_u16(e.stat.missed);
        w.write_u16(e.stat.rejected);
        w.write_i64(e.stat.cooldown_until);
        for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
            w.write_i64(e.stat.res_cooldown_until[r]);
        }
    }
    w.write_u32(static_cast<std::uint32_t>(decision_count_));
    for (std::size_t i = 0; i < decision_count_; ++i) {
        const TradeDecisionRecord* rec = recent_decision(decision_count_ - 1U - i);
        if (rec == nullptr) continue;
        w.write_i64(rec->world_time);
        w.write_u16(rec->actor_id);
        w.write_u16(rec->partner_id);
        w.write_u8(static_cast<std::uint8_t>(rec->resource));
        w.write_u8(static_cast<std::uint8_t>(rec->kind));
        w.write_u64(rec->ref_agreement_id);
        w.write_i32(rec->score);
        w.write_str(rec->decision_es);
        w.write_str(rec->reason_es);
        w.write_str(rec->expected_result_es);
        w.write_str(rec->real_result_es);
    }
    return true;
}

bool WorldMarket::import_legacy_v6(const std::uint8_t* /*data*/, std::size_t /*size*/) noexcept {
    // Migración segura desde MKT1 v6 (antigua bolsa):
    // Se descartan el libro de órdenes centralizado y la reserva neutra ficticia.
    // Se conservan las naciones Outmap recién inicializadas y las restricciones diplomáticas vivas.
    agreements_.clear();
    spot_offers_.clear();
    delivery_log_.fill(TradeDeliveryRecord{});
    delivery_head_ = 0;
    delivery_count_ = 0;
    decision_log_.fill(TradeDecisionRecord{});
    decision_head_ = 0;
    decision_count_ = 0;
    last_auto_trade_day_.fill(-1LL);
    pair_stats_.clear();
    invalidate_route_cache();
    push_alert((sim_ != nullptr) ? sim_->current_time() : 0, ResourceId::Money, 0,
               "Partida migrada desde bolsa v6 a comercio bilateral v8");
    diagnostics_.market_checksum = compute_checksum();
    return true;
}

bool WorldMarket::import_binary(const std::uint8_t* data, std::size_t size) noexcept {
    if (!initialized_ || data == nullptr || size < 12U) return false;
    persistence::BinaryReader r(data, size);
    std::uint32_t magic = 0U, schema = 0U;
    if (!r.read_u32(magic) || !r.read_u32(schema) || magic != kMarketBinaryMagic) {
        return false;
    }
    if (schema <= kLegacySchemaV6) {
        return import_legacy_v6(data, size);
    }
    if (schema != kLegacySchemaV7 && schema != kMarketSchemaVersion) {
        return false;
    }

    std::uint32_t onmap_saved = 0U;
    if (!r.read_u32(onmap_saved) ||
        !r.read_u64(next_agreement_id_) ||
        !r.read_u64(next_spot_offer_id_) ||
        !r.read_u64(next_delivery_id_) ||
        !r.read_u64(next_cycle_number_) ||
        !r.read_u64(last_applied_cycle_)) {
        return false;
    }

    for (std::size_t a = 0; a < kMaxMarketOnMapNations; ++a) {
        for (std::size_t b = 0; b < kMaxMarketOnMapNations; ++b) {
            if (!r.read_bool(manual_embargo_onmap_[a][b]) ||
                !r.read_bool(restriction_onmap_[a][b]) ||
                !r.read_bool(blockade_onmap_[a][b])) return false;
        }
        for (std::size_t o = 0; o < kMaxOutmapNations; ++o) {
            if (!r.read_bool(manual_embargo_to_outmap_[a][o]) ||
                !r.read_bool(restriction_to_outmap_[a][o]) ||
                !r.read_bool(blockade_to_outmap_[a][o])) return false;
        }
    }

    std::uint32_t om_count = 0U;
    if (!r.read_u32(om_count) || om_count > kMaxOutmapNations) return false;
    outmap_nations_.clear();
    outmap_nations_.reserve(om_count);
    for (std::uint32_t i = 0U; i < om_count; ++i) {
        OutmapNation om{};
        std::string nm, reg, ovn;
        std::uint8_t sp = 0U, st = 0U;
        if (!r.read_u16(om.actor_id) || !r.read_bool(om.active) ||
            !r.read_str(nm) || !r.read_str(reg) ||
            !r.read_u8(sp) || !r.read_u8(st) ||
            !r.read_str(ovn) || !r.read_u16(om.overlord_actor_id) ||
            !r.read_i32(om.overlord_efficiency_bonus_pct) ||
            !r.read_i32(om.overlord_fee_discount_pct) ||
            !r.read_i64(om.money) || !r.read_i64(om.base_daily_income) ||
            !r.read_i32(om.tariff_pct) || !r.read_bool(om.is_maritime_only)) return false;
        copy_cstr(om.name_es, sizeof(om.name_es), nm.c_str());
        copy_cstr(om.region_es, sizeof(om.region_es), reg.c_str());
        copy_cstr(om.overlord_name_es, sizeof(om.overlord_name_es), ovn.c_str());
        om.specialty = static_cast<ResourceId>(sp);
        om.status = static_cast<OutmapPoliticalStatus>(st);
        om.ai_controlled = true;
        om.policy = DarkestHourTradePolicy::make_default(config_.enable_outmap_auto_trade);
        for (std::size_t k = 0; k < kTradableResourceCount; ++k) {
            if (!r.read_i64(om.stock[k]) || !r.read_i64(om.daily_prod[k]) ||
                !r.read_i64(om.daily_cons[k]) || !r.read_i64(om.critical_reserve[k]) ||
                !r.read_i64(om.target_reserve[k]) || !r.read_i64(om.max_reserve[k])) return false;
            om.policy.rules[k].stockpile_cap = om.max_reserve[k];
        }
        for (std::size_t n = 0; n < kMaxMarketOnMapNations; ++n) {
            if (!r.read_i32(om.relation_score[n]) || !r.read_bool(om.embargo_onmap[n]) ||
                !r.read_bool(om.restriction_onmap[n]) || !r.read_bool(om.blockade_onmap[n])) return false;
        }
        outmap_nations_.push_back(om);
    }

    const std::size_t pol_n = std::min<std::size_t>(onmap_saved, kMaxMarketOnMapNations);
    for (std::size_t n = 0; n < pol_n; ++n) {
        DarkestHourTradePolicy dp{};
        if (!r.read_bool(dp.auto_initiate) || !r.read_bool(dp.auto_respond) ||
            !r.read_bool(dp.auto_cancel_inefficient) || !r.read_bool(dp.help_allies) ||
            !r.read_i32(dp.critical_stock_days) || !r.read_i32(dp.desired_stock_days) ||
            !r.read_i32(dp.max_cash_spend_pct) || !r.read_i32(dp.wartime_stockpile_mult_pct) ||
            !r.read_i32(dp.min_efficiency_pct) || !r.read_i32(dp.cancel_efficiency_pct)) return false;
        for (std::size_t k = 0; k < kTradableResourceCount; ++k) {
            if (!r.read_bool(dp.rules[k].allow_import) || !r.read_bool(dp.rules[k].allow_export) ||
                !r.read_bool(dp.rules[k].stockpile) || !r.read_i64(dp.rules[k].stockpile_cap)) return false;
        }
        if (n < onmap_nation_count_) dh_policies_[n] = dp;
    }

    std::uint32_t ag_count = 0U;
    if (!r.read_u32(ag_count) || ag_count > 2048U) return false;
    agreements_.clear();
    agreements_.reserve(ag_count);
    for (std::uint32_t i = 0U; i < ag_count; ++i) {
        TradeAgreement ag{};
        std::uint8_t rk = 0U, st = 0U, er = 0U;
        std::string note;
        if (!r.read_u64(ag.agreement_id) || !r.read_u64(ag.supersedes_agreement_id) ||
            !r.read_u16(ag.actor_a) || !r.read_u16(ag.actor_b) ||
            !read_bundle(r, ag.a_gives) || !read_bundle(r, ag.b_gives) ||
            !r.read_i32(ag.frequency_days) || !r.read_i32(ag.duration_days) ||
            !r.read_i32(ag.priority) || !r.read_i32(ag.efficiency_pct) ||
            !r.read_u8(rk) || !r.read_u8(st) || !r.read_u8(er) ||
            !r.read_u32(ag.days_active) || !r.read_u32(ag.cycles_settled) ||
            !r.read_u32(ag.cycles_missed) || !r.read_u32(ag.consecutive_missed) ||
            !r.read_bool(ag.active) || !r.read_bool(ag.auto_created) ||
            !r.read_bool(ag.is_allied_aid) || !r.read_bool(ag.is_unilateral_tribute) ||
            !r.read_i64(ag.created_time) || !r.read_i64(ag.expires_at) ||
            !r.read_i64(ag.next_settlement_time) || !r.read_i64(ag.last_settled_time) ||
            !r.read_i64(ag.offer_expires_at) ||
            !read_bundle(r, ag.last_a_delivered) || !read_bundle(r, ag.last_b_delivered) ||
            !read_bundle(r, ag.total_a_delivered) || !read_bundle(r, ag.total_b_delivered) ||
            !r.read_str(note)) return false;
        ag.frequency_days = 1; // Normalizar acuerdos heredados a flujo diario estricto.
        ag.route_kind = static_cast<TradeRouteKind>(rk);
        ag.state = static_cast<ContractState>(st);
        ag.end_reason = static_cast<AgreementEndReason>(er);
        copy_cstr(ag.last_note_es, sizeof(ag.last_note_es), note.c_str());
        agreements_.push_back(ag);
    }

    std::uint32_t spot_count = 0U;
    if (!r.read_u32(spot_count) || spot_count > 1024U) return false;
    spot_offers_.clear();
    spot_offers_.reserve(spot_count);
    for (std::uint32_t i = 0U; i < spot_count; ++i) {
        SpotExchangeOffer o{};
        std::uint8_t st = 0U, lr = 0U;
        std::string note;
        if (!r.read_u64(o.offer_id) || !r.read_u16(o.actor_a) || !r.read_u16(o.actor_b) ||
            !read_bundle(r, o.a_gives) || !read_bundle(r, o.b_gives) ||
            !r.read_i32(o.efficiency_pct) || !r.read_u8(st) || !r.read_u8(lr) ||
            !r.read_i64(o.created_time) || !r.read_i64(o.expires_at) ||
            !r.read_i64(o.resolved_time) || !r.read_str(note)) return false;
        o.state = static_cast<SpotExchangeState>(st);
        o.last_reason = static_cast<TradeRejectReason>(lr);
        copy_cstr(o.note_es, sizeof(o.note_es), note.c_str());
        spot_offers_.push_back(o);
    }

    std::uint32_t del_count = 0U;
    if (!r.read_u32(del_count) || del_count > kMarketTradeHistoryCapacity) return false;
    delivery_log_.fill(TradeDeliveryRecord{});
    delivery_head_ = 0;
    delivery_count_ = 0;
    for (std::uint32_t i = 0U; i < del_count; ++i) {
        TradeDeliveryRecord rec{};
        std::uint8_t rk = 0U, fr = 0U;
        if (!r.read_u64(rec.delivery_id) || !r.read_u64(rec.ref_id) ||
            !r.read_u16(rec.actor_a) || !r.read_u16(rec.actor_b) ||
            !read_bundle(r, rec.a_delivered) || !read_bundle(r, rec.b_delivered) ||
            !r.read_i32(rec.efficiency_pct) || !r.read_u8(rk) ||
            !r.read_bool(rec.is_spot_exchange) || !r.read_bool(rec.succeeded) ||
            !r.read_u8(fr) || !r.read_i64(rec.world_time)) return false;
        rec.route_kind = static_cast<TradeRouteKind>(rk);
        rec.fail_reason = static_cast<TradeRejectReason>(fr);
        push_delivery(rec);
    }

    decision_log_.fill(TradeDecisionRecord{});
    decision_head_ = 0;
    decision_count_ = 0;
    last_auto_trade_day_.fill(-1LL);
    pair_stats_.clear();
    invalidate_route_cache();

    if (schema >= kMarketSchemaVersion) {
        auto read_policy_ext = [&](DarkestHourTradePolicy& dp, bool store) noexcept -> bool {
            std::string act;
            if (!r.read_u64(dp.agreements_created) || !r.read_u64(dp.agreements_cancelled) ||
                !r.read_u64(dp.daily_settlements) || !r.read_i64(dp.net_cash_flow) ||
                !r.read_str(act)) {
                return false;
            }
            if (store) copy_cstr(dp.last_action_es, sizeof(dp.last_action_es), act.c_str());
            for (std::size_t k = 0; k < kTradableResourceCount; ++k) {
                bool ap = true;
                std::uint8_t in = 0U;
                if (!r.read_bool(ap) || !r.read_u8(in)) return false;
                if (store) {
                    dp.rules[k].auto_policy = ap;
                    dp.rules[k].intent = (in <= static_cast<std::uint8_t>(ResourceTradeIntent::PrioritizeStrategic))
                        ? static_cast<ResourceTradeIntent>(in)
                        : ResourceTradeIntent::Neutral;
                }
            }
            return true;
        };
        for (std::size_t n = 0; n < pol_n; ++n) {
            DarkestHourTradePolicy dummy{};
            DarkestHourTradePolicy& target = (n < onmap_nation_count_) ? dh_policies_[n] : dummy;
            if (!read_policy_ext(target, n < onmap_nation_count_)) return false;
        }
        for (OutmapNation& om : outmap_nations_) {
            if (!r.read_bool(om.ai_controlled) || !r.read_bool(om.fiscal_crisis) ||
                !r.read_i64(om.last_auto_trade_time) ||
                !r.read_bool(om.policy.auto_initiate) || !r.read_bool(om.policy.auto_respond) ||
                !r.read_bool(om.policy.auto_cancel_inefficient) || !r.read_bool(om.policy.help_allies) ||
                !r.read_i32(om.policy.critical_stock_days) || !r.read_i32(om.policy.desired_stock_days) ||
                !r.read_i32(om.policy.max_cash_spend_pct) || !r.read_i32(om.policy.wartime_stockpile_mult_pct) ||
                !r.read_i32(om.policy.min_efficiency_pct) || !r.read_i32(om.policy.cancel_efficiency_pct)) {
                return false;
            }
            for (std::size_t k = 0; k < kTradableResourceCount; ++k) {
                if (!r.read_bool(om.policy.rules[k].allow_import) ||
                    !r.read_bool(om.policy.rules[k].allow_export) ||
                    !r.read_bool(om.policy.rules[k].stockpile) ||
                    !r.read_i64(om.policy.rules[k].stockpile_cap)) return false;
            }
            if (!read_policy_ext(om.policy, true)) return false;
        }
        for (std::size_t i = 0; i < kMaxCachedMarketActors; ++i) {
            if (!r.read_i64(last_auto_trade_day_[i])) return false;
        }
        std::uint32_t ps_cnt = 0U;
        if (!r.read_u32(ps_cnt) || ps_cnt > 2048U) return false;
        pair_stats_.reserve(ps_cnt);
        for (std::uint32_t i = 0U; i < ps_cnt; ++i) {
            PairStatEntry e{};
            if (!r.read_u32(e.key) || !r.read_u16(e.stat.fulfilled) ||
                !r.read_u16(e.stat.missed) || !r.read_u16(e.stat.rejected) ||
                !r.read_i64(e.stat.cooldown_until)) return false;
            for (std::size_t k = 0; k < kTradableResourceCount; ++k) {
                if (!r.read_i64(e.stat.res_cooldown_until[k])) return false;
            }
            pair_stats_.push_back(e);
        }
        std::uint32_t dec_cnt = 0U;
        if (!r.read_u32(dec_cnt) || dec_cnt > kMarketDecisionLogCapacity) return false;
        for (std::uint32_t i = 0U; i < dec_cnt; ++i) {
            TradeDecisionRecord rec{};
            std::uint8_t r_id = 0U, kd = 0U;
            std::string dec_s, rsn_s, exp_s, real_s;
            if (!r.read_i64(rec.world_time) || !r.read_u16(rec.actor_id) || !r.read_u16(rec.partner_id) ||
                !r.read_u8(r_id) || !r.read_u8(kd) || !r.read_u64(rec.ref_agreement_id) ||
                !r.read_i32(rec.score) || !r.read_str(dec_s) || !r.read_str(rsn_s) ||
                !r.read_str(exp_s) || !r.read_str(real_s)) return false;
            rec.resource = is_any_resource(static_cast<ResourceId>(r_id))
                ? static_cast<ResourceId>(r_id) : ResourceId::Money;
            rec.kind = (kd <= static_cast<std::uint8_t>(TradeDecisionKind::SpotExecuted))
                ? static_cast<TradeDecisionKind>(kd) : TradeDecisionKind::PolicyChanged;
            copy_cstr(rec.decision_es, sizeof(rec.decision_es), dec_s.c_str());
            copy_cstr(rec.reason_es, sizeof(rec.reason_es), rsn_s.c_str());
            copy_cstr(rec.expected_result_es, sizeof(rec.expected_result_es), exp_s.c_str());
            copy_cstr(rec.real_result_es, sizeof(rec.real_result_es), real_s.c_str());
            decision_log_[decision_head_] = rec;
            decision_head_ = (decision_head_ + 1U) % kMarketDecisionLogCapacity;
            if (decision_count_ < kMarketDecisionLogCapacity) ++decision_count_;
        }
    }

    diagnostics_.market_checksum = compute_checksum();
    return true;
}

} // namespace engine::economy
