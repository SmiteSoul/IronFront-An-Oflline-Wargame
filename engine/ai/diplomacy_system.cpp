#include "engine/ai/diplomacy_system.hpp"

#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <cstdio>

#include "engine/economy/economy_system.hpp"
#include "engine/persistence/binary_codec.hpp"

namespace engine::ai {

namespace {

std::int32_t clamp_i32(std::int32_t v, std::int32_t lo, std::int32_t hi) noexcept {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

std::string to_lower_ascii(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

void append_clause(std::string& dst, const std::string& item) {
    if (item.empty()) return;
    if (!dst.empty()) dst += ", ";
    dst += item;
}

bool contains_u16(const std::vector<std::uint16_t>& v, std::uint16_t x) noexcept {
    for (std::uint16_t e : v) {
        if (e == x) return true;
    }
    return false;
}

bool is_treaty_state(DiplomaticState st) noexcept {
    return st == DiplomaticState::Alliance ||
           st == DiplomaticState::RightOfPassage ||
           st == DiplomaticState::NonAggression ||
           st == DiplomaticState::Ceasefire;
}

enum ClauseKind : int {
    kClauseRop = 0,
    kClauseVision = 1,
    kClauseIntel = 2
};

void write_offer_terms(persistence::BinaryWriter& w, const TradeOfferTerms& t) {
    for (std::size_t i = 0; i < economy::kResourceCount; ++i) {
        w.write_i64(t.give_resources[i]);
    }
    for (std::size_t i = 0; i < economy::kResourceCount; ++i) {
        w.write_i64(t.receive_resources[i]);
    }
    w.write_u32(static_cast<std::uint32_t>(t.give_provinces.size()));
    for (std::uint16_t pid : t.give_provinces) {
        w.write_u16(pid);
    }
    w.write_u32(static_cast<std::uint32_t>(t.receive_provinces.size()));
    for (std::uint16_t pid : t.receive_provinces) {
        w.write_u16(pid);
    }
    w.write_bool(t.has_state_change);
    w.write_u8(static_cast<std::uint8_t>(t.new_state));
    w.write_bool(t.grant_rop_from_to);
    w.write_bool(t.grant_rop_to_from);
    w.write_bool(t.grant_vision_from_to);
    w.write_bool(t.grant_vision_to_from);
    w.write_bool(t.grant_intel_from_to);
    w.write_bool(t.grant_intel_to_from);
    w.write_bool(t.lift_embargo_from_to);
    w.write_bool(t.lift_embargo_to_from);
    w.write_bool(t.ban_embargo);
    w.write_i64(t.duration_seconds);
}

bool read_offer_terms(persistence::BinaryReader& r, TradeOfferTerms& t) {
    for (std::size_t i = 0; i < economy::kResourceCount; ++i) {
        if (!r.read_i64(t.give_resources[i])) return false;
    }
    for (std::size_t i = 0; i < economy::kResourceCount; ++i) {
        if (!r.read_i64(t.receive_resources[i])) return false;
    }
    std::uint32_t gp = 0, rp = 0;
    if (!r.read_u32(gp) || gp > kMaxProvinceTermsPerOffer) return false;
    t.give_provinces.resize(gp);
    for (std::uint32_t i = 0; i < gp; ++i) {
        if (!r.read_u16(t.give_provinces[i])) return false;
    }
    if (!r.read_u32(rp) || rp > kMaxProvinceTermsPerOffer) return false;
    t.receive_provinces.resize(rp);
    for (std::uint32_t i = 0; i < rp; ++i) {
        if (!r.read_u16(t.receive_provinces[i])) return false;
    }
    std::uint8_t nst = 0;
    if (!r.read_bool(t.has_state_change) || !r.read_u8(nst) ||
        !r.read_bool(t.grant_rop_from_to) || !r.read_bool(t.grant_rop_to_from) ||
        !r.read_bool(t.grant_vision_from_to) || !r.read_bool(t.grant_vision_to_from) ||
        !r.read_bool(t.grant_intel_from_to) || !r.read_bool(t.grant_intel_to_from) ||
        !r.read_bool(t.lift_embargo_from_to) || !r.read_bool(t.lift_embargo_to_from) ||
        !r.read_bool(t.ban_embargo) || !r.read_i64(t.duration_seconds)) {
        return false;
    }
    t.new_state = (nst < kDiplomaticStateCount)
        ? static_cast<DiplomaticState>(nst) : DiplomaticState::Neutral;
    return true;
}

} // namespace

void DiplomaticSystem::reset() noexcept {
    nation_count_ = 0;
    world_ = nullptr;
    world_mut_ = nullptr;
    sim_ = nullptr;
    econ_ = nullptr;
    province_transfer_fn_ = nullptr;
    province_transfer_ctx_ = nullptr;
    proposals_.clear();
    active_treaties_.clear();
    next_proposal_id_ = 1U;
    next_treaty_id_ = 1U;
    next_agreement_id_ = 1U;
    history_head_ = 0;
    history_count_ = 0;
    for (std::size_t i = 0; i < kDiplomaticHistoryCapacity; ++i) {
        history_[i] = AgreementHistoryRecord{};
    }
    log_head_ = 0;
    log_count_ = 0;
    for (std::size_t i = 0; i < kDiplomaticLogCapacity; ++i) {
        log_[i] = DiplomaticEventRecord{};
    }
    for (std::size_t i = 0; i < kMaxAINations; ++i) {
        popularity_[i] = 60;
        nation_names_[i].clear();
        political_meta_[i] = NationPoliticalMeta{};
        for (std::size_t j = 0; j < kMaxAINations; ++j) {
            matrix_[i][j] = DiplomaticRelation{};
        }
    }
}

void DiplomaticSystem::initialize(
    const world::WorldMap& world,
    simulation::SimulationManager& sim,
    const AIConfig& config) noexcept {
    reset();
    world_ = &world;
    sim_ = &sim;
    config_ = config;
    nation_count_ = std::min(world.nations.size(), kMaxAINations);

    for (std::size_t i = 0; i < nation_count_; ++i) {
        nation_names_[i] = world.nations[i].name.empty() ? "Nación" : world.nations[i].name;
        popularity_[i] = 62;
        political_meta_[i] = NationPoliticalMeta{};
    }

    refresh_borders_and_proposals(world, sim.current_time());
}

std::int32_t DiplomaticSystem::find_nation_by_name_fragment(const char* fragment) const noexcept {
    if (fragment == nullptr || fragment[0] == '\0') return -1;
    const std::string needle = to_lower_ascii(std::string(fragment));
    for (std::size_t i = 0; i < nation_count_; ++i) {
        if (to_lower_ascii(nation_names_[i]).find(needle) != std::string::npos) {
            return static_cast<std::int32_t>(i);
        }
    }
    return -1;
}

bool DiplomaticSystem::apply_historical_1908_diplomacy() noexcept {
    const std::int32_t de = find_nation_by_name_fragment("alem");
    std::int32_t ah = find_nation_by_name_fragment("austro");
    if (ah < 0) ah = find_nation_by_name_fragment("austria");
    std::int32_t ru = find_nation_by_name_fragment("ruso");
    if (ru < 0) ru = find_nation_by_name_fragment("rusia");
    const std::int32_t ot = find_nation_by_name_fragment("otomano");
    const std::int32_t fr = find_nation_by_name_fragment("franc");
    const std::int32_t uk = find_nation_by_name_fragment("reino unido");
    const std::int32_t it = find_nation_by_name_fragment("italia");
    if (de < 0 || ah < 0 || ru < 0 || ot < 0 || fr < 0 || uk < 0 || it < 0) {
        return false;
    }

    const simulation::WorldTime now = (sim_ != nullptr) ? sim_->current_time() : 0;

    auto link_dependent = [&](const char* frag, std::int32_t suzerain_idx,
                              PoliticalStatus1908 status,
                              bool grant_rop_to_suzerain,
                              bool grant_vision_both,
                              bool grant_intel_to_suzerain,
                              bool restrict_war,
                              bool restrict_cession,
                              std::int32_t init_op,
                              std::int32_t init_trust) {
        const std::int32_t idx = find_nation_by_name_fragment(frag);
        if (idx < 0 || suzerain_idx < 0 || idx == suzerain_idx) return;
        const auto dep = static_cast<std::uint8_t>(idx);
        const auto suz = static_cast<std::uint8_t>(suzerain_idx);
        NationPoliticalMeta meta;
        meta.status = status;
        meta.suzerain_nation = suz;
        meta.restricted_offensive_war = restrict_war;
        meta.restricted_independent_cession = restrict_cession;
        political_meta_[dep] = meta;

        DiplomaticRelation& ds = matrix_[dep][suz];
        DiplomaticRelation& sd = matrix_[suz][dep];
        ds.opinion = clamp_i32(init_op, -100, 100);
        sd.opinion = clamp_i32(init_op, -100, 100);
        ds.trust = clamp_i32(init_trust, 0, 100);
        sd.trust = clamp_i32(init_trust, 0, 100);
        ds.last_change_time = now;
        sd.last_change_time = now;

        if (grant_rop_to_suzerain) {
            ds.grants_right_of_passage = true;
            ds.rop_until = 0;
        }
        if (grant_vision_both) {
            ds.grants_shared_vision = true;
            sd.grants_shared_vision = true;
            ds.vision_until = 0;
            sd.vision_until = 0;
        } else {
            ds.grants_shared_vision = true;
            ds.vision_until = 0;
        }
        if (grant_intel_to_suzerain) {
            ds.grants_shared_intel = true;
            ds.intel_until = 0;
        }
    };

    // Estatus soberanos históricos de enero de 1908 (Imperio, Monarquía, República).
    auto set_sov = [&](const char* frag, PoliticalStatus1908 st) {
        const std::int32_t idx = find_nation_by_name_fragment(frag);
        if (idx >= 0) {
            political_meta_[static_cast<std::size_t>(idx)].status = st;
        }
    };
    set_sov("alem",    PoliticalStatus1908::Empire);
    set_sov("austro",  PoliticalStatus1908::Empire);
    set_sov("austria", PoliticalStatus1908::Empire);
    set_sov("ruso",    PoliticalStatus1908::Empire);
    set_sov("rusia",   PoliticalStatus1908::Empire);
    set_sov("otomano", PoliticalStatus1908::Empire);
    set_sov("franc",  PoliticalStatus1908::Republic);
    set_sov("suiza",  PoliticalStatus1908::Republic);
    set_sov("reino unido", PoliticalStatus1908::Monarchy);
    set_sov("italia", PoliticalStatus1908::Monarchy);
    set_sov("espa",   PoliticalStatus1908::Monarchy);
    set_sov("portugal", PoliticalStatus1908::Monarchy);
    set_sov("lgica",  PoliticalStatus1908::Monarchy);
    set_sov("ses bajos", PoliticalStatus1908::Monarchy);
    set_sov("luxemburgo", PoliticalStatus1908::Monarchy);
    set_sov("dinamarca", PoliticalStatus1908::Monarchy);
    set_sov("noruega", PoliticalStatus1908::Monarchy);
    set_sov("suecia", PoliticalStatus1908::Monarchy);
    set_sov("serbia",   PoliticalStatus1908::Monarchy);
    set_sov("ruman",    PoliticalStatus1908::Monarchy);
    set_sov("montenegro", PoliticalStatus1908::Monarchy);
    set_sov("grecia",   PoliticalStatus1908::Monarchy);
    set_sov("marruecos", PoliticalStatus1908::Monarchy);

    // Relaciones coloniales, de protectorado, ocupación, vasallaje y autonomía (enero 1908).
    // Mantiene cada entidad y su economía completamente independientes.
    link_dependent("finlandia", ru, PoliticalStatus1908::GrandDuchy, true, true, true, true, true, 30, 68);
    link_dependent("bulgaria", ot, PoliticalStatus1908::Vassal, false, false, false, false, true, -12, 42);
    link_dependent("bosnia", ah, PoliticalStatus1908::Occupied, true, true, true, true, true, 12, 54);
    link_dependent("argelia", fr, PoliticalStatus1908::Colony, true, true, true, true, true, 38, 74);
    link_dependent("nez", fr, PoliticalStatus1908::Protectorate, true, true, true, true, true, 32, 70);
    link_dependent("egipto", uk, PoliticalStatus1908::Occupied, true, true, true, true, true, 22, 62);
    link_dependent("chipre", uk, PoliticalStatus1908::Occupied, true, true, true, true, true, 26, 66);
    link_dependent("creta", ot, PoliticalStatus1908::AutonomousState, false, false, true, true, true, -5, 45);
    link_dependent("malta", uk, PoliticalStatus1908::Colony, true, true, true, true, true, 40, 76);

    // Alineamientos históricos de enero de 1908 (sin forzar guerras inmediatas).
    auto warm = [&](std::int32_t a, std::int32_t b, DiplomaticState st, std::int32_t op, std::int32_t tr) {
        if (a < 0 || b < 0 || a == b) return;
        set_relation_direct(static_cast<std::uint8_t>(a), static_cast<std::uint8_t>(b), st, op, tr);
    };
    warm(de, ah, DiplomaticState::NonAggression, 52, 82);
    warm(de, it, DiplomaticState::NonAggression, 18, 56);
    warm(ah, it, DiplomaticState::Neutral, -14, 44);
    warm(fr, ru, DiplomaticState::NonAggression, 44, 78);
    warm(fr, uk, DiplomaticState::NonAggression, 40, 74);
    warm(uk, ru, DiplomaticState::Neutral, 22, 62);
    warm(de, fr, DiplomaticState::Neutral, -38, 30);
    warm(de, uk, DiplomaticState::Neutral, -22, 42);
    warm(de, ru, DiplomaticState::Neutral, -24, 40);
    warm(ah, ru, DiplomaticState::Neutral, -30, 35);
    warm(ot, ru, DiplomaticState::Neutral, -32, 34);
    warm(it, ot, DiplomaticState::Neutral, -22, 38);
    warm(fr, it, DiplomaticState::Neutral, -8, 48);

    const std::int32_t rs = find_nation_by_name_fragment("serbia");
    const std::int32_t gr = find_nation_by_name_fragment("grecia");
    const std::int32_t bg = find_nation_by_name_fragment("bulgaria");
    const std::int32_t ro = find_nation_by_name_fragment("ruman");
    if (rs >= 0) warm(ah, rs, DiplomaticState::Neutral, -42, 25);
    if (rs >= 0 && ru >= 0) warm(rs, ru, DiplomaticState::NonAggression, 38, 72);
    if (gr >= 0) warm(ot, gr, DiplomaticState::Neutral, -28, 32);
    if (bg >= 0) warm(ot, bg, DiplomaticState::Neutral, -26, 34);
    if (rs >= 0 && bg >= 0) warm(rs, bg, DiplomaticState::Neutral, -18, 40);
    if (gr >= 0 && bg >= 0) warm(gr, bg, DiplomaticState::Neutral, -14, 42);
    if (ro >= 0 && ah >= 0) warm(ro, ah, DiplomaticState::Neutral, -16, 44);

    record_event(now, static_cast<std::uint8_t>(de), static_cast<std::uint8_t>(fr),
                 DiplomaticState::Neutral, false,
                 "Situación diplomática histórica de enero de 1908 inicializada (%zu entidades)",
                 nation_count_);
    return true;
}

const std::string& DiplomaticSystem::nation_name(std::uint8_t nation_id) const noexcept {
    static const std::string kUnknown = "Nación";
    if (nation_id >= nation_count_) return kUnknown;
    return nation_names_[nation_id];
}

const NationPoliticalMeta& DiplomaticSystem::political_meta(std::uint8_t nation_id) const noexcept {
    static const NationPoliticalMeta kDefault{};
    if (nation_id >= nation_count_) return kDefault;
    return political_meta_[nation_id];
}

void DiplomaticSystem::set_political_meta(std::uint8_t nation_id, const NationPoliticalMeta& meta) noexcept {
    if (nation_id >= nation_count_) return;
    political_meta_[nation_id] = meta;
}

bool DiplomaticSystem::is_subordinate_status(PoliticalStatus1908 st) noexcept {
    switch (st) {
        case PoliticalStatus1908::Colony:
        case PoliticalStatus1908::Protectorate:
        case PoliticalStatus1908::Occupied:
        case PoliticalStatus1908::AutonomousState:
        case PoliticalStatus1908::TributaryPrincipality:
        case PoliticalStatus1908::GrandDuchy:
        case PoliticalStatus1908::Vassal:
            return true;
        case PoliticalStatus1908::Independent:
        case PoliticalStatus1908::Empire:
        case PoliticalStatus1908::Monarchy:
        case PoliticalStatus1908::Republic:
        default:
            return false;
    }
}

bool DiplomaticSystem::is_vassal_of(std::uint8_t subject, std::uint8_t suzerain) const noexcept {
    if (!valid_pair(subject, suzerain)) return false;
    const NationPoliticalMeta& meta = political_meta_[subject];
    return meta.suzerain_nation == suzerain && is_subordinate_status(meta.status);
}

bool DiplomaticSystem::is_clause_protected_by_other_treaty(
    std::uint32_t excluded_treaty_id,
    std::uint8_t grantor,
    std::uint8_t grantee,
    int clause_kind) const noexcept {
    for (const ActiveTreaty& t : active_treaties_) {
        if (t.status != TreatyStatus::Active || t.treaty_id == excluded_treaty_id) continue;
        if (t.nation_a == grantor && t.nation_b == grantee) {
            if (clause_kind == kClauseRop && t.rop_a_to_b) return true;
            if (clause_kind == kClauseVision && t.vision_a_to_b) return true;
            if (clause_kind == kClauseIntel && t.intel_a_to_b) return true;
        } else if (t.nation_b == grantor && t.nation_a == grantee) {
            if (clause_kind == kClauseRop && t.rop_b_to_a) return true;
            if (clause_kind == kClauseVision && t.vision_b_to_a) return true;
            if (clause_kind == kClauseIntel && t.intel_b_to_a) return true;
        }
    }
    return false;
}

void DiplomaticSystem::refresh_borders_and_proposals(
    const world::WorldMap& world,
    simulation::WorldTime now) noexcept {
    for (std::size_t i = 0; i < nation_count_; ++i) {
        for (std::size_t j = 0; j < nation_count_; ++j) {
            matrix_[i][j].shared_borders = 0;
        }
    }

    for (const world::Province& p : world.provinces) {
        if (p.nation_id >= nation_count_) continue;
        for (const world::ProvinceNeighbor& nb : p.neighbors) {
            if (nb.province_id >= world.provinces.size()) continue;
            const std::uint8_t other = world.provinces[nb.province_id].nation_id;
            if (other >= nation_count_ || other == p.nation_id) continue;
            matrix_[p.nation_id][other].shared_borders += 1U;
        }
    }

    for (std::size_t i = 0; i < nation_count_; ++i) {
        for (std::size_t j = i + 1U; j < nation_count_; ++j) {
            const std::uint32_t borders = matrix_[i][j].shared_borders;
            const std::int32_t friction = clamp_i32(static_cast<std::int32_t>(borders * 10U), 0, 65);
            matrix_[i][j].border_friction = friction;
            matrix_[j][i].border_friction = friction;
        }
    }

    // Expirar cláusulas unilaterales y embargos temporales.
    for (std::size_t i = 0; i < nation_count_; ++i) {
        for (std::size_t j = 0; j < nation_count_; ++j) {
            if (i == j) continue;
            DiplomaticRelation& rel = matrix_[i][j];
            const auto ni = static_cast<std::uint8_t>(i);
            const auto nj = static_cast<std::uint8_t>(j);
            if (rel.grants_right_of_passage && rel.rop_until > 0 && now >= rel.rop_until) {
                rel.grants_right_of_passage = false;
                rel.rop_until = 0;
                record_event(now, ni, nj, rel.state, false,
                             "Expira derecho de paso de %s hacia %s",
                             nation_names_[nj].c_str(), nation_names_[ni].c_str());
            }
            if (rel.grants_shared_vision && rel.vision_until > 0 && now >= rel.vision_until) {
                rel.grants_shared_vision = false;
                rel.vision_until = 0;
                record_event(now, ni, nj, rel.state, false,
                             "Expira visión compartida de %s hacia %s",
                             nation_names_[ni].c_str(), nation_names_[nj].c_str());
            }
            if (rel.grants_shared_intel && rel.intel_until > 0 && now >= rel.intel_until) {
                rel.grants_shared_intel = false;
                rel.intel_until = 0;
                record_event(now, ni, nj, rel.state, false,
                             "Expira inteligencia compartida de %s hacia %s",
                             nation_names_[ni].c_str(), nation_names_[nj].c_str());
            }
            if (rel.trade_embargo && rel.embargo_until > 0 && now >= rel.embargo_until) {
                rel.trade_embargo = false;
                rel.embargo_until = 0;
                record_event(now, ni, nj, rel.state, false,
                             "Expira embargo comercial de %s contra %s",
                             nation_names_[ni].c_str(), nation_names_[nj].c_str());
            }
        }
    }

    // Expirar / completar tratados con duración finita.
    for (ActiveTreaty& t : active_treaties_) {
        if (t.status != TreatyStatus::Active || t.expires_time <= 0 || now < t.expires_time) {
            continue;
        }
        t.status = TreatyStatus::Completed;
        const std::uint8_t a = t.nation_a;
        const std::uint8_t b = t.nation_b;
        if (!valid_pair(a, b)) continue;

        if (t.binds_state && matrix_[a][b].state == t.bound_state &&
            t.bound_state != DiplomaticState::War) {
            matrix_[a][b].state = DiplomaticState::Neutral;
            matrix_[b][a].state = DiplomaticState::Neutral;
            matrix_[a][b].last_change_time = now;
            matrix_[b][a].last_change_time = now;
        }
        if (t.rop_a_to_b && !is_clause_protected_by_other_treaty(t.treaty_id, a, b, kClauseRop)) {
            matrix_[a][b].grants_right_of_passage = false;
            matrix_[a][b].rop_until = 0;
        }
        if (t.rop_b_to_a && !is_clause_protected_by_other_treaty(t.treaty_id, b, a, kClauseRop)) {
            matrix_[b][a].grants_right_of_passage = false;
            matrix_[b][a].rop_until = 0;
        }
        if (t.vision_a_to_b && !is_clause_protected_by_other_treaty(t.treaty_id, a, b, kClauseVision)) {
            matrix_[a][b].grants_shared_vision = false;
            matrix_[a][b].vision_until = 0;
        }
        if (t.vision_b_to_a && !is_clause_protected_by_other_treaty(t.treaty_id, b, a, kClauseVision)) {
            matrix_[b][a].grants_shared_vision = false;
            matrix_[b][a].vision_until = 0;
        }
        if (t.intel_a_to_b && !is_clause_protected_by_other_treaty(t.treaty_id, a, b, kClauseIntel)) {
            matrix_[a][b].grants_shared_intel = false;
            matrix_[a][b].intel_until = 0;
        }
        if (t.intel_b_to_a && !is_clause_protected_by_other_treaty(t.treaty_id, b, a, kClauseIntel)) {
            matrix_[b][a].grants_shared_intel = false;
            matrix_[b][a].intel_until = 0;
        }

        matrix_[a][b].treaties_honored = static_cast<std::uint16_t>(matrix_[a][b].treaties_honored + 1U);
        matrix_[b][a].treaties_honored = static_cast<std::uint16_t>(matrix_[b][a].treaties_honored + 1U);
        adjust_opinion_and_trust(a, b, 4, 5);

        record_agreement_history(
            t.source_proposal_id, a, b, DiplomaticProposalKind::BilateralOffer,
            AgreementOutcome::Completed, world::kNoNation,
            t.signed_time, now, t.expires_time,
            std::string(t.conditions_summary), "Tratado cumplido al vencer",
            "finalizó en plazo sin incumplimientos");

        record_event(now, a, b, matrix_[a][b].state, false,
                     "Finaliza tratado #%u entre %s y %s (cumplido)",
                     t.treaty_id, nation_names_[a].c_str(), nation_names_[b].c_str());
    }

    // Expirar propuestas pendientes registrándolas en el historial completo.
    for (DiplomaticProposal& pr : proposals_) {
        if (!pr.active) continue;
        // Invalidar llamadas a las armas obsoletas si la guerra terminó o el aliado ya está dentro.
        if (pr.kind == DiplomaticProposalKind::CallToArms) {
            if (!valid_pair(pr.from_nation, pr.call_target_nation) ||
                !valid_pair(pr.to_nation, pr.call_target_nation) ||
                !is_at_war(pr.from_nation, pr.call_target_nation) ||
                is_at_war(pr.to_nation, pr.call_target_nation) ||
                is_at_war(pr.from_nation, pr.to_nation)) {
                pr.active = false;
                continue;
            }
        }
        if (now >= pr.expires_time) {
            pr.active = false;
            std::string fg, tg;
            describe_proposal(pr, fg, tg);
            record_agreement_history(
                pr.proposal_id, pr.from_nation, pr.to_nation, pr.kind,
                AgreementOutcome::Expired, pr.to_nation,
                pr.created_time, now, pr.expires_time, fg, tg,
                "sin respuesta antes del vencimiento");
            if (valid_pair(pr.from_nation, pr.to_nation)) {
                record_event(now, pr.from_nation, pr.to_nation,
                             matrix_[pr.from_nation][pr.to_nation].state, false,
                             "Expira propuesta #%u (%s) de %s a %s",
                             pr.proposal_id, proposal_kind_es(pr.kind),
                             nation_names_[pr.from_nation].c_str(),
                             nation_names_[pr.to_nation].c_str());
            }
        }
    }
    proposals_.erase(
        std::remove_if(proposals_.begin(), proposals_.end(),
                       [](const DiplomaticProposal& pr) { return !pr.active; }),
        proposals_.end());
}

const DiplomaticRelation& DiplomaticSystem::relation(std::uint8_t a, std::uint8_t b) const noexcept {
    static const DiplomaticRelation kSelf{};
    if (!valid_pair(a, b)) return kSelf;
    return matrix_[a][b];
}

DiplomaticRelation& DiplomaticSystem::relation_mut(std::uint8_t a, std::uint8_t b) noexcept {
    return matrix_[a][b];
}

std::int32_t DiplomaticSystem::global_popularity(std::uint8_t nation_id) const noexcept {
    if (nation_id >= nation_count_) return 50;
    return popularity_[nation_id];
}

void DiplomaticSystem::adjust_global_popularity(std::uint8_t nation_id, std::int32_t delta) noexcept {
    if (nation_id >= nation_count_) return;
    popularity_[nation_id] = clamp_i32(popularity_[nation_id] + delta, 0, 100);
}

void DiplomaticSystem::adjust_opinion_and_trust(
    std::uint8_t a,
    std::uint8_t b,
    std::int32_t opinion_delta,
    std::int32_t trust_delta) noexcept {
    if (!valid_pair(a, b)) return;
    DiplomaticRelation& ab = relation_mut(a, b);
    DiplomaticRelation& ba = relation_mut(b, a);
    ab.opinion = clamp_i32(ab.opinion + opinion_delta, -100, 100);
    ba.opinion = clamp_i32(ba.opinion + opinion_delta, -100, 100);
    ab.trust = clamp_i32(ab.trust + trust_delta, 0, 100);
    ba.trust = clamp_i32(ba.trust + trust_delta, 0, 100);
}

bool DiplomaticSystem::is_at_war(std::uint8_t a, std::uint8_t b) const noexcept {
    if (!valid_pair(a, b)) return false;
    return matrix_[a][b].state == DiplomaticState::War;
}

bool DiplomaticSystem::are_allied(std::uint8_t a, std::uint8_t b) const noexcept {
    if (!valid_pair(a, b)) return false;
    return matrix_[a][b].state == DiplomaticState::Alliance;
}

bool DiplomaticSystem::has_non_aggression(std::uint8_t a, std::uint8_t b) const noexcept {
    if (!valid_pair(a, b)) return false;
    const DiplomaticState st = matrix_[a][b].state;
    return st == DiplomaticState::NonAggression ||
           st == DiplomaticState::RightOfPassage ||
           st == DiplomaticState::Alliance;
}

bool DiplomaticSystem::can_transit(std::uint8_t mover, std::uint8_t owner) const noexcept {
    if (mover == owner) return true;
    if (!valid_pair(mover, owner)) return false;
    const DiplomaticState st = matrix_[mover][owner].state;
    if (st == DiplomaticState::War ||
        st == DiplomaticState::RightOfPassage ||
        st == DiplomaticState::Alliance) {
        return true;
    }
    // Concesión unilateral: `owner` concede paso a `mover`.
    return matrix_[owner][mover].grants_right_of_passage;
}

bool DiplomaticSystem::shares_vision(std::uint8_t viewer, std::uint8_t owner) const noexcept {
    if (viewer == owner) return true;
    if (!valid_pair(viewer, owner)) return false;
    if (matrix_[viewer][owner].state == DiplomaticState::Alliance) return true;
    // Concesión unilateral: `owner` comparte visión de mapa con `viewer`.
    return matrix_[owner][viewer].grants_shared_vision;
}

bool DiplomaticSystem::shares_intel(std::uint8_t viewer, std::uint8_t provider) const noexcept {
    if (viewer == provider) return true;
    if (!valid_pair(viewer, provider)) return false;
    if (matrix_[viewer][provider].state == DiplomaticState::Alliance) return true;
    // Concesión unilateral: `provider` comparte inteligencia con `viewer`.
    return matrix_[provider][viewer].grants_shared_intel;
}

bool DiplomaticSystem::has_unilateral_rop(std::uint8_t grantor, std::uint8_t grantee) const noexcept {
    if (!valid_pair(grantor, grantee)) return false;
    return matrix_[grantor][grantee].grants_right_of_passage;
}

bool DiplomaticSystem::has_unilateral_vision(std::uint8_t grantor, std::uint8_t grantee) const noexcept {
    if (!valid_pair(grantor, grantee)) return false;
    return matrix_[grantor][grantee].grants_shared_vision;
}

bool DiplomaticSystem::has_unilateral_intel(std::uint8_t grantor, std::uint8_t grantee) const noexcept {
    if (!valid_pair(grantor, grantee)) return false;
    return matrix_[grantor][grantee].grants_shared_intel;
}

bool DiplomaticSystem::is_embargoed_by(std::uint8_t source, std::uint8_t target) const noexcept {
    if (!valid_pair(source, target)) return false;
    return matrix_[source][target].trade_embargo;
}

bool DiplomaticSystem::is_embargoed(std::uint8_t a, std::uint8_t b) const noexcept {
    if (!valid_pair(a, b)) return false;
    return matrix_[a][b].trade_embargo || matrix_[b][a].trade_embargo;
}

bool DiplomaticSystem::is_on_cooldown(
    std::uint8_t a,
    std::uint8_t b,
    simulation::WorldTime now) const noexcept {
    if (!valid_pair(a, b)) return true;
    return now < matrix_[a][b].cooldown_until;
}

std::uint32_t DiplomaticSystem::count_active_wars(std::uint8_t nation_id) const noexcept {
    if (nation_id >= nation_count_) return 0U;
    std::uint32_t count = 0U;
    for (std::size_t j = 0; j < nation_count_; ++j) {
        if (j != nation_id && matrix_[nation_id][j].state == DiplomaticState::War) {
            ++count;
        }
    }
    return count;
}

std::uint32_t DiplomaticSystem::count_allies(std::uint8_t nation_id) const noexcept {
    if (nation_id >= nation_count_) return 0U;
    std::uint32_t count = 0U;
    for (std::size_t j = 0; j < nation_count_; ++j) {
        if (j != nation_id && matrix_[nation_id][j].state == DiplomaticState::Alliance) {
            ++count;
        }
    }
    return count;
}

bool DiplomaticSystem::share_common_enemy(std::uint8_t a, std::uint8_t b) const noexcept {
    if (!valid_pair(a, b)) return false;
    for (std::size_t k = 0; k < nation_count_; ++k) {
        if (k == a || k == b) continue;
        if (matrix_[a][k].state == DiplomaticState::War &&
            matrix_[b][k].state == DiplomaticState::War) {
            return true;
        }
    }
    return false;
}

void DiplomaticSystem::apply_breach_penalties(
    std::uint8_t breaker,
    std::uint8_t victim,
    std::int32_t op_pen,
    std::int32_t tr_pen,
    std::int32_t pop_pen,
    bool notify_third_parties) noexcept {
    if (!valid_pair(breaker, victim)) return;
    matrix_[breaker][victim].treaties_broken =
        static_cast<std::uint16_t>(matrix_[breaker][victim].treaties_broken + 1U);
    matrix_[victim][breaker].treaties_broken =
        static_cast<std::uint16_t>(matrix_[victim][breaker].treaties_broken + 1U);
    adjust_opinion_and_trust(breaker, victim, op_pen, tr_pen);
    adjust_global_popularity(breaker, pop_pen);
    if (notify_third_parties) {
        for (std::size_t k = 0; k < nation_count_; ++k) {
            if (k == breaker || k == victim) continue;
            adjust_opinion_and_trust(breaker, static_cast<std::uint8_t>(k), -10, -8);
        }
    }
}

void DiplomaticSystem::check_and_breach_treaties_for_clause(
    std::uint8_t actor,
    std::uint8_t partner,
    bool revoked_rop,
    bool revoked_vision,
    bool revoked_intel,
    bool imposed_embargo,
    bool declared_war,
    const char* reason_es) noexcept {
    const simulation::WorldTime now = (sim_ != nullptr) ? sim_->current_time() : 0;
    for (ActiveTreaty& t : active_treaties_) {
        if (t.status != TreatyStatus::Active) continue;
        const bool is_ab = (t.nation_a == actor && t.nation_b == partner);
        const bool is_ba = (t.nation_b == actor && t.nation_a == partner);
        if (!is_ab && !is_ba) continue;

        bool violates = false;
        if (declared_war && t.binds_state && is_treaty_state(t.bound_state)) violates = true;
        if (imposed_embargo && t.no_embargo) violates = true;
        if (revoked_rop && (is_ab ? t.rop_a_to_b : t.rop_b_to_a)) violates = true;
        if (revoked_vision && (is_ab ? t.vision_a_to_b : t.vision_b_to_a)) violates = true;
        if (revoked_intel && (is_ab ? t.intel_a_to_b : t.intel_b_to_a)) violates = true;

        if (!violates) continue;
        t.status = TreatyStatus::Breached;
        t.breached_by = actor;
        if (!declared_war) {
            apply_breach_penalties(actor, partner, -22, -26, -12, true);
        }
        record_agreement_history(
            t.source_proposal_id, t.nation_a, t.nation_b, DiplomaticProposalKind::BilateralOffer,
            AgreementOutcome::Breached, actor,
            t.signed_time, now, t.expires_time,
            std::string(t.conditions_summary),
            std::string("Incumplido por ") + nation_names_[actor],
            (reason_es && reason_es[0]) ? reason_es : "violación de cláusula vigente");
        record_event(now, actor, partner, matrix_[actor][partner].state, true,
                     "%s incumple tratado #%u con %s (%s)",
                     nation_names_[actor].c_str(), t.treaty_id,
                     nation_names_[partner].c_str(),
                     (reason_es && reason_es[0]) ? reason_es : "cláusula violada");
    }
}

bool DiplomaticSystem::set_right_of_passage(
    std::uint8_t grantor,
    std::uint8_t grantee,
    bool active,
    std::int64_t duration_seconds,
    const char* reason_es) noexcept {
    if (!valid_pair(grantor, grantee)) return false;
    const simulation::WorldTime now = (sim_ != nullptr) ? sim_->current_time() : 0;
    DiplomaticRelation& rel = matrix_[grantor][grantee];
    if (active && rel.state == DiplomaticState::War) return false;
    const bool was_active = rel.grants_right_of_passage;
    rel.grants_right_of_passage = active;
    rel.rop_until = (active && duration_seconds > 0) ? (now + duration_seconds) : 0;
    rel.last_change_time = now;

    if (active && !was_active) {
        adjust_opinion_and_trust(grantor, grantee, 6, 4);
    } else if (!active && was_active) {
        check_and_breach_treaties_for_clause(
            grantor, grantee, true, false, false, false, false,
            (reason_es && reason_es[0]) ? reason_es : "revocación unilateral de paso");
        adjust_opinion_and_trust(grantor, grantee, -8, -4);
    }

    record_event(now, grantor, grantee, rel.state, false,
                 "%s %s derecho de paso unilateral a %s (%s)",
                 nation_names_[grantor].c_str(),
                 active ? "concede" : "revoca",
                 nation_names_[grantee].c_str(),
                 (reason_es && reason_es[0]) ? reason_es : "orden diplomática");
    return true;
}

bool DiplomaticSystem::set_shared_vision(
    std::uint8_t grantor,
    std::uint8_t grantee,
    bool active,
    std::int64_t duration_seconds,
    const char* reason_es) noexcept {
    if (!valid_pair(grantor, grantee)) return false;
    const simulation::WorldTime now = (sim_ != nullptr) ? sim_->current_time() : 0;
    DiplomaticRelation& rel = matrix_[grantor][grantee];
    if (active && rel.state == DiplomaticState::War) return false;
    const bool was_active = rel.grants_shared_vision;
    rel.grants_shared_vision = active;
    rel.vision_until = (active && duration_seconds > 0) ? (now + duration_seconds) : 0;
    rel.last_change_time = now;

    if (active && !was_active) {
        adjust_opinion_and_trust(grantor, grantee, 8, 6);
    } else if (!active && was_active) {
        check_and_breach_treaties_for_clause(
            grantor, grantee, false, true, false, false, false,
            (reason_es && reason_es[0]) ? reason_es : "revocación unilateral de visión");
        adjust_opinion_and_trust(grantor, grantee, -6, -4);
    }

    record_event(now, grantor, grantee, rel.state, false,
                 "%s %s visión de mapa unilateral con %s (%s)",
                 nation_names_[grantor].c_str(),
                 active ? "comparte" : "cancela",
                 nation_names_[grantee].c_str(),
                 (reason_es && reason_es[0]) ? reason_es : "orden diplomática");
    return true;
}

bool DiplomaticSystem::set_shared_intel(
    std::uint8_t grantor,
    std::uint8_t grantee,
    bool active,
    std::int64_t duration_seconds,
    const char* reason_es) noexcept {
    if (!valid_pair(grantor, grantee)) return false;
    const simulation::WorldTime now = (sim_ != nullptr) ? sim_->current_time() : 0;
    DiplomaticRelation& rel = matrix_[grantor][grantee];
    if (active && rel.state == DiplomaticState::War) return false;
    const bool was_active = rel.grants_shared_intel;
    rel.grants_shared_intel = active;
    rel.intel_until = (active && duration_seconds > 0) ? (now + duration_seconds) : 0;
    rel.last_change_time = now;

    if (active && !was_active) {
        adjust_opinion_and_trust(grantor, grantee, 8, 8);
    } else if (!active && was_active) {
        check_and_breach_treaties_for_clause(
            grantor, grantee, false, false, true, false, false,
            (reason_es && reason_es[0]) ? reason_es : "revocación de inteligencia compartida");
        adjust_opinion_and_trust(grantor, grantee, -6, -6);
    }

    record_event(now, grantor, grantee, rel.state, false,
                 "%s %s inteligencia compartida con %s (%s)",
                 nation_names_[grantor].c_str(),
                 active ? "activa" : "cierra",
                 nation_names_[grantee].c_str(),
                 (reason_es && reason_es[0]) ? reason_es : "orden diplomática");
    return true;
}

bool DiplomaticSystem::set_trade_embargo(
    std::uint8_t source,
    std::uint8_t target,
    bool active,
    std::int64_t duration_seconds,
    const char* reason_es) noexcept {
    if (!valid_pair(source, target)) return false;
    const simulation::WorldTime now = (sim_ != nullptr) ? sim_->current_time() : 0;
    DiplomaticRelation& rel = matrix_[source][target];
    const bool was_active = rel.trade_embargo;
    rel.trade_embargo = active;
    rel.embargo_until = (active && duration_seconds > 0) ? (now + duration_seconds) : 0;
    rel.last_change_time = now;

    if (active && !was_active) {
        check_and_breach_treaties_for_clause(
            source, target, false, false, false, true, false,
            (reason_es && reason_es[0]) ? reason_es : "imposición de embargo comercial");
        adjust_opinion_and_trust(source, target, -18, -10);
        adjust_global_popularity(source, -2);
    } else if (!active && was_active) {
        adjust_opinion_and_trust(source, target, 10, 4);
    }

    record_event(now, source, target, rel.state, active && !was_active,
                 "%s %s embargo comercial contra %s (%s)",
                 nation_names_[source].c_str(),
                 active ? "impone" : "levanta",
                 nation_names_[target].c_str(),
                 (reason_es && reason_es[0]) ? reason_es : "política comercial");
    return true;
}

bool DiplomaticSystem::declare_war(
    std::uint8_t aggressor,
    std::uint8_t target,
    bool formal_declaration,
    const char* reason_es) noexcept {
    if (!valid_pair(aggressor, target) || sim_ == nullptr) return false;
    if (matrix_[aggressor][target].state == DiplomaticState::War) return false;
    // Territorios dependientes con guerra ofensiva restringida no atacan a terceros sin autorización
    // (solo pueden sublevarse contra su propia metrópoli o seguir obligaciones militares).
    const bool is_obligation = (reason_es != nullptr &&
                                std::string(reason_es).find("obligación militar") != std::string::npos);
    if (political_meta_[aggressor].restricted_offensive_war &&
        political_meta_[aggressor].suzerain_nation != target &&
        !is_obligation) {
        return false;
    }

    const simulation::WorldTime now = sim_->current_time();
    const DiplomaticState prev = matrix_[aggressor][target].state;
    const bool broke_treaty = (prev == DiplomaticState::Alliance ||
                               prev == DiplomaticState::RightOfPassage ||
                               prev == DiplomaticState::NonAggression);
    const bool betrayal = broke_treaty || !formal_declaration;

    DiplomaticRelation& ab = relation_mut(aggressor, target);
    DiplomaticRelation& ba = relation_mut(target, aggressor);
    ab.state = DiplomaticState::War;
    ba.state = DiplomaticState::War;
    ab.grants_right_of_passage = false;
    ba.grants_right_of_passage = false;
    ab.grants_shared_vision = false;
    ba.grants_shared_vision = false;
    ab.grants_shared_intel = false;
    ba.grants_shared_intel = false;
    ab.rop_until = ba.rop_until = 0;
    ab.vision_until = ba.vision_until = 0;
    ab.intel_until = ba.intel_until = 0;
    ab.wars_fought = static_cast<std::uint16_t>(ab.wars_fought + 1U);
    ba.wars_fought = static_cast<std::uint16_t>(ba.wars_fought + 1U);
    ab.last_change_time = now;
    ba.last_change_time = now;
    ab.cooldown_until = now + config_.diplomacy_cooldown_seconds;
    ba.cooldown_until = now + config_.diplomacy_cooldown_seconds;
    ab.last_war_was_surprise = !formal_declaration;
    ba.last_war_was_surprise = !formal_declaration;
    ab.initiated_war = true;
    ba.initiated_war = false;

    std::int32_t op_pen = -55;
    std::int32_t tr_pen = -25;
    std::int32_t pop_pen = -6;
    if (broke_treaty) {
        ab.treaties_broken = static_cast<std::uint16_t>(ab.treaties_broken + 1U);
        ba.treaties_broken = static_cast<std::uint16_t>(ba.treaties_broken + 1U);
        op_pen -= 25;
        tr_pen -= 35;
        pop_pen -= 18;
    }
    if (!formal_declaration) {
        pop_pen -= 20;
        tr_pen -= 20;
    }
    adjust_opinion_and_trust(aggressor, target, op_pen, tr_pen);
    adjust_global_popularity(aggressor, pop_pen);

    // Incumplimientos de tratados activos registrados entre ambas partes.
    check_and_breach_treaties_for_clause(
        aggressor, target, false, false, false, false, true,
        (reason_es && reason_es[0]) ? reason_es : "declaración de guerra");

    // Otras naciones penalizan traiciones y ataques sorpresa (doctrina diplomática).
    if (betrayal) {
        for (std::size_t k = 0; k < nation_count_; ++k) {
            if (k == aggressor || k == target) continue;
            adjust_opinion_and_trust(aggressor, static_cast<std::uint8_t>(k), -14, -12);
        }
    }

    // Cancelar propuestas pendientes entre ambos países y guardarlas en historial.
    for (DiplomaticProposal& pr : proposals_) {
        if (!pr.active) continue;
        if ((pr.from_nation == aggressor && pr.to_nation == target) ||
            (pr.from_nation == target && pr.to_nation == aggressor)) {
            pr.active = false;
            std::string fg, tg;
            describe_proposal(pr, fg, tg);
            record_agreement_history(
                pr.proposal_id, pr.from_nation, pr.to_nation, pr.kind,
                AgreementOutcome::Expired, aggressor,
                pr.created_time, now, pr.expires_time, fg, tg,
                "anulada por estallido de guerra");
        }
    }

    record_event(now, aggressor, target, DiplomaticState::War, betrayal,
                 "%s declara la guerra %s a %s (%s)",
                 nation_names_[aggressor].c_str(),
                 formal_declaration ? "formal" : "sorpresa",
                 nation_names_[target].c_str(),
                 (reason_es && reason_es[0]) ? reason_es : "intereses estratégicos");
    return true;
}

bool DiplomaticSystem::propose_agreement(
    std::uint8_t from,
    std::uint8_t to,
    DiplomaticProposalKind kind,
    const char* reason_es,
    std::uint32_t* out_proposal_id) noexcept {
    if (!valid_pair(from, to) || sim_ == nullptr) return false;
    if (kind == DiplomaticProposalKind::CallToArms) return false;
    if ((is_vassal_of(from, to) || is_vassal_of(to, from)) &&
        kind != DiplomaticProposalKind::Peace &&
        kind != DiplomaticProposalKind::Ceasefire) {
        return false;
    }
    const simulation::WorldTime now = sim_->current_time();

    // Evitar duplicados pendientes del mismo par y tipo simple.
    for (const DiplomaticProposal& existing : proposals_) {
        if (existing.active && !existing.has_explicit_terms &&
            existing.from_nation == from && existing.to_nation == to &&
            existing.kind == kind) {
            if (out_proposal_id) *out_proposal_id = existing.proposal_id;
            return true;
        }
    }

    DiplomaticProposal pr;
    pr.proposal_id = next_proposal_id_++;
    pr.from_nation = from;
    pr.to_nation = to;
    pr.kind = kind;
    pr.created_time = now;
    pr.expires_time = now + 3 * simulation::kSecondsPerDay;
    pr.active = true;
    pr.has_explicit_terms = false;
    std::snprintf(pr.reason, sizeof(pr.reason), "%s",
                  (reason_es && reason_es[0]) ? reason_es : "interés mutuo");
    proposals_.push_back(pr);
    if (out_proposal_id) *out_proposal_id = pr.proposal_id;
    return true;
}

bool DiplomaticSystem::propose_call_to_arms(
    std::uint8_t requester,
    std::uint8_t ally,
    std::uint8_t enemy_nation,
    bool is_defensive,
    const char* reason_es,
    std::uint32_t* out_proposal_id) noexcept {
    if (!valid_pair(requester, ally) || !valid_pair(requester, enemy_nation) ||
        !valid_pair(ally, enemy_nation) || sim_ == nullptr) {
        return false;
    }
    if (!is_at_war(requester, enemy_nation)) return false;
    if (is_at_war(ally, enemy_nation) || is_at_war(requester, ally)) return false;
    const auto& rel_ra = matrix_[requester][ally];
    const bool eligible_bond = (rel_ra.state == DiplomaticState::Alliance ||
                                rel_ra.state == DiplomaticState::RightOfPassage ||
                                rel_ra.state == DiplomaticState::NonAggression ||
                                rel_ra.opinion >= 20);
    if (!eligible_bond) return false;
    if (political_meta_[ally].restricted_offensive_war &&
        !is_defensive &&
        political_meta_[ally].suzerain_nation != requester) {
        return false;
    }

    for (const DiplomaticProposal& existing : proposals_) {
        if (existing.active &&
            existing.kind == DiplomaticProposalKind::CallToArms &&
            existing.from_nation == requester &&
            existing.to_nation == ally &&
            existing.call_target_nation == enemy_nation) {
            if (out_proposal_id) *out_proposal_id = existing.proposal_id;
            return true;
        }
    }

    const simulation::WorldTime now = sim_->current_time();
    DiplomaticProposal pr;
    pr.proposal_id = next_proposal_id_++;
    pr.from_nation = requester;
    pr.to_nation = ally;
    pr.kind = DiplomaticProposalKind::CallToArms;
    pr.created_time = now;
    pr.expires_time = now + 2 * simulation::kSecondsPerDay;
    pr.active = true;
    pr.has_explicit_terms = false;
    pr.call_target_nation = enemy_nation;
    pr.call_is_defensive = is_defensive;
    std::snprintf(pr.reason, sizeof(pr.reason), "%s",
                  (reason_es && reason_es[0])
                      ? reason_es
                      : (is_defensive ? "ayuda defensiva ante agresión" : "apoyo en campaña ofensiva"));
    proposals_.push_back(pr);
    if (out_proposal_id) *out_proposal_id = pr.proposal_id;

    record_event(now, requester, ally, rel_ra.state, false,
                 "%s envía llamada a las armas a %s contra %s (%s)",
                 nation_names_[requester].c_str(),
                 nation_names_[ally].c_str(),
                 nation_names_[enemy_nation].c_str(),
                 is_defensive ? "defensiva" : "ofensiva");
    return true;
}

bool DiplomaticSystem::validate_offer_terms(
    std::uint8_t from,
    std::uint8_t to,
    const TradeOfferTerms& terms,
    std::string* out_error) const noexcept {
    auto fail = [&](const char* msg) {
        if (out_error != nullptr) *out_error = msg;
        return false;
    };

    if (!valid_pair(from, to)) return fail("Par de naciones inválido.");
    if (!terms.has_any_condition()) return fail("La oferta no contiene condiciones.");
    if (terms.duration_seconds < 0) return fail("Duración inválida.");
    if (terms.give_provinces.size() > kMaxProvinceTermsPerOffer ||
        terms.receive_provinces.size() > kMaxProvinceTermsPerOffer) {
        return fail("Demasiadas provincias en una sola oferta.");
    }

    for (std::size_t i = 0; i < economy::kResourceCount; ++i) {
        if (terms.give_resources[i] < 0 || terms.receive_resources[i] < 0) {
            return fail("Las cantidades de recursos/dinero no pueden ser negativas.");
        }
    }

    // Tratados con vasallos estrictamente unilaterales: el vasallo no recibe nada, solo envía.
    const char* kUnilateralVassalMsg =
        "Los tratados con vasallos son unilaterales: el vasallo no recibe nada, solo envía.";
    if (is_vassal_of(to, from)) {
        for (std::size_t i = 0; i < economy::kResourceCount; ++i) {
            if (terms.give_resources[i] > 0) return fail(kUnilateralVassalMsg);
        }
        if (!terms.give_provinces.empty() ||
            terms.grant_rop_from_to || terms.grant_vision_from_to ||
            terms.grant_intel_from_to || terms.lift_embargo_from_to) {
            return fail(kUnilateralVassalMsg);
        }
        if (terms.has_state_change &&
            terms.new_state != DiplomaticState::Neutral &&
            terms.new_state != DiplomaticState::Ceasefire) {
            return fail(kUnilateralVassalMsg);
        }
    } else if (is_vassal_of(from, to)) {
        for (std::size_t i = 0; i < economy::kResourceCount; ++i) {
            if (terms.receive_resources[i] > 0) return fail(kUnilateralVassalMsg);
        }
        if (!terms.receive_provinces.empty() ||
            terms.grant_rop_to_from || terms.grant_vision_to_from ||
            terms.grant_intel_to_from || terms.lift_embargo_to_from) {
            return fail(kUnilateralVassalMsg);
        }
        if (terms.has_state_change &&
            terms.new_state != DiplomaticState::Neutral &&
            terms.new_state != DiplomaticState::Ceasefire) {
            return fail(kUnilateralVassalMsg);
        }
    }

    // Validar fondos y reservas reales si EconomySystem está conectado.
    if (econ_ != nullptr) {
        if (!econ_->can_afford(from, terms.give_resources)) {
            return fail("La nación remitente no posee suficientes recursos o dinero.");
        }
        if (!econ_->can_afford(to, terms.receive_resources)) {
            return fail("La nación receptora no posee suficientes recursos o dinero.");
        }
    }

    // Validar titularidad provincial y restricciones históricas de cesión independiente.
    if (!terms.give_provinces.empty() || !terms.receive_provinces.empty()) {
        if (world_ == nullptr) return fail("Mapa mundial no disponible para transferir provincias.");

        std::size_t from_owned = 0;
        std::size_t to_owned = 0;
        for (const world::Province& p : world_->provinces) {
            if (p.nation_id == from) ++from_owned;
            else if (p.nation_id == to) ++to_owned;
        }

        if (political_meta_[from].restricted_independent_cession &&
            !terms.give_provinces.empty() &&
            political_meta_[from].suzerain_nation != to) {
            return fail("Un territorio dependiente en 1908 no puede ceder provincias sin vínculo soberano.");
        }
        if (political_meta_[to].restricted_independent_cession &&
            !terms.receive_provinces.empty() &&
            political_meta_[to].suzerain_nation != from) {
            return fail("Un territorio dependiente en 1908 no puede ceder provincias sin vínculo soberano.");
        }

        for (std::size_t i = 0; i < terms.give_provinces.size(); ++i) {
            const std::uint16_t pid = terms.give_provinces[i];
            if (pid >= world_->provinces.size() || world_->provinces[pid].nation_id != from) {
                return fail("Provincia ofrecida no pertenece al remitente.");
            }
            for (std::size_t j = i + 1U; j < terms.give_provinces.size(); ++j) {
                if (terms.give_provinces[j] == pid) return fail("Provincia duplicada en oferta.");
            }
            if (contains_u16(terms.receive_provinces, pid)) return fail("Provincia repetida en ambos lados.");
        }
        for (std::size_t i = 0; i < terms.receive_provinces.size(); ++i) {
            const std::uint16_t pid = terms.receive_provinces[i];
            if (pid >= world_->provinces.size() || world_->provinces[pid].nation_id != to) {
                return fail("Provincia solicitada no pertenece al receptor.");
            }
            for (std::size_t j = i + 1U; j < terms.receive_provinces.size(); ++j) {
                if (terms.receive_provinces[j] == pid) return fail("Provincia duplicada en solicitud.");
            }
        }
        if (terms.give_provinces.size() >= from_owned && terms.receive_provinces.empty()) {
            return fail("El remitente no puede quedarse sin provincias.");
        }
        if (terms.receive_provinces.size() >= to_owned && terms.give_provinces.empty()) {
            return fail("El receptor no puede quedarse sin provincias.");
        }
    }

    if (terms.has_state_change &&
        static_cast<std::size_t>(terms.new_state) >= kDiplomaticStateCount) {
        return fail("Estado diplomático inválido.");
    }
    if (terms.has_state_change && terms.new_state == DiplomaticState::War) {
        return fail("La guerra no se negocia como tratado bilateral.");
    }

    return true;
}

void DiplomaticSystem::describe_offer_terms(
    std::uint8_t from,
    std::uint8_t to,
    const TradeOfferTerms& terms,
    std::string& out_from_gives,
    std::string& out_to_gives) const {
    out_from_gives.clear();
    out_to_gives.clear();
    (void)from;
    (void)to;

    auto append_res = [&](std::string& dst, const std::array<std::int64_t, economy::kResourceCount>& arr) {
        for (std::size_t i = 0; i < economy::kResourceCount; ++i) {
            if (arr[i] <= 0) continue;
            const auto rid = static_cast<economy::ResourceId>(i);
            char buf[96];
            std::snprintf(buf, sizeof(buf), "%lld %s",
                          static_cast<long long>(arr[i]),
                          economy::resource_name_es(rid));
            append_clause(dst, buf);
        }
    };

    auto append_provs = [&](std::string& dst, const std::vector<std::uint16_t>& provs) {
        for (std::uint16_t pid : provs) {
            std::string pname;
            if (world_ != nullptr && pid < world_->provinces.size() && !world_->provinces[pid].name.empty()) {
                pname = world_->provinces[pid].name;
            } else {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "Prov #%u", static_cast<unsigned>(pid));
                pname = buf;
            }
            append_clause(dst, "Provincia: " + pname);
        }
    };

    append_res(out_from_gives, terms.give_resources);
    append_provs(out_from_gives, terms.give_provinces);
    if (terms.grant_rop_from_to) append_clause(out_from_gives, "Derecho de paso");
    if (terms.grant_vision_from_to) append_clause(out_from_gives, "Visión de mapa");
    if (terms.grant_intel_from_to) append_clause(out_from_gives, "Inteligencia compartida");
    if (terms.lift_embargo_from_to) append_clause(out_from_gives, "Levantar embargo");

    append_res(out_to_gives, terms.receive_resources);
    append_provs(out_to_gives, terms.receive_provinces);
    if (terms.grant_rop_to_from) append_clause(out_to_gives, "Derecho de paso");
    if (terms.grant_vision_to_from) append_clause(out_to_gives, "Visión de mapa");
    if (terms.grant_intel_to_from) append_clause(out_to_gives, "Inteligencia compartida");
    if (terms.lift_embargo_to_from) append_clause(out_to_gives, "Levantar embargo");

    if (terms.has_state_change) {
        const std::string st = std::string("Estado: ") + diplomatic_state_es(terms.new_state);
        append_clause(out_from_gives, st);
        append_clause(out_to_gives, st);
    }
    if (terms.ban_embargo) {
        append_clause(out_from_gives, "Sin embargo comercial");
        append_clause(out_to_gives, "Sin embargo comercial");
    }

    if (out_from_gives.empty()) out_from_gives = "Nada (concesión unilateral)";
    if (out_to_gives.empty()) out_to_gives = "Nada (concesión unilateral)";
}

void DiplomaticSystem::describe_proposal(
    const DiplomaticProposal& pr,
    std::string& out_from_gives,
    std::string& out_to_gives) const {
    if (pr.has_explicit_terms) {
        describe_offer_terms(pr.from_nation, pr.to_nation, pr.terms, out_from_gives, out_to_gives);
        return;
    }
    if (pr.kind == DiplomaticProposalKind::CallToArms) {
        out_from_gives = pr.call_is_defensive ? "Petición defensiva" : "Petición de campaña";
        out_to_gives = std::string("Declarar guerra a ") + nation_name(pr.call_target_nation);
        return;
    }
    const std::string label = proposal_kind_es(pr.kind);
    out_from_gives = label;
    out_to_gives = label;
}

bool DiplomaticSystem::propose_bilateral_offer(
    std::uint8_t from,
    std::uint8_t to,
    const TradeOfferTerms& terms,
    const char* reason_es,
    std::int64_t expiration_seconds,
    std::uint32_t* out_proposal_id,
    std::string* out_error) noexcept {
    if (sim_ == nullptr) {
        if (out_error) *out_error = "Simulación no inicializada.";
        return false;
    }
    if (!validate_offer_terms(from, to, terms, out_error)) {
        return false;
    }
    const simulation::WorldTime now = sim_->current_time();
    const std::int64_t exp_sec = (expiration_seconds > 0) ? expiration_seconds : (3 * simulation::kSecondsPerDay);

    DiplomaticProposal pr;
    pr.proposal_id = next_proposal_id_++;
    pr.from_nation = from;
    pr.to_nation = to;
    pr.kind = DiplomaticProposalKind::BilateralOffer;
    pr.created_time = now;
    pr.expires_time = now + exp_sec;
    pr.active = true;
    pr.has_explicit_terms = true;
    pr.terms = terms;
    std::snprintf(pr.reason, sizeof(pr.reason), "%s",
                  (reason_es && reason_es[0]) ? reason_es : "oferta bilateral");
    proposals_.push_back(pr);
    if (out_proposal_id) *out_proposal_id = pr.proposal_id;

    record_event(now, from, to, matrix_[from][to].state, false,
                 "%s envía oferta bilateral #%u a %s",
                 nation_names_[from].c_str(), pr.proposal_id, nation_names_[to].c_str());
    return true;
}

bool DiplomaticSystem::execute_province_transfer(
    std::uint16_t province_id,
    std::uint8_t from_nation,
    std::uint8_t to_nation,
    simulation::WorldTime now) noexcept {
    if (province_transfer_fn_ != nullptr) {
        return province_transfer_fn_(province_transfer_ctx_, province_id, from_nation, to_nation, now);
    }
    if (world_mut_ == nullptr || province_id >= world_mut_->provinces.size()) {
        return false;
    }
    world::Province& wp = world_mut_->provinces[province_id];
    if (wp.nation_id != from_nation) return false;
    if (from_nation < world_mut_->nations.size()) {
        auto& old_list = world_mut_->nations[from_nation].provinces;
        old_list.erase(std::remove(old_list.begin(), old_list.end(), province_id), old_list.end());
    }
    wp.nation_id = to_nation;
    if (to_nation < world_mut_->nations.size()) {
        world_mut_->nations[to_nation].provinces.push_back(province_id);
    }
    if (econ_ != nullptr) {
        econ_->transfer_province_owner(province_id, to_nation, now);
    }
    return true;
}

bool DiplomaticSystem::accept_proposal(std::uint32_t proposal_id, const char* note_es) noexcept {
    if (sim_ == nullptr || proposal_id == 0U) return false;
    const simulation::WorldTime now = sim_->current_time();
    for (DiplomaticProposal& pr : proposals_) {
        if (!pr.active || pr.proposal_id != proposal_id) continue;
        pr.active = false;
        const std::uint8_t a = pr.from_nation;
        const std::uint8_t b = pr.to_nation;
        if (!valid_pair(a, b)) return false;

        std::string from_gives, to_gives;
        describe_proposal(pr, from_gives, to_gives);

        if (pr.has_explicit_terms) {
            std::string err;
            if (!validate_offer_terms(a, b, pr.terms, &err)) {
                record_agreement_history(
                    pr.proposal_id, a, b, pr.kind, AgreementOutcome::FailedValidation, b,
                    pr.created_time, now, pr.expires_time, from_gives, to_gives, err.c_str());
                record_event(now, a, b, matrix_[a][b].state, false,
                             "Oferta #%u invalidada al aceptar: %s", pr.proposal_id, err.c_str());
                return false;
            }

            // 1. Transferencias atómicas de recursos y dinero (ambas partes ya validadas).
            if (econ_ != nullptr) {
                if (pr.terms.has_any_resource_transfer()) {
                    const bool spent_a = econ_->spend_resources(a, pr.terms.give_resources, now,
                                                                simulation::kInvalidEventId,
                                                                economy::TransactionKind::Trade);
                    const bool spent_b = econ_->spend_resources(b, pr.terms.receive_resources, now,
                                                                simulation::kInvalidEventId,
                                                                economy::TransactionKind::Trade);
                    if (!spent_a || !spent_b) {
                        if (spent_a) econ_->refund_resources(a, pr.terms.give_resources, now, economy::TransactionKind::Trade);
                        if (spent_b) econ_->refund_resources(b, pr.terms.receive_resources, now, economy::TransactionKind::Trade);
                        record_agreement_history(
                            pr.proposal_id, a, b, pr.kind, AgreementOutcome::FailedValidation, b,
                            pr.created_time, now, pr.expires_time, from_gives, to_gives,
                            "transferencia económica rechazada");
                        return false;
                    }
                    econ_->refund_resources(b, pr.terms.give_resources, now, economy::TransactionKind::Trade);
                    econ_->refund_resources(a, pr.terms.receive_resources, now, economy::TransactionKind::Trade);
                }
            }

            // 2. Transferencias territoriales (compra/venta/cesión de provincias).
            for (std::uint16_t pid : pr.terms.give_provinces) {
                if (!execute_province_transfer(pid, a, b, now)) {
                    record_agreement_history(
                        pr.proposal_id, a, b, pr.kind, AgreementOutcome::FailedValidation, b,
                        pr.created_time, now, pr.expires_time, from_gives, to_gives,
                        "falló cesión provincial");
                    return false;
                }
            }
            for (std::uint16_t pid : pr.terms.receive_provinces) {
                if (!execute_province_transfer(pid, b, a, now)) {
                    record_agreement_history(
                        pr.proposal_id, a, b, pr.kind, AgreementOutcome::FailedValidation, b,
                        pr.created_time, now, pr.expires_time, from_gives, to_gives,
                        "falló recepción provincial");
                    return false;
                }
            }

            // 3. Estado bilateral y cláusulas unilaterales/recíprocas con duración.
            DiplomaticRelation& ab = relation_mut(a, b);
            DiplomaticRelation& ba = relation_mut(b, a);
            const simulation::WorldTime clause_exp =
                (pr.terms.duration_seconds > 0) ? (now + pr.terms.duration_seconds) : 0;

            std::int32_t op_gain = 10;
            std::int32_t tr_gain = 8;
            if (pr.terms.has_state_change) {
                ab.state = pr.terms.new_state;
                ba.state = pr.terms.new_state;
                switch (pr.terms.new_state) {
                    case DiplomaticState::Alliance:       op_gain = 28; tr_gain = 20; break;
                    case DiplomaticState::RightOfPassage: op_gain = 20; tr_gain = 14; break;
                    case DiplomaticState::NonAggression:  op_gain = 16; tr_gain = 12; break;
                    case DiplomaticState::Ceasefire:      op_gain = 12; tr_gain = 6;  break;
                    case DiplomaticState::Neutral:        op_gain = 22; tr_gain = 10; break;
                    case DiplomaticState::War:            break;
                }
            }
            if (pr.terms.grant_rop_from_to) { ab.grants_right_of_passage = true; ab.rop_until = clause_exp; }
            if (pr.terms.grant_rop_to_from) { ba.grants_right_of_passage = true; ba.rop_until = clause_exp; }
            if (pr.terms.grant_vision_from_to) { ab.grants_shared_vision = true; ab.vision_until = clause_exp; }
            if (pr.terms.grant_vision_to_from) { ba.grants_shared_vision = true; ba.vision_until = clause_exp; }
            if (pr.terms.grant_intel_from_to) { ab.grants_shared_intel = true; ab.intel_until = clause_exp; }
            if (pr.terms.grant_intel_to_from) { ba.grants_shared_intel = true; ba.intel_until = clause_exp; }
            if (pr.terms.lift_embargo_from_to || pr.terms.ban_embargo) { ab.trade_embargo = false; ab.embargo_until = 0; }
            if (pr.terms.lift_embargo_to_from || pr.terms.ban_embargo) { ba.trade_embargo = false; ba.embargo_until = 0; }

            ab.treaties_honored = static_cast<std::uint16_t>(ab.treaties_honored + 1U);
            ba.treaties_honored = static_cast<std::uint16_t>(ba.treaties_honored + 1U);
            ab.last_change_time = now;
            ba.last_change_time = now;
            ab.cooldown_until = now + config_.diplomacy_cooldown_seconds;
            ba.cooldown_until = now + config_.diplomacy_cooldown_seconds;
            adjust_opinion_and_trust(a, b, op_gain, tr_gain);
            adjust_global_popularity(a, 3);
            adjust_global_popularity(b, 3);

            // 4. Registrar tratado vigente si contiene cláusulas duraderas.
            if (pr.terms.has_treaty_clauses()) {
                if (active_treaties_.size() >= kMaxActiveTreaties) {
                    active_treaties_.erase(
                        std::remove_if(active_treaties_.begin(), active_treaties_.end(),
                                       [](const ActiveTreaty& t) { return t.status != TreatyStatus::Active; }),
                        active_treaties_.end());
                }
                ActiveTreaty t;
                t.treaty_id = next_treaty_id_++;
                t.source_proposal_id = pr.proposal_id;
                t.nation_a = a;
                t.nation_b = b;
                t.binds_state = pr.terms.has_state_change && is_treaty_state(pr.terms.new_state);
                t.bound_state = pr.terms.new_state;
                t.rop_a_to_b = pr.terms.grant_rop_from_to;
                t.rop_b_to_a = pr.terms.grant_rop_to_from;
                t.vision_a_to_b = pr.terms.grant_vision_from_to;
                t.vision_b_to_a = pr.terms.grant_vision_to_from;
                t.intel_a_to_b = pr.terms.grant_intel_from_to;
                t.intel_b_to_a = pr.terms.grant_intel_to_from;
                t.no_embargo = pr.terms.ban_embargo;
                t.signed_time = now;
                t.expires_time = clause_exp;
                t.status = TreatyStatus::Active;
                std::snprintf(t.conditions_summary, sizeof(t.conditions_summary),
                              "%s | %s", from_gives.c_str(), to_gives.c_str());
                active_treaties_.push_back(t);
            }

            if (world_ != nullptr && (!pr.terms.give_provinces.empty() || !pr.terms.receive_provinces.empty())) {
                refresh_borders_and_proposals(*world_, now);
            }

            record_agreement_history(
                pr.proposal_id, a, b, pr.kind, AgreementOutcome::Accepted, b,
                pr.created_time, now, clause_exp, from_gives, to_gives,
                (note_es && note_es[0]) ? note_es : pr.reason);

            record_event(now, a, b, ab.state, false,
                         "%s y %s firman %s #%u (%s)",
                         nation_names_[a].c_str(), nation_names_[b].c_str(),
                         proposal_kind_es(pr.kind), pr.proposal_id,
                         (note_es && note_es[0]) ? note_es : pr.reason);
            return true;
        }

        if (pr.kind == DiplomaticProposalKind::CallToArms) {
            const std::uint8_t enemy = pr.call_target_nation;
            if (!valid_pair(b, enemy) || !valid_pair(a, enemy) ||
                !is_at_war(a, enemy) || is_at_war(b, enemy) || is_at_war(a, b)) {
                record_agreement_history(
                    pr.proposal_id, a, b, pr.kind, AgreementOutcome::FailedValidation, b,
                    pr.created_time, now, pr.expires_time, from_gives, to_gives,
                    "conflicto ya resuelto o inválido");
                return false;
            }
            const char* war_reason = pr.call_is_defensive
                ? "respuesta a llamada defensiva a las armas"
                : "respuesta a llamada ofensiva a las armas";
            if (!declare_war(b, enemy, true, war_reason)) {
                record_agreement_history(
                    pr.proposal_id, a, b, pr.kind, AgreementOutcome::FailedValidation, b,
                    pr.created_time, now, pr.expires_time, from_gives, to_gives,
                    "no se pudo declarar la guerra solicitada");
                return false;
            }
            adjust_opinion_and_trust(a, b, pr.call_is_defensive ? 12 : 8, pr.call_is_defensive ? 10 : 6);
            adjust_global_popularity(b, pr.call_is_defensive ? 2 : 0);
            record_agreement_history(
                pr.proposal_id, a, b, pr.kind, AgreementOutcome::Accepted, b,
                pr.created_time, now, 0, from_gives, to_gives,
                (note_es && note_es[0]) ? note_es : pr.reason);
            record_event(now, b, a, relation(a, b).state, false,
                         "%s responde a la llamada a las armas de %s y entra en guerra contra %s",
                         nation_names_[b].c_str(),
                         nation_names_[a].c_str(),
                         nation_names_[enemy].c_str());
            return true;
        }

        // Flujo clásico de propuestas simples (mantiene compatibilidad total).
        DiplomaticState new_state = DiplomaticState::Neutral;
        std::int32_t op_gain = 10;
        std::int32_t tr_gain = 8;
        switch (pr.kind) {
            case DiplomaticProposalKind::Peace:          new_state = DiplomaticState::Neutral;        op_gain = 22; tr_gain = 10; break;
            case DiplomaticProposalKind::Ceasefire:      new_state = DiplomaticState::Ceasefire;      op_gain = 12; tr_gain = 6;  break;
            case DiplomaticProposalKind::NonAggression:  new_state = DiplomaticState::NonAggression;  op_gain = 16; tr_gain = 12; break;
            case DiplomaticProposalKind::RightOfPassage: new_state = DiplomaticState::RightOfPassage; op_gain = 20; tr_gain = 14; break;
            case DiplomaticProposalKind::Alliance:       new_state = DiplomaticState::Alliance;       op_gain = 28; tr_gain = 20; break;
            case DiplomaticProposalKind::BilateralOffer:
            case DiplomaticProposalKind::CallToArms:     break;
        }

        DiplomaticRelation& ab = relation_mut(a, b);
        DiplomaticRelation& ba = relation_mut(b, a);
        ab.state = new_state;
        ba.state = new_state;
        if (new_state != DiplomaticState::War) {
            ab.initiated_war = false;
            ba.initiated_war = false;
        }
        ab.treaties_honored = static_cast<std::uint16_t>(ab.treaties_honored + 1U);
        ba.treaties_honored = static_cast<std::uint16_t>(ba.treaties_honored + 1U);
        ab.last_change_time = now;
        ba.last_change_time = now;
        ab.cooldown_until = now + config_.diplomacy_cooldown_seconds;
        ba.cooldown_until = now + config_.diplomacy_cooldown_seconds;
        adjust_opinion_and_trust(a, b, op_gain, tr_gain);
        adjust_global_popularity(a, 3);
        adjust_global_popularity(b, 3);

        record_agreement_history(
            pr.proposal_id, a, b, pr.kind, AgreementOutcome::Accepted, b,
            pr.created_time, now, 0, from_gives, to_gives,
            (note_es && note_es[0]) ? note_es : pr.reason);

        record_event(now, a, b, new_state, false,
                     "%s y %s firman %s (%s)",
                     nation_names_[a].c_str(),
                     nation_names_[b].c_str(),
                     proposal_kind_es(pr.kind),
                     (note_es && note_es[0]) ? note_es : pr.reason);
        return true;
    }
    return false;
}

bool DiplomaticSystem::reject_proposal(std::uint32_t proposal_id, const char* note_es) noexcept {
    if (sim_ == nullptr || proposal_id == 0U) return false;
    const simulation::WorldTime now = sim_->current_time();
    for (DiplomaticProposal& pr : proposals_) {
        if (!pr.active || pr.proposal_id != proposal_id) continue;
        pr.active = false;
        std::string from_gives, to_gives;
        describe_proposal(pr, from_gives, to_gives);
        if (pr.kind == DiplomaticProposalKind::CallToArms) {
            const bool were_allied = (matrix_[pr.from_nation][pr.to_nation].state == DiplomaticState::Alliance);
            const std::int32_t op_pen = pr.call_is_defensive ? (were_allied ? -28 : -20) : -8;
            const std::int32_t tr_pen = pr.call_is_defensive ? (were_allied ? -26 : -18) : -6;
            adjust_opinion_and_trust(pr.from_nation, pr.to_nation, op_pen, tr_pen);
            if (pr.call_is_defensive && were_allied) {
                adjust_global_popularity(pr.to_nation, -8);
            }
        } else {
            adjust_opinion_and_trust(pr.from_nation, pr.to_nation, -5, -2);
        }
        record_agreement_history(
            pr.proposal_id, pr.from_nation, pr.to_nation, pr.kind,
            AgreementOutcome::Rejected, pr.to_nation,
            pr.created_time, now, pr.expires_time, from_gives, to_gives,
            (note_es && note_es[0]) ? note_es : "condiciones desfavorables");
        record_event(now, pr.to_nation, pr.from_nation, relation(pr.from_nation, pr.to_nation).state, false,
                     "%s rechaza %s #%u de %s (%s)",
                     nation_names_[pr.to_nation].c_str(),
                     proposal_kind_es(pr.kind), pr.proposal_id,
                     nation_names_[pr.from_nation].c_str(),
                     (note_es && note_es[0]) ? note_es : "condiciones desfavorables");
        return true;
    }
    return false;
}

bool DiplomaticSystem::break_treaty(
    std::uint8_t breaker,
    std::uint8_t partner,
    const char* reason_es) noexcept {
    if (!valid_pair(breaker, partner) || sim_ == nullptr) return false;
    const simulation::WorldTime now = sim_->current_time();
    const DiplomaticState prev = matrix_[breaker][partner].state;
    if (prev == DiplomaticState::Neutral || prev == DiplomaticState::War) return false;

    DiplomaticRelation& ab = relation_mut(breaker, partner);
    DiplomaticRelation& ba = relation_mut(partner, breaker);
    ab.state = DiplomaticState::Neutral;
    ba.state = DiplomaticState::Neutral;
    ab.last_change_time = now;
    ba.last_change_time = now;
    ab.cooldown_until = now + config_.diplomacy_cooldown_seconds;
    ba.cooldown_until = now + config_.diplomacy_cooldown_seconds;
    apply_breach_penalties(breaker, partner, -30, -30, -12, true);

    check_and_breach_treaties_for_clause(
        breaker, partner, false, false, false, false, true,
        (reason_es && reason_es[0]) ? reason_es : "ruptura de tratado");

    record_agreement_history(
        0U, breaker, partner, DiplomaticProposalKind::BilateralOffer,
        AgreementOutcome::Breached, breaker, now, now, 0,
        std::string("Ruptura de ") + diplomatic_state_es(prev),
        "Sin contrapartida",
        (reason_es && reason_es[0]) ? reason_es : "cambio estratégico");

    record_event(now, breaker, partner, DiplomaticState::Neutral, true,
                 "%s rompe %s con %s (%s)",
                 nation_names_[breaker].c_str(),
                 diplomatic_state_es(prev),
                 nation_names_[partner].c_str(),
                 (reason_es && reason_es[0]) ? reason_es : "cambio estratégico");
    return true;
}

bool DiplomaticSystem::breach_active_treaty(
    std::uint8_t breaker,
    std::uint32_t treaty_id,
    const char* reason_es) noexcept {
    if (sim_ == nullptr || treaty_id == 0U) return false;
    const simulation::WorldTime now = sim_->current_time();
    for (ActiveTreaty& t : active_treaties_) {
        if (t.treaty_id != treaty_id || t.status != TreatyStatus::Active) continue;
        if (breaker != t.nation_a && breaker != t.nation_b) return false;
        const std::uint8_t partner = (breaker == t.nation_a) ? t.nation_b : t.nation_a;
        t.status = TreatyStatus::Breached;
        t.breached_by = breaker;

        if (t.binds_state && matrix_[breaker][partner].state == t.bound_state &&
            t.bound_state != DiplomaticState::War) {
            matrix_[breaker][partner].state = DiplomaticState::Neutral;
            matrix_[partner][breaker].state = DiplomaticState::Neutral;
        }
        if (breaker == t.nation_a) {
            if (t.rop_a_to_b) matrix_[breaker][partner].grants_right_of_passage = false;
            if (t.vision_a_to_b) matrix_[breaker][partner].grants_shared_vision = false;
            if (t.intel_a_to_b) matrix_[breaker][partner].grants_shared_intel = false;
        } else {
            if (t.rop_b_to_a) matrix_[breaker][partner].grants_right_of_passage = false;
            if (t.vision_b_to_a) matrix_[breaker][partner].grants_shared_vision = false;
            if (t.intel_b_to_a) matrix_[breaker][partner].grants_shared_intel = false;
        }
        matrix_[breaker][partner].last_change_time = now;
        matrix_[partner][breaker].last_change_time = now;
        apply_breach_penalties(breaker, partner, -28, -32, -16, true);

        record_agreement_history(
            t.source_proposal_id, t.nation_a, t.nation_b, DiplomaticProposalKind::BilateralOffer,
            AgreementOutcome::Breached, breaker,
            t.signed_time, now, t.expires_time,
            std::string(t.conditions_summary),
            std::string("Roto por ") + nation_names_[breaker],
            (reason_es && reason_es[0]) ? reason_es : "incumplimiento deliberado");

        record_event(now, breaker, partner, matrix_[breaker][partner].state, true,
                     "%s incumple deliberadamente tratado #%u con %s (%s)",
                     nation_names_[breaker].c_str(), t.treaty_id,
                     nation_names_[partner].c_str(),
                     (reason_es && reason_es[0]) ? reason_es : "incumplimiento");
        return true;
    }
    return false;
}

bool DiplomaticSystem::set_relation_direct(
    std::uint8_t a,
    std::uint8_t b,
    DiplomaticState state,
    std::int32_t opinion,
    std::int32_t trust) noexcept {
    if (!valid_pair(a, b)) return false;
    const simulation::WorldTime now = (sim_ != nullptr) ? sim_->current_time() : 0;
    DiplomaticRelation& ab = relation_mut(a, b);
    DiplomaticRelation& ba = relation_mut(b, a);
    ab.state = state;
    ba.state = state;
    if (state != DiplomaticState::War) {
        ab.initiated_war = false;
        ba.initiated_war = false;
    }
    ab.opinion = clamp_i32(opinion, -100, 100);
    ba.opinion = clamp_i32(opinion, -100, 100);
    ab.trust = clamp_i32(trust, 0, 100);
    ba.trust = clamp_i32(trust, 0, 100);
    ab.last_change_time = now;
    ba.last_change_time = now;
    return true;
}

void DiplomaticSystem::on_nation_eliminated(
    std::uint8_t eliminated_nation,
    std::uint8_t victor_nation,
    simulation::WorldTime now) noexcept {
    if (eliminated_nation >= nation_count_) {
        return;
    }

    for (std::size_t j = 0U; j < nation_count_; ++j) {
        if (j == eliminated_nation) continue;
        DiplomaticRelation& rel_a = matrix_[eliminated_nation][j];
        DiplomaticRelation& rel_b = matrix_[j][eliminated_nation];
        rel_a.state = DiplomaticState::Neutral;
        rel_b.state = DiplomaticState::Neutral;
        rel_a.initiated_war = false;
        rel_b.initiated_war = false;
        rel_a.grants_right_of_passage = false;
        rel_a.grants_shared_vision = false;
        rel_a.grants_shared_intel = false;
        rel_a.trade_embargo = false;
        rel_a.rop_until = 0;
        rel_a.vision_until = 0;
        rel_a.intel_until = 0;
        rel_a.embargo_until = 0;
        rel_b.grants_right_of_passage = false;
        rel_b.grants_shared_vision = false;
        rel_b.grants_shared_intel = false;
        rel_b.trade_embargo = false;
        rel_b.rop_until = 0;
        rel_b.vision_until = 0;
        rel_b.intel_until = 0;
        rel_b.embargo_until = 0;
        rel_a.last_change_time = now;
        rel_b.last_change_time = now;
    }

    for (DiplomaticProposal& pr : proposals_) {
        if (pr.active && (pr.from_nation == eliminated_nation || pr.to_nation == eliminated_nation ||
                          (pr.kind == DiplomaticProposalKind::CallToArms && pr.call_target_nation == eliminated_nation))) {
            pr.active = false;
        }
    }

    for (ActiveTreaty& t : active_treaties_) {
        if (t.status == TreatyStatus::Active &&
            (t.nation_a == eliminated_nation || t.nation_b == eliminated_nation)) {
            t.status = TreatyStatus::Completed;
            t.expires_time = now;
        }
    }

    if (victor_nation < nation_count_ && victor_nation != eliminated_nation) {
        record_event(now, victor_nation, eliminated_nation, DiplomaticState::Neutral, false,
                     "%s ha sido anexada por completo por %s.",
                     nation_names_[eliminated_nation].c_str(),
                     nation_names_[victor_nation].c_str());
    }
}

const DiplomaticProposal* DiplomaticSystem::find_proposal(std::uint32_t proposal_id) const noexcept {
    for (const DiplomaticProposal& pr : proposals_) {
        if (pr.active && pr.proposal_id == proposal_id) return &pr;
    }
    return nullptr;
}

std::vector<DiplomaticProposal> DiplomaticSystem::pending_proposals_for(std::uint8_t nation_id) const {
    std::vector<DiplomaticProposal> out;
    for (const DiplomaticProposal& pr : proposals_) {
        if (pr.active && pr.to_nation == nation_id) {
            out.push_back(pr);
        }
    }
    return out;
}

std::vector<DiplomaticProposal> DiplomaticSystem::pending_proposals_from(std::uint8_t nation_id) const {
    std::vector<DiplomaticProposal> out;
    for (const DiplomaticProposal& pr : proposals_) {
        if (pr.active && pr.from_nation == nation_id) {
            out.push_back(pr);
        }
    }
    return out;
}

std::vector<ActiveTreaty> DiplomaticSystem::active_treaties_between(std::uint8_t a, std::uint8_t b) const {
    std::vector<ActiveTreaty> out;
    for (const ActiveTreaty& t : active_treaties_) {
        if (t.status != TreatyStatus::Active) continue;
        if ((t.nation_a == a && t.nation_b == b) || (t.nation_a == b && t.nation_b == a)) {
            out.push_back(t);
        }
    }
    return out;
}

const AgreementHistoryRecord* DiplomaticSystem::recent_agreement(std::size_t reverse_index) const noexcept {
    if (reverse_index >= history_count_) return nullptr;
    const std::size_t idx =
        (history_head_ + kDiplomaticHistoryCapacity - 1U - reverse_index) % kDiplomaticHistoryCapacity;
    return &history_[idx];
}

void DiplomaticSystem::record_agreement_history(
    std::uint32_t proposal_id,
    std::uint8_t from_nation,
    std::uint8_t to_nation,
    DiplomaticProposalKind kind,
    AgreementOutcome outcome,
    std::uint8_t actor_responsible,
    simulation::WorldTime created_time,
    simulation::WorldTime resolved_time,
    simulation::WorldTime expires_time,
    const std::string& from_gives,
    const std::string& to_gives,
    const char* note_es) noexcept {
    AgreementHistoryRecord& rec = history_[history_head_];
    rec = AgreementHistoryRecord{};
    rec.agreement_id = next_agreement_id_++;
    rec.proposal_id = proposal_id;
    rec.from_nation = from_nation;
    rec.to_nation = to_nation;
    rec.kind = kind;
    rec.outcome = outcome;
    rec.actor_responsible = actor_responsible;
    rec.created_time = created_time;
    rec.resolved_time = resolved_time;
    rec.expires_time = expires_time;
    std::snprintf(rec.from_gives, sizeof(rec.from_gives), "%s", from_gives.c_str());
    std::snprintf(rec.to_gives, sizeof(rec.to_gives), "%s", to_gives.c_str());
    std::snprintf(rec.note, sizeof(rec.note), "%s", (note_es && note_es[0]) ? note_es : "");

    history_head_ = (history_head_ + 1U) % kDiplomaticHistoryCapacity;
    if (history_count_ < kDiplomaticHistoryCapacity) {
        ++history_count_;
    }
}

const DiplomaticEventRecord* DiplomaticSystem::recent_event(std::size_t reverse_index) const noexcept {
    if (reverse_index >= log_count_) return nullptr;
    const std::size_t idx =
        (log_head_ + kDiplomaticLogCapacity - 1U - reverse_index) % kDiplomaticLogCapacity;
    return &log_[idx];
}

void DiplomaticSystem::record_event(
    simulation::WorldTime now,
    std::uint8_t a,
    std::uint8_t b,
    DiplomaticState new_state,
    bool betrayal,
    const char* fmt,
    ...) noexcept {
    DiplomaticEventRecord& rec = log_[log_head_];
    rec = DiplomaticEventRecord{};
    rec.world_time = now;
    rec.nation_a = a;
    rec.nation_b = b;
    rec.new_state = new_state;
    rec.is_betrayal = betrayal;

    va_list args;
    va_start(args, fmt);
    std::vsnprintf(rec.summary, sizeof(rec.summary), fmt, args);
    va_end(args);

    log_head_ = (log_head_ + 1U) % kDiplomaticLogCapacity;
    if (log_count_ < kDiplomaticLogCapacity) {
        ++log_count_;
    }
}

bool DiplomaticSystem::hostility_predicate(void* ctx, std::uint8_t a, std::uint8_t b) noexcept {
    if (ctx == nullptr) return a != b;
    const auto* self = static_cast<const DiplomaticSystem*>(ctx);
    return self->is_at_war(a, b);
}

bool DiplomaticSystem::transit_predicate(void* ctx, std::uint8_t mover, std::uint8_t owner) noexcept {
    if (ctx == nullptr) return true;
    const auto* self = static_cast<const DiplomaticSystem*>(ctx);
    return self->can_transit(mover, owner);
}

void DiplomaticSystem::neutral_trespass_callback(
    void* ctx,
    std::uint8_t aggressor,
    std::uint8_t victim,
    std::uint16_t /*province_id*/) noexcept {
    if (ctx == nullptr) return;
    auto* self = static_cast<DiplomaticSystem*>(ctx);
    if (!self->is_at_war(aggressor, victim) && !self->can_transit(aggressor, victim)) {
        self->declare_war(aggressor, victim, false, "invasión fronteriza sin permiso de paso");
    }
}

std::uint64_t DiplomaticSystem::compute_checksum() const noexcept {
    std::uint64_t h = 14695981039346656037ULL;
    auto mix = [&](std::uint64_t v) {
        h ^= v;
        h *= 1099511628211ULL;
    };
    mix(nation_count_);
    for (std::size_t i = 0; i < nation_count_; ++i) {
        mix(static_cast<std::uint64_t>(popularity_[i]));
        mix(static_cast<std::uint64_t>(political_meta_[i].status));
        mix(static_cast<std::uint64_t>(political_meta_[i].suzerain_nation));
        for (std::size_t j = 0; j < nation_count_; ++j) {
            if (i == j) continue;
            const DiplomaticRelation& r = matrix_[i][j];
            mix(static_cast<std::uint64_t>(r.state));
            mix(static_cast<std::uint64_t>(static_cast<std::uint32_t>(r.opinion)));
            mix(static_cast<std::uint64_t>(r.trust));
            mix(r.treaties_broken);
            mix(r.grants_right_of_passage ? 1ULL : 0ULL);
            mix(r.grants_shared_vision ? 1ULL : 0ULL);
            mix(r.grants_shared_intel ? 1ULL : 0ULL);
            mix(r.trade_embargo ? 1ULL : 0ULL);
        }
    }
    mix(active_treaties_.size());
    for (const ActiveTreaty& t : active_treaties_) {
        mix(t.treaty_id);
        mix(static_cast<std::uint64_t>(t.status));
        mix(static_cast<std::uint64_t>(t.expires_time));
    }
    mix(history_count_);
    mix(next_agreement_id_);
    return h;
}

bool DiplomaticSystem::export_binary(std::vector<std::uint8_t>& out) const noexcept {
    try {
        out.clear();
        persistence::BinaryWriter w(out);
        w.write_u32(3U); // schema DIP1 v3 (incluye CallToArms target/defensive e initiated_war)

        w.write_u32(static_cast<std::uint32_t>(nation_count_));
        for (std::size_t i = 0; i < kMaxAINations; ++i) {
            w.write_i32(popularity_[i]);
            w.write_str(nation_names_[i]);
            w.write_u8(static_cast<std::uint8_t>(political_meta_[i].status));
            w.write_u8(political_meta_[i].suzerain_nation);
            w.write_bool(political_meta_[i].restricted_offensive_war);
            w.write_bool(political_meta_[i].restricted_independent_cession);
            for (std::size_t j = 0; j < kMaxAINations; ++j) {
                const DiplomaticRelation& rel = matrix_[i][j];
                w.write_u8(static_cast<std::uint8_t>(rel.state));
                w.write_i32(rel.opinion);
                w.write_i32(rel.trust);
                w.write_i32(rel.border_friction);
                w.write_u32(rel.shared_borders);
                w.write_u16(rel.treaties_honored);
                w.write_u16(rel.treaties_broken);
                w.write_u16(rel.wars_fought);
                w.write_i64(rel.last_change_time);
                w.write_i64(rel.cooldown_until);
                w.write_bool(rel.last_war_was_surprise);
                w.write_bool(rel.initiated_war);
                w.write_bool(rel.grants_right_of_passage);
                w.write_bool(rel.grants_shared_vision);
                w.write_bool(rel.grants_shared_intel);
                w.write_bool(rel.trade_embargo);
                w.write_i64(rel.rop_until);
                w.write_i64(rel.vision_until);
                w.write_i64(rel.intel_until);
                w.write_i64(rel.embargo_until);
            }
        }

        w.write_u32(next_proposal_id_);
        w.write_u32(static_cast<std::uint32_t>(proposals_.size()));
        for (const DiplomaticProposal& pr : proposals_) {
            w.write_u32(pr.proposal_id);
            w.write_u8(pr.from_nation);
            w.write_u8(pr.to_nation);
            w.write_u8(static_cast<std::uint8_t>(pr.kind));
            w.write_i64(pr.created_time);
            w.write_i64(pr.expires_time);
            w.write_bool(pr.active);
            w.write_bool(pr.has_explicit_terms);
            write_offer_terms(w, pr.terms);
            w.write_u8(pr.call_target_nation);
            w.write_bool(pr.call_is_defensive);
            w.write_fixed_cstr(pr.reason, sizeof(pr.reason));
        }

        w.write_u32(next_treaty_id_);
        w.write_u32(static_cast<std::uint32_t>(active_treaties_.size()));
        for (const ActiveTreaty& t : active_treaties_) {
            w.write_u32(t.treaty_id);
            w.write_u32(t.source_proposal_id);
            w.write_u8(t.nation_a);
            w.write_u8(t.nation_b);
            w.write_bool(t.binds_state);
            w.write_u8(static_cast<std::uint8_t>(t.bound_state));
            w.write_bool(t.rop_a_to_b);
            w.write_bool(t.rop_b_to_a);
            w.write_bool(t.vision_a_to_b);
            w.write_bool(t.vision_b_to_a);
            w.write_bool(t.intel_a_to_b);
            w.write_bool(t.intel_b_to_a);
            w.write_bool(t.no_embargo);
            w.write_i64(t.signed_time);
            w.write_i64(t.expires_time);
            w.write_u8(static_cast<std::uint8_t>(t.status));
            w.write_u8(t.breached_by);
            w.write_fixed_cstr(t.conditions_summary, sizeof(t.conditions_summary));
        }

        w.write_u32(next_agreement_id_);
        w.write_u32(static_cast<std::uint32_t>(history_head_));
        w.write_u32(static_cast<std::uint32_t>(history_count_));
        for (std::size_t i = 0; i < kDiplomaticHistoryCapacity; ++i) {
            const AgreementHistoryRecord& hr = history_[i];
            w.write_u32(hr.agreement_id);
            w.write_u32(hr.proposal_id);
            w.write_u8(hr.from_nation);
            w.write_u8(hr.to_nation);
            w.write_u8(static_cast<std::uint8_t>(hr.kind));
            w.write_u8(static_cast<std::uint8_t>(hr.outcome));
            w.write_u8(hr.actor_responsible);
            w.write_i64(hr.created_time);
            w.write_i64(hr.resolved_time);
            w.write_i64(hr.expires_time);
            w.write_fixed_cstr(hr.from_gives, sizeof(hr.from_gives));
            w.write_fixed_cstr(hr.to_gives, sizeof(hr.to_gives));
            w.write_fixed_cstr(hr.note, sizeof(hr.note));
        }

        w.write_u32(static_cast<std::uint32_t>(log_head_));
        w.write_u32(static_cast<std::uint32_t>(log_count_));
        for (std::size_t i = 0; i < kDiplomaticLogCapacity; ++i) {
            const DiplomaticEventRecord& rec = log_[i];
            w.write_i64(rec.world_time);
            w.write_u8(rec.nation_a);
            w.write_u8(rec.nation_b);
            w.write_u8(static_cast<std::uint8_t>(rec.new_state));
            w.write_bool(rec.is_betrayal);
            w.write_fixed_cstr(rec.summary, sizeof(rec.summary));
        }
        return true;
    } catch (...) {
        return false;
    }
}

bool DiplomaticSystem::import_binary(const std::uint8_t* data, std::size_t size) noexcept {
    if (data == nullptr || size == 0U) return false;
    try {
        persistence::BinaryReader r(data, size);
        std::uint32_t schema = 0;
        if (!r.read_u32(schema) || schema < 1U || schema > 3U) return false;

        const std::size_t file_slots = (schema == 1U) ? 16U : kMaxAINations;
        const std::size_t file_log_cap = (schema == 1U) ? kDiplomaticLogCapacityV1 : kDiplomaticLogCapacity;

        std::uint32_t nc = 0;
        if (!r.read_u32(nc) || nc > file_slots) return false;

        std::array<std::int32_t, kMaxAINations> pop = {};
        std::array<std::string, kMaxAINations> names;
        std::array<NationPoliticalMeta, kMaxAINations> pmeta = {};
        std::array<std::array<DiplomaticRelation, kMaxAINations>, kMaxAINations> mat = {};
        for (std::size_t i = 0; i < kMaxAINations; ++i) {
            pop[i] = 60;
        }
        for (std::size_t i = 0; i < file_slots; ++i) {
            if (!r.read_i32(pop[i]) || !r.read_str(names[i], 128U)) return false;
            if (schema >= 2U) {
                std::uint8_t pst = 0;
                if (!r.read_u8(pst) || !r.read_u8(pmeta[i].suzerain_nation) ||
                    !r.read_bool(pmeta[i].restricted_offensive_war) ||
                    !r.read_bool(pmeta[i].restricted_independent_cession)) {
                    return false;
                }
                pmeta[i].status = (pst <= static_cast<std::uint8_t>(PoliticalStatus1908::Republic))
                    ? static_cast<PoliticalStatus1908>(pst) : PoliticalStatus1908::Independent;
            }
            for (std::size_t j = 0; j < file_slots; ++j) {
                DiplomaticRelation& rel = mat[i][j];
                std::uint8_t st = 0;
                if (!r.read_u8(st) || !r.read_i32(rel.opinion) || !r.read_i32(rel.trust) ||
                    !r.read_i32(rel.border_friction) || !r.read_u32(rel.shared_borders) ||
                    !r.read_u16(rel.treaties_honored) || !r.read_u16(rel.treaties_broken) ||
                    !r.read_u16(rel.wars_fought) || !r.read_i64(rel.last_change_time) ||
                    !r.read_i64(rel.cooldown_until) || !r.read_bool(rel.last_war_was_surprise)) {
                    return false;
                }
                if (schema >= 3U) {
                    if (!r.read_bool(rel.initiated_war)) return false;
                }
                if (schema >= 2U) {
                    if (!r.read_bool(rel.grants_right_of_passage) ||
                        !r.read_bool(rel.grants_shared_vision) ||
                        !r.read_bool(rel.grants_shared_intel) ||
                        !r.read_bool(rel.trade_embargo) ||
                        !r.read_i64(rel.rop_until) ||
                        !r.read_i64(rel.vision_until) ||
                        !r.read_i64(rel.intel_until) ||
                        !r.read_i64(rel.embargo_until)) {
                        return false;
                    }
                }
                rel.state = (st < kDiplomaticStateCount) ? static_cast<DiplomaticState>(st) : DiplomaticState::Neutral;
                rel.opinion = clamp_i32(rel.opinion, -100, 100);
                rel.trust = clamp_i32(rel.trust, 0, 100);
            }
        }

        std::uint32_t npid = 1U, pcount = 0;
        if (!r.read_u32(npid) || !r.read_u32(pcount) || pcount > 1024U) return false;
        std::vector<DiplomaticProposal> props(pcount);
        for (std::uint32_t i = 0; i < pcount; ++i) {
            DiplomaticProposal& pr = props[i];
            std::uint8_t kind = 0;
            if (!r.read_u32(pr.proposal_id) || !r.read_u8(pr.from_nation) ||
                !r.read_u8(pr.to_nation) || !r.read_u8(kind) ||
                !r.read_i64(pr.created_time) || !r.read_i64(pr.expires_time) ||
                !r.read_bool(pr.active)) {
                return false;
            }
            if (schema >= 2U) {
                if (!r.read_bool(pr.has_explicit_terms) || !read_offer_terms(r, pr.terms)) {
                    return false;
                }
            }
            if (schema >= 3U) {
                if (!r.read_u8(pr.call_target_nation) || !r.read_bool(pr.call_is_defensive)) {
                    return false;
                }
            }
            if (!r.read_fixed_cstr(pr.reason, sizeof(pr.reason))) return false;
            pr.kind = (kind <= static_cast<std::uint8_t>(DiplomaticProposalKind::CallToArms))
                ? static_cast<DiplomaticProposalKind>(kind) : DiplomaticProposalKind::NonAggression;
        }

        std::uint32_t ntid = 1U;
        std::vector<ActiveTreaty> treaties;
        std::uint32_t naid = 1U;
        std::uint32_t hh = 0, hc = 0;
        std::array<AgreementHistoryRecord, kDiplomaticHistoryCapacity> hist_buf = {};

        if (schema >= 2U) {
            std::uint32_t tcount = 0;
            if (!r.read_u32(ntid) || !r.read_u32(tcount) || tcount > 1024U) return false;
            treaties.resize(tcount);
            for (std::uint32_t i = 0; i < tcount; ++i) {
                ActiveTreaty& t = treaties[i];
                std::uint8_t bst = 0, tst = 0;
                if (!r.read_u32(t.treaty_id) || !r.read_u32(t.source_proposal_id) ||
                    !r.read_u8(t.nation_a) || !r.read_u8(t.nation_b) ||
                    !r.read_bool(t.binds_state) || !r.read_u8(bst) ||
                    !r.read_bool(t.rop_a_to_b) || !r.read_bool(t.rop_b_to_a) ||
                    !r.read_bool(t.vision_a_to_b) || !r.read_bool(t.vision_b_to_a) ||
                    !r.read_bool(t.intel_a_to_b) || !r.read_bool(t.intel_b_to_a) ||
                    !r.read_bool(t.no_embargo) ||
                    !r.read_i64(t.signed_time) || !r.read_i64(t.expires_time) ||
                    !r.read_u8(tst) || !r.read_u8(t.breached_by) ||
                    !r.read_fixed_cstr(t.conditions_summary, sizeof(t.conditions_summary))) {
                    return false;
                }
                t.bound_state = (bst < kDiplomaticStateCount) ? static_cast<DiplomaticState>(bst) : DiplomaticState::Neutral;
                t.status = (tst <= static_cast<std::uint8_t>(TreatyStatus::Breached)) ? static_cast<TreatyStatus>(tst) : TreatyStatus::Active;
            }

            if (!r.read_u32(naid) || !r.read_u32(hh) || !r.read_u32(hc) ||
                hh >= kDiplomaticHistoryCapacity || hc > kDiplomaticHistoryCapacity) {
                return false;
            }
            for (std::size_t i = 0; i < kDiplomaticHistoryCapacity; ++i) {
                AgreementHistoryRecord& hr = hist_buf[i];
                std::uint8_t pk = 0, outc = 0;
                if (!r.read_u32(hr.agreement_id) || !r.read_u32(hr.proposal_id) ||
                    !r.read_u8(hr.from_nation) || !r.read_u8(hr.to_nation) ||
                    !r.read_u8(pk) || !r.read_u8(outc) || !r.read_u8(hr.actor_responsible) ||
                    !r.read_i64(hr.created_time) || !r.read_i64(hr.resolved_time) ||
                    !r.read_i64(hr.expires_time) ||
                    !r.read_fixed_cstr(hr.from_gives, sizeof(hr.from_gives)) ||
                    !r.read_fixed_cstr(hr.to_gives, sizeof(hr.to_gives)) ||
                    !r.read_fixed_cstr(hr.note, sizeof(hr.note))) {
                    return false;
                }
                hr.kind = (pk <= static_cast<std::uint8_t>(DiplomaticProposalKind::CallToArms))
                    ? static_cast<DiplomaticProposalKind>(pk) : DiplomaticProposalKind::NonAggression;
                hr.outcome = (outc <= static_cast<std::uint8_t>(AgreementOutcome::Breached))
                    ? static_cast<AgreementOutcome>(outc) : AgreementOutcome::Accepted;
            }
        }

        std::uint32_t lh = 0, lc = 0;
        if (!r.read_u32(lh) || !r.read_u32(lc) ||
            lh >= file_log_cap || lc > file_log_cap) {
            return false;
        }
        std::array<DiplomaticEventRecord, kDiplomaticLogCapacity> log_buf = {};
        for (std::size_t i = 0; i < file_log_cap; ++i) {
            DiplomaticEventRecord& rec = log_buf[i];
            std::uint8_t st = 0;
            if (!r.read_i64(rec.world_time) || !r.read_u8(rec.nation_a) ||
                !r.read_u8(rec.nation_b) || !r.read_u8(st) ||
                !r.read_bool(rec.is_betrayal) || !r.read_fixed_cstr(rec.summary, sizeof(rec.summary))) {
                return false;
            }
            rec.new_state = (st < kDiplomaticStateCount) ? static_cast<DiplomaticState>(st) : DiplomaticState::Neutral;
        }

        nation_count_ = nc;
        popularity_ = pop;
        nation_names_ = std::move(names);
        political_meta_ = pmeta;
        matrix_ = mat;
        next_proposal_id_ = npid;
        proposals_ = std::move(props);
        next_treaty_id_ = ntid;
        active_treaties_ = std::move(treaties);
        next_agreement_id_ = naid;
        history_head_ = hh;
        history_count_ = hc;
        history_ = hist_buf;
        log_head_ = lh;
        log_count_ = lc;
        log_ = log_buf;
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace engine::ai
