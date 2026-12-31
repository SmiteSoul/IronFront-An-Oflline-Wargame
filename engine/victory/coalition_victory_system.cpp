#include "engine/victory/coalition_victory_system.hpp"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace engine::victory {

namespace {

template <typename T>
inline T clamp_val(T v, T lo, T hi) noexcept {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline void copy_cstr(char* dst, std::size_t cap, const char* src) noexcept {
    if (dst == nullptr || cap == 0U) return;
    if (src == nullptr) {
        dst[0] = '\0';
        return;
    }
    std::snprintf(dst, cap, "%s", src);
}

inline void detach_coalition_pair(
    ai::DiplomaticSystem* diplo,
    std::uint8_t a,
    std::uint8_t b,
    bool hostile) noexcept {
    if (diplo == nullptr || a == b) return;
    if (!diplo->is_at_war(a, b) && diplo->are_allied(a, b)) {
        const auto& cur = diplo->relation(a, b);
        const auto next_st = hostile ? ai::DiplomaticState::Neutral : ai::DiplomaticState::NonAggression;
        diplo->set_relation_direct(a, b, next_st, cur.opinion, cur.trust);
    }
    diplo->set_right_of_passage(a, b, false, 0, "Fin de coalición");
    diplo->set_right_of_passage(b, a, false, 0, "Fin de coalición");
    diplo->set_shared_vision(a, b, false, 0, "Fin de coalición");
    diplo->set_shared_vision(b, a, false, 0, "Fin de coalición");
    diplo->set_shared_intel(a, b, false, 0, "Fin de coalición");
    diplo->set_shared_intel(b, a, false, 0, "Fin de coalición");
}

constexpr std::uint32_t kVicMagic = 0x31434956U; // "VIC1"
constexpr std::uint16_t kVicSchemaVersion = 1U;

class VicWriter {
public:
    explicit VicWriter(std::vector<std::uint8_t>& buf) noexcept : buf_(buf) {}
    void u8(std::uint8_t v) { buf_.push_back(v); }
    void u16(std::uint16_t v) {
        u8(static_cast<std::uint8_t>(v & 0xFFU));
        u8(static_cast<std::uint8_t>((v >> 8U) & 0xFFU));
    }
    void u32(std::uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            u8(static_cast<std::uint8_t>((v >> (i * 8)) & 0xFFU));
        }
    }
    void u64(std::uint64_t v) {
        for (int i = 0; i < 8; ++i) {
            u8(static_cast<std::uint8_t>((v >> (i * 8)) & 0xFFU));
        }
    }
    void i32(std::int32_t v) { u32(static_cast<std::uint32_t>(v)); }
    void i64(std::int64_t v) { u64(static_cast<std::uint64_t>(v)); }
    void bytes(const void* data, std::size_t len) {
        const auto* p = static_cast<const std::uint8_t*>(data);
        buf_.insert(buf_.end(), p, p + len);
    }

private:
    std::vector<std::uint8_t>& buf_;
};

class VicReader {
public:
    VicReader(const std::uint8_t* data, std::size_t size) noexcept
        : data_(data), size_(size) {}
    bool ok() const noexcept { return !err_; }
    bool remaining(std::size_t n) const noexcept { return !err_ && (pos_ + n <= size_); }
    std::uint8_t u8() noexcept {
        if (!remaining(1U)) { err_ = true; return 0U; }
        return data_[pos_++];
    }
    std::uint16_t u16() noexcept {
        if (!remaining(2U)) { err_ = true; return 0U; }
        const std::uint16_t v = static_cast<std::uint16_t>(
            static_cast<std::uint16_t>(data_[pos_]) |
            static_cast<std::uint16_t>(static_cast<unsigned>(data_[pos_ + 1U]) << 8U));
        pos_ += 2U;
        return v;
    }
    std::uint32_t u32() noexcept {
        if (!remaining(4U)) { err_ = true; return 0U; }
        std::uint32_t v = 0U;
        for (int i = 0; i < 4; ++i) {
            v |= (static_cast<std::uint32_t>(data_[pos_ + static_cast<std::size_t>(i)]) << (i * 8));
        }
        pos_ += 4U;
        return v;
    }
    std::uint64_t u64() noexcept {
        if (!remaining(8U)) { err_ = true; return 0ULL; }
        std::uint64_t v = 0ULL;
        for (int i = 0; i < 8; ++i) {
            v |= (static_cast<std::uint64_t>(data_[pos_ + static_cast<std::size_t>(i)]) << (i * 8));
        }
        pos_ += 8U;
        return v;
    }
    std::int32_t i32() noexcept { return static_cast<std::int32_t>(u32()); }
    std::int64_t i64() noexcept { return static_cast<std::int64_t>(u64()); }
    void bytes(void* dst, std::size_t len) noexcept {
        if (!remaining(len)) {
            err_ = true;
            std::memset(dst, 0, len);
            return;
        }
        std::memcpy(dst, data_ + pos_, len);
        pos_ += len;
    }

private:
    const std::uint8_t* data_ = nullptr;
    std::size_t size_ = 0U;
    std::size_t pos_ = 0U;
    bool err_ = false;
};

void hash_mix(std::uint64_t& h, std::uint64_t val) noexcept {
    h ^= val + 0x9e3779b97f4a7c15ULL + (h << 6U) + (h >> 2U);
}

} // namespace

core::Error CoalitionVictorySystem::initialize(
    world::WorldMap& world,
    simulation::SimulationManager& sim,
    economy::EconomySystem& econ,
    military::MilitarySystem& mil,
    ai::DiplomaticSystem& diplo,
    ai::IntelligenceSystem* intel,
    province::ProvinceManager* pm,
    politics::HistoricalPoliticsSystem* politics,
    std::uint8_t player_nation_id,
    const CoalitionVictoryConfig& config) noexcept {
    if (world.nations.empty() || world.provinces.empty()) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Mapa inválido para Coaliciones y Victoria");
    }

    reset();
    world_ = &world;
    sim_ = &sim;
    econ_ = &econ;
    mil_ = &mil;
    diplo_ = &diplo;
    intel_ = intel;
    pm_ = pm;
    politics_ = politics;
    config_ = config;
    if (config_.scoring_interval_seconds <= 0) {
        config_.scoring_interval_seconds = simulation::kSecondsPerDay;
    }
    if (config_.min_coalition_members < 2U) {
        config_.min_coalition_members = 2U;
    }
    if (config_.max_coalition_members < config_.min_coalition_members) {
        config_.max_coalition_members = config_.min_coalition_members;
    }
    player_nation_id_ = (player_nation_id == 0xFFU)
                            ? 0xFFU
                            : ((player_nation_id < world.nations.size()) ? player_nation_id : 0U);
    start_time_ = sim.current_time();

    sim_->scheduler().unregister_subsystem(kVictorySubsystemId);
    sim_->scheduler().register_subsystem(this);

    const std::size_t n_count = std::min(world.nations.size(), kMaxVictoryNations);
    nation_states_.assign(n_count, NationVictoryState{});
    for (std::size_t i = 0U; i < n_count; ++i) {
        nation_states_[i].nation_id = static_cast<std::uint8_t>(i);
    }

    summary_ = CampaignSummary{};
    summary_.outcome = CampaignOutcome::Ongoing;
    summary_.ended = false;
    summary_.player_nation = player_nation_id_;

    initialized_ = true;
    recompute_power_indices(sim_->current_time());
    rebuild_rankings();
    schedule_next_score_tick(sim_->current_time());
    set_status_message("Sistema de coaliciones y puntuación estratégica inicializado.");
    return core::Error::ok();
}

void CoalitionVictorySystem::reset() noexcept {
    if (sim_ != nullptr) {
        if (score_tick_event_id_ != simulation::kInvalidEventId) {
            sim_->cancel_event(score_tick_event_id_);
        }
        if (sync_event_id_ != simulation::kInvalidEventId) {
            sim_->cancel_event(sync_event_id_);
        }
        sim_->scheduler().unregister_subsystem(kVictorySubsystemId);
    }
    score_tick_event_id_ = simulation::kInvalidEventId;
    sync_event_id_ = simulation::kInvalidEventId;

    nation_states_.clear();
    coalitions_.clear();
    invitations_.clear();
    national_ranking_.clear();
    coalition_ranking_.clear();
    summary_ = CampaignSummary{};
    next_coalition_id_ = 1U;
    next_invitation_id_ = 1U;
    diagnostics_ = VictoryDiagnostics{};
    initialized_ = false;
    last_message_[0] = '\0';
}

void CoalitionVictorySystem::on_simulation_event(
    const simulation::SimulationEvent& event,
    const simulation::SimulationTick& /*tick*/) {
    if (!initialized_ || sim_ == nullptr) return;
    if (event.type == kVictoryScoreTickEvent && event.id == score_tick_event_id_) {
        score_tick_event_id_ = simulation::kInvalidEventId;
        diagnostics_.next_score_event_id = simulation::kInvalidEventId;
        run_scoring_cycle_now(event.trigger_time);
        schedule_next_score_tick(event.trigger_time);
    } else if (event.type == kCoalitionSyncEvent && event.id == sync_event_id_) {
        sync_event_id_ = simulation::kInvalidEventId;
        expire_old_invitations(event.trigger_time);
        refresh_coalition_aggregates_and_dissolutions(event.trigger_time);
        rebuild_rankings();
    }
}

void CoalitionVictorySystem::run_scoring_cycle_now(simulation::WorldTime now) noexcept {
    if (!initialized_ || world_ == nullptr) return;

    expire_old_invitations(now);
    recompute_power_indices(now);

    for (auto& ns : nation_states_) {
        if (!ns.alive) {
            ns.last_vp_gain = 0;
            ns.consecutive_qualified_cycles = 0;
            continue;
        }
        const std::int32_t raw_gain = clamp_val(
            (ns.power.total_power_index + 12) / 18,
            1,
            std::max<std::int32_t>(1, config_.max_vp_gain_per_cycle));
        ns.last_vp_gain = raw_gain;
        ns.victory_points += raw_gain;
    }

    refresh_coalition_aggregates_and_dissolutions(now);
    rebuild_rankings();
    ++diagnostics_.scoring_cycles_run;

    if (!summary_.ended) {
        evaluate_campaign_outcome(now);
    }
}

core::Error CoalitionVictorySystem::create_coalition(
    std::uint8_t founder_nation,
    const char* name_es,
    std::uint32_t* out_coalition_id) noexcept {
    if (!initialized_ || world_ == nullptr || sim_ == nullptr) {
        return core::Error::make(core::ErrorCode::InvalidState, "Sistema de victoria no inicializado");
    }
    if (summary_.ended) {
        return core::Error::make(core::ErrorCode::InvalidState, "La campaña ya ha finalizado");
    }
    if (founder_nation >= nation_states_.size() || !is_nation_alive(founder_nation)) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Nación fundadora inválida o eliminada");
    }
    if (nation_states_[founder_nation].coalition_id != 0U) {
        return core::Error::make(core::ErrorCode::InvalidState, "La nación ya pertenece a una coalición");
    }
    if (active_coalition_count() >= config_.max_active_coalitions) {
        return core::Error::make(core::ErrorCode::InvalidState, "Límite máximo de coaliciones activas alcanzado");
    }
    if (politics_ != nullptr && politics_->is_initialized()) {
        const auto& np = politics_->nation_politics(founder_nation);
        if (np.suzerain_nation != world::kNoNation) {
            return core::Error::make(core::ErrorCode::InvalidState, "Un territorio dependiente no puede fundar coaliciones");
        }
    }

    Coalition col = {};
    col.coalition_id = next_coalition_id_++;
    col.leader_nation = founder_nation;
    col.status = CoalitionStatus::Active;
    col.members.push_back(founder_nation);
    col.mutual_defense_pledged = true;
    col.share_intel_pledged = true;
    col.formed_time = sim_->current_time();
    if (name_es != nullptr && name_es[0] != '\0') {
        copy_cstr(col.name, sizeof(col.name), name_es);
    } else {
        std::snprintf(col.name, sizeof(col.name), "Coalición %s",
                      world_->nations[founder_nation].name.c_str());
    }

    nation_states_[founder_nation].coalition_id = col.coalition_id;
    coalitions_.push_back(std::move(col));
    ++diagnostics_.coalitions_created;

    refresh_coalition_aggregates_and_dissolutions(sim_->current_time());
    rebuild_rankings();
    if (out_coalition_id != nullptr) {
        *out_coalition_id = coalitions_.back().coalition_id;
    }
    set_status_message("Coalición creada por %s.", world_->nations[founder_nation].name.c_str());
    return core::Error::ok();
}

core::Error CoalitionVictorySystem::invite_to_coalition(
    std::uint32_t coalition_id,
    std::uint8_t inviter_nation,
    std::uint8_t invitee_nation,
    std::uint32_t* out_invitation_id) noexcept {
    if (!initialized_ || world_ == nullptr || sim_ == nullptr) {
        return core::Error::make(core::ErrorCode::InvalidState, "Sistema no inicializado");
    }
    if (summary_.ended) {
        return core::Error::make(core::ErrorCode::InvalidState, "La campaña ya finalizó");
    }
    Coalition* col = find_coalition_mut(coalition_id);
    if (col == nullptr || col->status != CoalitionStatus::Active) {
        return core::Error::make(core::ErrorCode::FileNotFound, "Coalición activa no encontrada");
    }
    if (col->leader_nation != inviter_nation) {
        return core::Error::make(core::ErrorCode::InvalidState, "Solo el líder de la coalición puede invitar");
    }
    if (col->members.size() >= config_.max_coalition_members) {
        return core::Error::make(core::ErrorCode::InvalidState, "Límite máximo de miembros alcanzado en la coalición");
    }
    if (invitee_nation >= nation_states_.size() || invitee_nation == inviter_nation || !is_nation_alive(invitee_nation)) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Nación invitada inválida o eliminada");
    }
    if (nation_states_[invitee_nation].coalition_id != 0U) {
        return core::Error::make(core::ErrorCode::InvalidState, "La nación invitada ya pertenece a una coalición");
    }
    if (diplo_ != nullptr) {
        for (std::uint8_t m : col->members) {
            if (diplo_->is_at_war(m, invitee_nation)) {
                return core::Error::make(core::ErrorCode::InvalidState, "Existe guerra activa con un miembro de la coalición");
            }
        }
    }
    for (const auto& inv : invitations_) {
        if (inv.active && inv.coalition_id == coalition_id && inv.invitee_nation == invitee_nation) {
            if (out_invitation_id != nullptr) *out_invitation_id = inv.invitation_id;
            return core::Error::ok();
        }
    }

    CoalitionInvitation inv = {};
    inv.invitation_id = next_invitation_id_++;
    inv.coalition_id = coalition_id;
    inv.inviter_nation = inviter_nation;
    inv.invitee_nation = invitee_nation;
    inv.created_time = sim_->current_time();
    inv.expires_time = inv.created_time + std::max<std::int64_t>(simulation::kSecondsPerDay, config_.invitation_expire_seconds);
    inv.active = true;
    invitations_.push_back(inv);
    ++diagnostics_.invitations_sent;

    schedule_coalition_sync(inv.expires_time);
    if (out_invitation_id != nullptr) *out_invitation_id = inv.invitation_id;
    set_status_message("Invitación enviada a %s.", world_->nations[invitee_nation].name.c_str());
    return core::Error::ok();
}

core::Error CoalitionVictorySystem::accept_invitation(
    std::uint32_t invitation_id,
    std::uint8_t actor_nation) noexcept {
    if (!initialized_ || world_ == nullptr || sim_ == nullptr) {
        return core::Error::make(core::ErrorCode::InvalidState, "Sistema no inicializado");
    }
    CoalitionInvitation* found = nullptr;
    for (auto& inv : invitations_) {
        if (inv.invitation_id == invitation_id && inv.active) {
            found = &inv;
            break;
        }
    }
    if (found == nullptr) {
        return core::Error::make(core::ErrorCode::FileNotFound, "Invitación activa no encontrada");
    }
    if (found->invitee_nation != actor_nation) {
        return core::Error::make(core::ErrorCode::InvalidState, "Solo la nación invitada puede aceptar");
    }
    if (sim_->current_time() >= found->expires_time) {
        found->active = false;
        return core::Error::make(core::ErrorCode::InvalidState, "La invitación ha expirado");
    }
    if (nation_states_[actor_nation].coalition_id != 0U || !is_nation_alive(actor_nation)) {
        found->active = false;
        return core::Error::make(core::ErrorCode::InvalidState, "La nación ya pertenece a otra coalición o fue anexada");
    }

    Coalition* col = find_coalition_mut(found->coalition_id);
    if (col == nullptr || col->status != CoalitionStatus::Active) {
        found->active = false;
        return core::Error::make(core::ErrorCode::InvalidState, "La coalición ya fue disuelta");
    }
    if (col->members.size() >= config_.max_coalition_members) {
        found->active = false;
        return core::Error::make(core::ErrorCode::InvalidState, "La coalición alcanzó su límite de miembros");
    }
    if (diplo_ != nullptr) {
        for (std::uint8_t m : col->members) {
            if (diplo_->is_at_war(m, actor_nation)) {
                return core::Error::make(core::ErrorCode::InvalidState, "En guerra con un miembro de la coalición");
            }
        }
    }

    found->active = false;
    col->members.push_back(actor_nation);
    nation_states_[actor_nation].coalition_id = col->coalition_id;
    ++diagnostics_.invitations_accepted;

    // Desactivar otras invitaciones pendientes a esta nación.
    for (auto& other : invitations_) {
        if (other.active && other.invitee_nation == actor_nation) {
            other.active = false;
        }
    }

    if (config_.sync_diplomacy_on_coalition_join) {
        sync_coalition_diplomacy_on_join(*col, actor_nation, sim_->current_time());
    }
    refresh_coalition_aggregates_and_dissolutions(sim_->current_time());
    rebuild_rankings();
    set_status_message("%s se unió a %s.", world_->nations[actor_nation].name.c_str(), col->name);
    return core::Error::ok();
}

core::Error CoalitionVictorySystem::reject_invitation(
    std::uint32_t invitation_id,
    std::uint8_t actor_nation) noexcept {
    if (!initialized_) return core::Error::make(core::ErrorCode::InvalidState, "Sistema no inicializado");
    for (auto& inv : invitations_) {
        if (inv.invitation_id == invitation_id && inv.active) {
            if (inv.invitee_nation != actor_nation) {
                return core::Error::make(core::ErrorCode::InvalidState, "Solo el destinatario puede rechazar");
            }
            inv.active = false;
            set_status_message("Invitación rechazada.");
            return core::Error::ok();
        }
    }
    return core::Error::make(core::ErrorCode::FileNotFound, "Invitación no encontrada");
}

core::Error CoalitionVictorySystem::leave_coalition(
    std::uint8_t member_nation,
    const char* reason_es) noexcept {
    if (!initialized_ || sim_ == nullptr || world_ == nullptr) {
        return core::Error::make(core::ErrorCode::InvalidState, "Sistema no inicializado");
    }
    if (member_nation >= nation_states_.size() || nation_states_[member_nation].coalition_id == 0U) {
        return core::Error::make(core::ErrorCode::FileNotFound, "La nación no pertenece a ninguna coalición");
    }
    Coalition* col = find_coalition_mut(nation_states_[member_nation].coalition_id);
    if (col == nullptr || col->status != CoalitionStatus::Active) {
        nation_states_[member_nation].coalition_id = 0U;
        return core::Error::make(core::ErrorCode::InvalidState, "Coalición inactiva");
    }

    auto it = std::find(col->members.begin(), col->members.end(), member_nation);
    if (it != col->members.end()) {
        col->members.erase(it);
    }
    nation_states_[member_nation].coalition_id = 0U;
    ++diagnostics_.members_left;

    if (diplo_ != nullptr) {
        for (std::uint8_t rem : col->members) {
            diplo_->adjust_opinion_and_trust(member_nation, rem, -14, -10);
            detach_coalition_pair(diplo_, member_nation, rem, false);
        }
    }

    if (col->leader_nation == member_nation) {
        if (!col->members.empty()) {
            std::uint8_t best = col->members.front();
            for (std::uint8_t m : col->members) {
                if (nation_states_[m].victory_points > nation_states_[best].victory_points) {
                    best = m;
                }
            }
            col->leader_nation = best;
        }
    }

    if (col->members.size() < config_.min_coalition_members) {
        // Disolución automática si queda por debajo del mínimo tras haber tenido miembros suficientes
        // o si ya estaba en ciclo operativo con < mínimo. Nota: si una coalición recién creada solo tenía
        // 1 fundador y nunca llegó a 2, permitir disolución explícita o tras expiración; si ya tenía >=2 y baja a 1:
        col->status = CoalitionStatus::Dissolved;
        col->dissolved_time = sim_->current_time();
        copy_cstr(col->dissolve_reason, sizeof(col->dissolve_reason),
                   (reason_es != nullptr && reason_es[0] != '\0')
                       ? reason_es
                       : "Disuelta por abandono de miembro bajo el mínimo.");
        for (std::size_t i = 0U; i < col->members.size(); ++i) {
            for (std::size_t j = i + 1U; j < col->members.size(); ++j) {
                detach_coalition_pair(diplo_, col->members[i], col->members[j], false);
            }
        }
        for (std::uint8_t rem : col->members) {
            nation_states_[rem].coalition_id = 0U;
        }
        col->members.clear();
        ++diagnostics_.coalitions_dissolved;
    }

    refresh_coalition_aggregates_and_dissolutions(sim_->current_time());
    rebuild_rankings();
    set_status_message("%s abandonó su coalición.", world_->nations[member_nation].name.c_str());
    return core::Error::ok();
}

core::Error CoalitionVictorySystem::expel_member(
    std::uint8_t leader_nation,
    std::uint8_t target_member,
    const char* reason_es) noexcept {
    if (!initialized_ || sim_ == nullptr || world_ == nullptr) {
        return core::Error::make(core::ErrorCode::InvalidState, "Sistema no inicializado");
    }
    if (leader_nation >= nation_states_.size() || nation_states_[leader_nation].coalition_id == 0U) {
        return core::Error::make(core::ErrorCode::FileNotFound, "El líder no pertenece a ninguna coalición");
    }
    Coalition* col = find_coalition_mut(nation_states_[leader_nation].coalition_id);
    if (col == nullptr || col->status != CoalitionStatus::Active || col->leader_nation != leader_nation) {
        return core::Error::make(core::ErrorCode::InvalidState, "Solo el líder activo puede expulsar miembros");
    }
    if (target_member == leader_nation) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "El líder no puede expulsarse a sí mismo; use abandonar o disolver");
    }
    auto it = std::find(col->members.begin(), col->members.end(), target_member);
    if (it == col->members.end()) {
        return core::Error::make(core::ErrorCode::FileNotFound, "El objetivo no pertenece a la coalición");
    }

    col->members.erase(it);
    nation_states_[target_member].coalition_id = 0U;
    ++diagnostics_.members_expelled;

    if (diplo_ != nullptr) {
        for (std::uint8_t rem : col->members) {
            diplo_->adjust_opinion_and_trust(rem, target_member, -24, -18);
            detach_coalition_pair(diplo_, rem, target_member, true);
        }
    }

    if (col->members.size() < config_.min_coalition_members) {
        col->status = CoalitionStatus::Dissolved;
        col->dissolved_time = sim_->current_time();
        copy_cstr(col->dissolve_reason, sizeof(col->dissolve_reason),
                   (reason_es != nullptr && reason_es[0] != '\0')
                       ? reason_es
                       : "Disuelta tras expulsión al quedar bajo el mínimo de miembros.");
        for (std::size_t i = 0U; i < col->members.size(); ++i) {
            for (std::size_t j = i + 1U; j < col->members.size(); ++j) {
                detach_coalition_pair(diplo_, col->members[i], col->members[j], false);
            }
        }
        for (std::uint8_t rem : col->members) {
            nation_states_[rem].coalition_id = 0U;
        }
        col->members.clear();
        ++diagnostics_.coalitions_dissolved;
    }

    refresh_coalition_aggregates_and_dissolutions(sim_->current_time());
    rebuild_rankings();
    set_status_message("%s expulsado de la coalición.", world_->nations[target_member].name.c_str());
    return core::Error::ok();
}

core::Error CoalitionVictorySystem::dissolve_coalition(
    std::uint32_t coalition_id,
    std::uint8_t actor_nation,
    const char* reason_es) noexcept {
    if (!initialized_ || sim_ == nullptr) {
        return core::Error::make(core::ErrorCode::InvalidState, "Sistema no inicializado");
    }
    Coalition* col = find_coalition_mut(coalition_id);
    if (col == nullptr || col->status != CoalitionStatus::Active) {
        return core::Error::make(core::ErrorCode::FileNotFound, "Coalición activa no encontrada");
    }
    if (col->leader_nation != actor_nation) {
        return core::Error::make(core::ErrorCode::InvalidState, "Solo el líder puede disolver la coalición");
    }
    col->status = CoalitionStatus::Dissolved;
    col->dissolved_time = sim_->current_time();
    copy_cstr(col->dissolve_reason, sizeof(col->dissolve_reason),
               (reason_es != nullptr && reason_es[0] != '\0') ? reason_es : "Disuelta por el liderazgo.");
    for (std::size_t i = 0U; i < col->members.size(); ++i) {
        for (std::size_t j = i + 1U; j < col->members.size(); ++j) {
            detach_coalition_pair(diplo_, col->members[i], col->members[j], false);
        }
    }
    for (std::uint8_t m : col->members) {
        if (m < nation_states_.size()) {
            nation_states_[m].coalition_id = 0U;
        }
    }
    col->members.clear();
    for (auto& inv : invitations_) {
        if (inv.active && inv.coalition_id == coalition_id) {
            inv.active = false;
        }
    }
    ++diagnostics_.coalitions_dissolved;
    rebuild_rankings();
    set_status_message("Coalición %s disuelta.", col->name);
    return core::Error::ok();
}

core::Error CoalitionVictorySystem::set_coordinated_target(
    std::uint32_t coalition_id,
    std::uint8_t actor_nation,
    std::uint8_t target_nation,
    std::uint16_t target_province,
    bool mutual_defense,
    bool share_intel) noexcept {
    if (!initialized_ || world_ == nullptr) {
        return core::Error::make(core::ErrorCode::InvalidState, "Sistema no inicializado");
    }
    Coalition* col = find_coalition_mut(coalition_id);
    if (col == nullptr || col->status != CoalitionStatus::Active) {
        return core::Error::make(core::ErrorCode::FileNotFound, "Coalición activa no encontrada");
    }
    if (col->leader_nation != actor_nation) {
        return core::Error::make(core::ErrorCode::InvalidState, "Solo el líder fija el objetivo coordinado");
    }
    col->coordinated_target_nation = target_nation;
    col->coordinated_target_province = target_province;
    col->mutual_defense_pledged = mutual_defense;
    col->share_intel_pledged = share_intel;

    if (share_intel && diplo_ != nullptr && sim_ != nullptr) {
        for (std::uint8_t a : col->members) {
            for (std::uint8_t b : col->members) {
                if (a != b) {
                    diplo_->set_shared_intel(a, b, true, 0, "Coordinación de coalición");
                }
            }
        }
    }
    set_status_message("Objetivo estratégico coordinado actualizado.");
    return core::Error::ok();
}

const NationVictoryState* CoalitionVictorySystem::nation_state(std::uint8_t nation_id) const noexcept {
    if (nation_id >= nation_states_.size()) return nullptr;
    return &nation_states_[nation_id];
}

const Coalition* CoalitionVictorySystem::find_coalition(std::uint32_t coalition_id) const noexcept {
    for (const auto& c : coalitions_) {
        if (c.coalition_id == coalition_id) return &c;
    }
    return nullptr;
}

Coalition* CoalitionVictorySystem::find_coalition_mut(std::uint32_t coalition_id) noexcept {
    for (auto& c : coalitions_) {
        if (c.coalition_id == coalition_id) return &c;
    }
    return nullptr;
}

const Coalition* CoalitionVictorySystem::nation_coalition(std::uint8_t nation_id) const noexcept {
    if (nation_id >= nation_states_.size()) return nullptr;
    const std::uint32_t cid = nation_states_[nation_id].coalition_id;
    if (cid == 0U) return nullptr;
    return find_coalition(cid);
}

std::vector<const Coalition*> CoalitionVictorySystem::active_coalitions() const {
    std::vector<const Coalition*> out;
    for (const auto& c : coalitions_) {
        if (c.status == CoalitionStatus::Active) {
            out.push_back(&c);
        }
    }
    return out;
}

std::vector<CoalitionInvitation> CoalitionVictorySystem::pending_invitations_for(std::uint8_t nation_id) const {
    std::vector<CoalitionInvitation> out;
    for (const auto& inv : invitations_) {
        if (inv.active && inv.invitee_nation == nation_id) {
            out.push_back(inv);
        }
    }
    return out;
}

std::size_t CoalitionVictorySystem::active_coalition_count() const noexcept {
    std::size_t cnt = 0U;
    for (const auto& c : coalitions_) {
        if (c.status == CoalitionStatus::Active) ++cnt;
    }
    return cnt;
}

bool CoalitionVictorySystem::is_nation_alive(std::uint8_t nation_id) const noexcept {
    if (world_ == nullptr || nation_id >= world_->nations.size()) return false;
    for (const auto& p : world_->provinces) {
        if (p.nation_id == nation_id) return true;
    }
    return false;
}

void CoalitionVictorySystem::recompute_power_indices(simulation::WorldTime /*now*/) noexcept {
    if (world_ == nullptr) return;
    const std::size_t n_count = nation_states_.size();
    const std::int32_t total_provinces = std::max<std::int32_t>(1, static_cast<std::int32_t>(world_->provinces.size()));

    std::vector<std::int32_t> prov_cnt(n_count, 0);
    std::vector<std::int32_t> core_cnt(n_count, 0);
    std::vector<std::int32_t> morale_sum(n_count, 0);
    std::vector<std::int32_t> revolt_sum(n_count, 0);
    std::vector<std::int32_t> bld_levels_sum(n_count, 0);
    std::vector<std::int32_t> bld_active_sum(n_count, 0);

    for (std::size_t pid = 0U; pid < world_->provinces.size(); ++pid) {
        const std::uint8_t owner = world_->provinces[pid].nation_id;
        if (owner >= n_count) continue;
        ++prov_cnt[owner];
        if (pm_ != nullptr) {
            const auto* ps = pm_->province_state(static_cast<std::uint16_t>(pid));
            if (ps != nullptr) {
                if (ps->core_nation_id == owner) ++core_cnt[owner];
                morale_sum[owner] += ps->morale;
                revolt_sum[owner] += ps->revolt_risk_pct;
                for (std::size_t s = 1U; s < province::kMaxProvinceParcels; ++s) {
                    const auto& sl = ps->slots[s];
                    if (sl.is_active()) {
                        bld_levels_sum[owner] += static_cast<std::int32_t>(sl.level);
                        ++bld_active_sum[owner];
                    }
                }
            } else {
                morale_sum[owner] += 75;
            }
        } else {
            morale_sum[owner] += 75;
        }
    }

    std::vector<std::int64_t> mil_power(n_count, 0);
    if (mil_ != nullptr) {
        for (const auto& a : mil_->armies()) {
            if (a.owner_nation < n_count && a.is_alive()) {
                const auto br = mil_->evaluate_army_strength(a.id, true, a.location_province);
                mil_power[a.owner_nation] += static_cast<std::int64_t>(br.effective_attack + br.effective_defense);
            }
        }
    }

    for (std::size_t nid = 0U; nid < n_count; ++nid) {
        NationVictoryState& ns = nation_states_[nid];
        ns.province_count = prov_cnt[nid];
        ns.peak_provinces = std::max(ns.peak_provinces, ns.province_count);
        ns.alive = (ns.province_count > 0);
        ns.territory_share_pct = clamp_val((ns.province_count * 100) / total_provinces, 0, 100);

        if (!ns.alive) {
            ns.power = PowerIndexBreakdown{};
            continue;
        }

        const std::uint8_t u8_nid = static_cast<std::uint8_t>(nid);
        PowerIndexBreakdown pb = {};

        // 1. Territorio (provincias, núcleos propios, capital y cuota)
        const bool has_cap = (pm_ != nullptr) && (pm_->nation_capital(u8_nid) != world::kNoProvince);
        pb.territory_score = ns.province_count * 12 + core_cnt[nid] * 4 + (has_cap ? 18 : 0) + ns.territory_share_pct * 3;

        // 2. Moral provincial media (0..90)
        const std::int32_t avg_morale = morale_sum[nid] / std::max(1, ns.province_count);
        pb.morale_score = clamp_val((avg_morale * 90) / 100, 0, 90);

        // 3. Desarrollo de edificios
        pb.building_score = clamp_val(bld_levels_sum[nid] * 4 + bld_active_sum[nid] * 2, 0, 260);

        // 4. Economía (salud, solvencia, balance, ausencia de escasez crónica)
        if (econ_ != nullptr) {
            const auto* ne = econ_->nation_economy(u8_nid);
            if (ne != nullptr) {
                std::int32_t ec = ne->economic_health_pct / 2; // 0..50
                if (!ne->any_shortage) ec += 15;
                if (ne->balance > 0) {
                    ec += clamp_val(static_cast<std::int32_t>(ne->balance / 80LL), 0, 45);
                }
                ec -= clamp_val(static_cast<std::int32_t>(ne->money_deficit_streak) * 5, 0, 30);
                pb.economy_score = clamp_val(ec, 0, 140);
            }
        }

        // 5. Capacidad militar
        pb.military_score = clamp_val(static_cast<std::int32_t>(mil_power[nid] / 10LL), 0, 260);

        // 6. Estabilidad interna y reputación
        std::int32_t stab = avg_morale / 2; // 0..50
        const std::int32_t avg_revolt = revolt_sum[nid] / std::max(1, ns.province_count);
        stab -= clamp_val(avg_revolt / 3, 0, 30);
        if (diplo_ != nullptr) {
            const std::int32_t pop = diplo_->global_popularity(u8_nid);
            stab += clamp_val(pop / 3, -15, 35);
            stab -= clamp_val(static_cast<std::int32_t>(diplo_->count_active_wars(u8_nid)) * 4, 0, 20);
        }
        if (politics_ != nullptr && politics_->is_initialized()) {
            const auto& np = politics_->nation_politics(u8_nid);
            stab -= clamp_val((np.independence_unrest_x10 / 10) / 4, 0, 25);
        }
        pb.stability_score = clamp_val(stab, 0, 120);

        // 7. Factor diplomático y estatus soberano
        std::int32_t dip = 10;
        if (diplo_ != nullptr) {
            dip += clamp_val(static_cast<std::int32_t>(diplo_->count_allies(u8_nid)) * 10, 0, 40);
            std::int32_t friendly_count = 0;
            for (std::size_t other = 0U; other < n_count; ++other) {
                if (other == nid || !is_nation_alive(static_cast<std::uint8_t>(other))) continue;
                if (diplo_->relation(u8_nid, static_cast<std::uint8_t>(other)).opinion >= 25) {
                    ++friendly_count;
                }
            }
            dip += clamp_val(friendly_count * 3, 0, 24);
        }
        if (politics_ != nullptr && politics_->is_initialized()) {
            const auto& np = politics_->nation_politics(u8_nid);
            if (np.suzerain_nation == world::kNoNation) {
                dip += 12;
            } else {
                dip = std::max(0, dip - 10);
            }
            dip += clamp_val(static_cast<std::int32_t>(politics_->dependents_of(u8_nid).size()) * 8, 0, 24);
        }
        pb.diplomatic_score = clamp_val(dip, 0, 110);

        pb.total_power_index = pb.territory_score + pb.morale_score + pb.building_score +
                               pb.economy_score + pb.military_score + pb.stability_score +
                               pb.diplomatic_score;
        ns.power = pb;
        ns.peak_power_index = std::max(ns.peak_power_index, pb.total_power_index);
    }
}

void CoalitionVictorySystem::refresh_coalition_aggregates_and_dissolutions(simulation::WorldTime now) noexcept {
    for (auto& col : coalitions_) {
        if (col.status != CoalitionStatus::Active) continue;

        // Limpiar miembros anexados.
        std::vector<std::uint8_t> living;
        living.reserve(col.members.size());
        for (std::uint8_t m : col.members) {
            if (m < nation_states_.size() && nation_states_[m].alive) {
                living.push_back(m);
            } else if (m < nation_states_.size()) {
                nation_states_[m].coalition_id = 0U;
            }
        }
        col.members.swap(living);

        // Comprobar guerra interna entre miembros -> disolución inmediata.
        bool internal_war = false;
        if (diplo_ != nullptr) {
            for (std::size_t i = 0U; i < col.members.size() && !internal_war; ++i) {
                for (std::size_t j = i + 1U; j < col.members.size(); ++j) {
                    if (diplo_->is_at_war(col.members[i], col.members[j])) {
                        internal_war = true;
                        break;
                    }
                }
            }
        }

        bool leader_lost = (col.leader_nation >= nation_states_.size()) || !nation_states_[col.leader_nation].alive;
        if (!internal_war && leader_lost) {
            if (!config_.dissolve_on_leader_fall_if_no_successor && col.members.size() >= config_.min_coalition_members) {
                std::uint8_t succ = col.members.front();
                for (std::uint8_t m : col.members) {
                    if (nation_states_[m].victory_points > nation_states_[succ].victory_points) succ = m;
                }
                col.leader_nation = succ;
                leader_lost = false;
            } else if (config_.dissolve_on_leader_fall_if_no_successor && col.members.size() >= config_.min_coalition_members) {
                // Sucesión al miembro con más poder si sobrevive un núcleo válido.
                std::uint8_t succ = col.members.front();
                for (std::uint8_t m : col.members) {
                    if (nation_states_[m].power.total_power_index > nation_states_[succ].power.total_power_index) succ = m;
                }
                col.leader_nation = succ;
                leader_lost = false;
            }
        }

        const bool below_min_after_active = (col.members.size() < config_.min_coalition_members) &&
                                            ((now - col.formed_time) >= config_.invitation_expire_seconds || leader_lost);

        if (internal_war || col.members.empty() || below_min_after_active) {
            col.status = CoalitionStatus::Dissolved;
            col.dissolved_time = now;
            if (internal_war) {
                copy_cstr(col.dissolve_reason, sizeof(col.dissolve_reason),
                           "Fractura interna por conflicto armado entre miembros.");
            } else if (col.members.empty()) {
                copy_cstr(col.dissolve_reason, sizeof(col.dissolve_reason),
                           "Todos los miembros fueron eliminados.");
            } else {
                copy_cstr(col.dissolve_reason, sizeof(col.dissolve_reason),
                           "Miembros insuficientes para sostener la coalición.");
            }
            for (std::size_t i = 0U; i < col.members.size(); ++i) {
                for (std::size_t j = i + 1U; j < col.members.size(); ++j) {
                    detach_coalition_pair(diplo_, col.members[i], col.members[j], internal_war);
                }
            }
            for (std::uint8_t m : col.members) {
                if (m < nation_states_.size()) {
                    nation_states_[m].coalition_id = 0U;
                }
            }
            col.members.clear();
            ++diagnostics_.coalitions_dissolved;
            continue;
        }

        std::int32_t sum_power = 0;
        std::int32_t sum_vp = 0;
        std::int32_t sum_provs = 0;
        for (std::uint8_t m : col.members) {
            nation_states_[m].coalition_id = col.coalition_id;
            sum_power += nation_states_[m].power.total_power_index;
            sum_vp += nation_states_[m].victory_points;
            sum_provs += nation_states_[m].province_count;
        }
        const std::int32_t total_provs_c = std::max<std::int32_t>(
            1, world_ != nullptr ? static_cast<std::int32_t>(world_->provinces.size()) : 1);
        col.combined_power_index = sum_power;
        col.combined_victory_points = sum_vp;
        col.combined_territory_pct = clamp_val((sum_provs * 100) / total_provs_c, 0, 100);
    }
}

void CoalitionVictorySystem::rebuild_rankings() noexcept {
    national_ranking_.clear();
    national_ranking_.reserve(nation_states_.size());
    for (const auto& ns : nation_states_) {
        NationRankingEntry e = {};
        e.nation_id = ns.nation_id;
        e.coalition_id = ns.coalition_id;
        e.power_index = ns.power.total_power_index;
        e.victory_points = ns.victory_points;
        e.province_count = ns.province_count;
        e.territory_share_pct = ns.territory_share_pct;
        e.breakdown = ns.power;
        national_ranking_.push_back(e);
    }

    std::sort(national_ranking_.begin(), national_ranking_.end(),
              [](const NationRankingEntry& a, const NationRankingEntry& b) noexcept {
                  if ((a.province_count > 0) != (b.province_count > 0)) {
                      return a.province_count > b.province_count;
                  }
                  if (a.victory_points != b.victory_points) {
                      return a.victory_points > b.victory_points;
                  }
                  if (a.power_index != b.power_index) {
                      return a.power_index > b.power_index;
                  }
                  return a.nation_id < b.nation_id;
              });

    for (std::size_t idx = 0U; idx < national_ranking_.size(); ++idx) {
        const std::int32_t new_rank = static_cast<std::int32_t>(idx + 1U);
        NationVictoryState& ns = nation_states_[national_ranking_[idx].nation_id];
        if (ns.current_rank == 0) {
            ns.previous_rank = new_rank;
            ns.rank_delta = 0;
        } else {
            ns.previous_rank = ns.current_rank;
            ns.rank_delta = ns.previous_rank - new_rank;
        }
        ns.current_rank = new_rank;
        national_ranking_[idx].rank = new_rank;
        national_ranking_[idx].rank_delta = ns.rank_delta;
    }

    coalition_ranking_.clear();
    for (const auto& col : coalitions_) {
        if (col.status != CoalitionStatus::Active) continue;
        CoalitionRankingEntry ce = {};
        ce.coalition_id = col.coalition_id;
        ce.leader_nation = col.leader_nation;
        ce.active_member_count = col.members.size();
        ce.combined_power_index = col.combined_power_index;
        ce.combined_victory_points = col.combined_victory_points;
        ce.combined_territory_pct = col.combined_territory_pct;
        copy_cstr(ce.name, sizeof(ce.name), col.name);
        coalition_ranking_.push_back(ce);
    }

    std::sort(coalition_ranking_.begin(), coalition_ranking_.end(),
              [](const CoalitionRankingEntry& a, const CoalitionRankingEntry& b) noexcept {
                  if (a.combined_victory_points != b.combined_victory_points) {
                      return a.combined_victory_points > b.combined_victory_points;
                  }
                  if (a.combined_power_index != b.combined_power_index) {
                      return a.combined_power_index > b.combined_power_index;
                  }
                  return a.coalition_id < b.coalition_id;
              });

    for (std::size_t idx = 0U; idx < coalition_ranking_.size(); ++idx) {
        coalition_ranking_[idx].rank = static_cast<std::int32_t>(idx + 1U);
    }

    if (player_nation_id_ < nation_states_.size()) {
        const auto& pns = nation_states_[player_nation_id_];
        summary_.player_nation = player_nation_id_;
        summary_.player_final_rank = pns.current_rank;
        summary_.player_victory_points = pns.victory_points;
        summary_.player_power_index = pns.power.total_power_index;
        summary_.player_peak_power = pns.peak_power_index;
        summary_.player_peak_provinces = pns.peak_provinces;
    }
    if (sim_ != nullptr) {
        summary_.elapsed_days = static_cast<std::int32_t>(
            std::max<std::int64_t>(0, (sim_->current_time() - start_time_) / simulation::kSecondsPerDay));
    }
}

void CoalitionVictorySystem::evaluate_campaign_outcome(simulation::WorldTime now) noexcept {
    if (world_ == nullptr || summary_.ended) return;

    const std::int32_t elapsed_days = static_cast<std::int32_t>(
        std::max<std::int64_t>(0, (now - start_time_) / simulation::kSecondsPerDay));
    summary_.elapsed_days = elapsed_days;

    // 1. Derrota inmediata por anexión total del jugador.
    if (player_nation_id_ < nation_states_.size() && !nation_states_[player_nation_id_].alive) {
        std::uint8_t top_nation = (!national_ranking_.empty()) ? national_ranking_.front().nation_id : world::kNoNation;
        const char* winner_name = (top_nation < world_->nations.size()) ? world_->nations[top_nation].name.c_str() : "Rival";
        finalize_campaign(CampaignOutcome::DefeatEliminated, top_nation, 0U, winner_name,
                          "Tu nación perdió todas sus provincias y fue anexada.", now);
        return;
    }

    const bool min_days_ok = (elapsed_days >= config_.min_campaign_days_for_victory);

    // 2. Verificar victoria nacional multipilar (anti-acumulación de una sola variable).
    if (config_.enable_solo_victory && min_days_ok) {
        for (const auto& entry : national_ranking_) {
            NationVictoryState& ns = nation_states_[entry.nation_id];
            if (!ns.alive) continue;
            bool sovereign = true;
            if (politics_ != nullptr && politics_->is_initialized()) {
                sovereign = (politics_->nation_politics(ns.nation_id).suzerain_nation == world::kNoNation);
            }
            const bool meets = sovereign &&
                               (ns.victory_points >= config_.solo_vp_target) &&
                               (ns.territory_share_pct >= config_.solo_min_territory_pct) &&
                               (ns.power.military_score >= config_.min_military_pillar_score) &&
                               (ns.power.stability_score >= config_.min_stability_pillar_score);
            if (meets) {
                ++ns.consecutive_qualified_cycles;
                if (ns.consecutive_qualified_cycles >= std::max<std::int32_t>(1, config_.required_hold_cycles)) {
                    const char* wname = world_->nations[ns.nation_id].name.c_str();
                    const CampaignOutcome out = (ns.nation_id == player_nation_id_ || player_nation_id_ == 0xFFU)
                                                    ? CampaignOutcome::VictorySolo
                                                    : CampaignOutcome::DefeatRivalVictory;
                    char msg[144];
                    if (config_.solo_min_territory_pct >= 100) {
                        std::snprintf(msg, sizeof(msg),
                                      "%s conquistó el 100%% del mapa en victoria individual (%d PV).",
                                      wname, ns.victory_points);
                    } else {
                        std::snprintf(msg, sizeof(msg),
                                      "%s alcanzó hegemonía equilibrada (%d PV, %d%% territorio).",
                                      wname, ns.victory_points, ns.territory_share_pct);
                    }
                    finalize_campaign(out, ns.nation_id, ns.coalition_id, wname, msg, now);
                    return;
                }
            } else {
                ns.consecutive_qualified_cycles = 0;
            }
        }
    }

    // 3. Verificar victoria conjunta de coalición (>= 2 miembros activos con aportación real).
    if (config_.enable_coalition_victory && min_days_ok) {
        for (const auto& ce : coalition_ranking_) {
            const Coalition* col = find_coalition(ce.coalition_id);
            if (col == nullptr || col->status != CoalitionStatus::Active) continue;
            if (col->members.size() < config_.min_coalition_members) continue;
            if (col->combined_victory_points < config_.coalition_vp_target) continue;
            if (col->combined_territory_pct < config_.coalition_min_territory_pct) continue;

            std::size_t substantial_members = 0U;
            bool player_in_coalition = false;
            std::int32_t sum_mil = 0;
            std::int32_t sum_stab = 0;
            for (std::uint8_t m : col->members) {
                if (m == player_nation_id_) player_in_coalition = true;
                const auto& mns = nation_states_[m];
                sum_mil += mns.power.military_score;
                sum_stab += mns.power.stability_score;
                const std::int32_t share_pct = (col->combined_victory_points > 0)
                    ? ((mns.victory_points * 100) / col->combined_victory_points)
                    : 0;
                if (share_pct >= config_.min_coalition_member_share_pct) {
                    ++substantial_members;
                }
            }
            const std::int32_t avg_stab = sum_stab / std::max<std::int32_t>(1, static_cast<std::int32_t>(col->members.size()));
            if (substantial_members >= 2U &&
                sum_mil >= config_.min_military_pillar_score &&
                avg_stab >= config_.min_stability_pillar_score) {
                const CampaignOutcome out = (player_in_coalition || player_nation_id_ == 0xFFU)
                                                ? CampaignOutcome::VictoryCoalition
                                                : CampaignOutcome::DefeatRivalVictory;
                char msg[144];
                if (config_.coalition_min_territory_pct >= 100) {
                    std::snprintf(msg, sizeof(msg),
                                  "Coalición %s conquistó el 100%% del mapa en victoria conjunta (%d PV).",
                                  col->name, col->combined_victory_points);
                } else {
                    std::snprintf(msg, sizeof(msg),
                                  "Coalición %s logró victoria conjunta (%d PV, %d%% territorio).",
                                  col->name, col->combined_victory_points, col->combined_territory_pct);
                }
                finalize_campaign(out, col->leader_nation, col->coalition_id, col->name, msg, now);
                return;
            }
        }
    }

    // 4. Límite temporal configurable de campaña.
    if (config_.enable_time_limit_victory && config_.max_campaign_days > 0 &&
        elapsed_days >= config_.max_campaign_days && !national_ranking_.empty()) {
        const auto& top = national_ranking_.front();
        const char* wname = world_->nations[top.nation_id].name.c_str();
        const CampaignOutcome out = (top.nation_id == player_nation_id_)
                                        ? CampaignOutcome::VictoryTimeLimit
                                        : CampaignOutcome::DefeatRivalVictory;
        char msg[144];
        std::snprintf(msg, sizeof(msg),
                      "Límite de campaña alcanzado (%d días). Líder: %s (%d PV).",
                      elapsed_days, wname, top.victory_points);
        finalize_campaign(out, top.nation_id, top.coalition_id, wname, msg, now);
    }
}

void CoalitionVictorySystem::finalize_campaign(
    CampaignOutcome outcome,
    std::uint8_t winner_nation,
    std::uint32_t winner_coalition_id,
    const char* winner_label_es,
    const char* reason_es,
    simulation::WorldTime now) noexcept {
    summary_.outcome = outcome;
    summary_.ended = true;
    summary_.winner_nation = winner_nation;
    summary_.winner_coalition_id = winner_coalition_id;
    summary_.player_nation = player_nation_id_;
    if (player_nation_id_ < nation_states_.size()) {
        const auto& pns = nation_states_[player_nation_id_];
        summary_.player_final_rank = pns.current_rank;
        summary_.player_victory_points = pns.victory_points;
        summary_.player_power_index = pns.power.total_power_index;
        summary_.player_peak_power = pns.peak_power_index;
        summary_.player_peak_provinces = pns.peak_provinces;
    }
    summary_.ended_time = now;
    copy_cstr(summary_.winner_label, sizeof(summary_.winner_label), winner_label_es);
    copy_cstr(summary_.end_reason_es, sizeof(summary_.end_reason_es), reason_es);

    CampaignResultRecord rec = {};
    rec.record_id = next_history_record_id_++;
    rec.outcome = outcome;
    rec.player_nation = summary_.player_nation;
    rec.winner_nation = winner_nation;
    rec.winner_coalition_id = winner_coalition_id;
    rec.player_rank = summary_.player_final_rank;
    rec.player_vp = summary_.player_victory_points;
    rec.player_power = summary_.player_power_index;
    rec.elapsed_days = summary_.elapsed_days;
    rec.recorded_time = now;
    copy_cstr(rec.winner_label, sizeof(rec.winner_label), summary_.winner_label);
    copy_cstr(rec.summary_es, sizeof(rec.summary_es), summary_.end_reason_es);
    if (result_history_.size() >= kMaxCampaignHistoryRecords) {
        result_history_.erase(result_history_.begin());
    }
    result_history_.push_back(rec);
    set_status_message("%s: %s", campaign_outcome_es(outcome), summary_.end_reason_es);
}

void CoalitionVictorySystem::sync_coalition_diplomacy_on_join(
    Coalition& col,
    std::uint8_t new_member,
    simulation::WorldTime /*now*/) noexcept {
    if (diplo_ == nullptr) return;
    for (std::uint8_t m : col.members) {
        if (m == new_member) continue;
        const auto& cur_rel = diplo_->relation(new_member, m);
        const std::int32_t next_op = clamp_val(std::max<std::int32_t>(cur_rel.opinion + 18, 25), -100, 100);
        const std::int32_t next_tr = clamp_val(std::max<std::int32_t>(cur_rel.trust + 12, 62), 0, 100);
        if (!diplo_->is_at_war(new_member, m)) {
            diplo_->set_relation_direct(new_member, m, ai::DiplomaticState::Alliance, next_op, next_tr);
        }
        diplo_->set_right_of_passage(new_member, m, true, 0, "Coalición estratégica");
        diplo_->set_right_of_passage(m, new_member, true, 0, "Coalición estratégica");
        diplo_->set_shared_vision(new_member, m, true, 0, "Coalición estratégica");
        diplo_->set_shared_vision(m, new_member, true, 0, "Coalición estratégica");
        if (col.share_intel_pledged) {
            diplo_->set_shared_intel(new_member, m, true, 0, "Coalición estratégica");
            diplo_->set_shared_intel(m, new_member, true, 0, "Coalición estratégica");
        }
    }
    // Reconciliar alianzas bilaterales previas fuera de la coalición para impedir redes contradictorias
    // (un miembro de coalición solo mantiene Alianza formal con sus socios del bloque).
    for (std::uint8_t cm : col.members) {
        for (std::size_t k = 0U; k < nation_states_.size(); ++k) {
            const auto ext = static_cast<std::uint8_t>(k);
            if (ext == cm) continue;
            if (std::find(col.members.begin(), col.members.end(), ext) != col.members.end()) continue;
            if (diplo_->are_allied(cm, ext)) {
                const auto& ext_rel = diplo_->relation(cm, ext);
                diplo_->set_relation_direct(cm, ext, ai::DiplomaticState::NonAggression,
                                            ext_rel.opinion, ext_rel.trust);
            }
        }
    }
}

void CoalitionVictorySystem::expire_old_invitations(simulation::WorldTime now) noexcept {
    for (auto& inv : invitations_) {
        if (inv.active && now >= inv.expires_time) {
            inv.active = false;
        }
    }
}

void CoalitionVictorySystem::schedule_next_score_tick(simulation::WorldTime from_time) noexcept {
    if (sim_ == nullptr) return;
    if (score_tick_event_id_ != simulation::kInvalidEventId) {
        sim_->cancel_event(score_tick_event_id_);
    }
    const simulation::WorldTime next_t = from_time + std::max<std::int64_t>(simulation::kSecondsPerHour, config_.scoring_interval_seconds);
    score_tick_event_id_ = sim_->schedule_event(
        next_t, kVictoryScoreTickEvent, kVictorySubsystemId, 0, 0, 0, "Ciclo estratégico de victoria");
    diagnostics_.next_score_event_id = score_tick_event_id_;
    diagnostics_.next_score_time = next_t;
}

void CoalitionVictorySystem::schedule_coalition_sync(simulation::WorldTime when) noexcept {
    if (sim_ == nullptr) return;
    if (sync_event_id_ != simulation::kInvalidEventId) {
        sim_->cancel_event(sync_event_id_);
    }
    sync_event_id_ = sim_->schedule_event(
        when, kCoalitionSyncEvent, kVictorySubsystemId, 0, 0, 0, "Sincronización de coaliciones");
}

void CoalitionVictorySystem::set_status_message(const char* fmt, ...) noexcept {
    std::va_list args;
    va_start(args, fmt);
    std::vsnprintf(last_message_, sizeof(last_message_), fmt, args);
    va_end(args);
}

std::string CoalitionVictorySystem::build_summary_report_es() const {
    if (!initialized_ || world_ == nullptr) {
        return "Sistema de coaliciones y victoria no inicializado.";
    }
    std::string out;
    char buf[256];
    std::snprintf(buf, sizeof(buf),
                  "=== CLASIFICACIÓN Y VICTORIA (Día %d | %s) ===\n",
                  summary_.elapsed_days, campaign_outcome_es(summary_.outcome));
    out += buf;
    const std::size_t top_n = std::min<std::size_t>(national_ranking_.size(), 8U);
    for (std::size_t i = 0U; i < top_n; ++i) {
        const auto& r = national_ranking_[i];
        std::snprintf(buf, sizeof(buf),
                      "#%d %s | PV=%d | Poder=%d (Terr=%d Mor=%d Edif=%d Eco=%d Mil=%d Est=%d Dip=%d)\n",
                      r.rank,
                      world_->nations[r.nation_id].name.c_str(),
                      r.victory_points,
                      r.power_index,
                      r.breakdown.territory_score,
                      r.breakdown.morale_score,
                      r.breakdown.building_score,
                      r.breakdown.economy_score,
                      r.breakdown.military_score,
                      r.breakdown.stability_score,
                      r.breakdown.diplomatic_score);
        out += buf;
    }
    std::snprintf(buf, sizeof(buf), "Coaliciones activas: %zu | Historial partidas: %zu\n",
                  coalition_ranking_.size(), result_history_.size());
    out += buf;
    return out;
}

std::uint64_t CoalitionVictorySystem::compute_checksum() const noexcept {
    std::uint64_t h = 0x564943544f525931ULL;
    hash_mix(h, static_cast<std::uint64_t>(player_nation_id_));
    hash_mix(h, static_cast<std::uint64_t>(summary_.outcome));
    hash_mix(h, static_cast<std::uint64_t>(summary_.ended ? 1U : 0U));
    hash_mix(h, static_cast<std::uint64_t>(nation_states_.size()));
    for (const auto& ns : nation_states_) {
        hash_mix(h, static_cast<std::uint64_t>(ns.nation_id));
        hash_mix(h, static_cast<std::uint64_t>(ns.coalition_id));
        hash_mix(h, static_cast<std::uint64_t>(ns.power.total_power_index));
        hash_mix(h, static_cast<std::uint64_t>(ns.victory_points));
        hash_mix(h, static_cast<std::uint64_t>(ns.consecutive_qualified_cycles));
    }
    hash_mix(h, static_cast<std::uint64_t>(coalitions_.size()));
    for (const auto& col : coalitions_) {
        hash_mix(h, static_cast<std::uint64_t>(col.coalition_id));
        hash_mix(h, static_cast<std::uint64_t>(col.status));
        hash_mix(h, static_cast<std::uint64_t>(col.leader_nation));
        hash_mix(h, static_cast<std::uint64_t>(col.members.size()));
    }
    hash_mix(h, static_cast<std::uint64_t>(result_history_.size()));
    return h;
}

bool CoalitionVictorySystem::export_binary(std::vector<std::uint8_t>& out) const noexcept {
    if (!initialized_) return false;
    out.clear();
    VicWriter w(out);

    w.u32(kVicMagic);
    w.u16(kVicSchemaVersion);
    w.u8(player_nation_id_);
    w.u8(summary_.ended ? 1U : 0U);
    w.i64(start_time_);
    w.u32(next_coalition_id_);
    w.u32(next_invitation_id_);
    w.u32(next_history_record_id_);
    w.u64(score_tick_event_id_);
    w.u64(sync_event_id_);

    // Config
    w.i64(config_.scoring_interval_seconds);
    w.u32(static_cast<std::uint32_t>(config_.min_coalition_members));
    w.u32(static_cast<std::uint32_t>(config_.max_coalition_members));
    w.u32(static_cast<std::uint32_t>(config_.max_active_coalitions));
    w.i32(config_.max_vp_gain_per_cycle);
    w.i64(config_.invitation_expire_seconds);
    w.u8(config_.dissolve_on_leader_fall_if_no_successor ? 1U : 0U);
    w.u8(config_.sync_diplomacy_on_coalition_join ? 1U : 0U);
    w.u8(config_.enable_solo_victory ? 1U : 0U);
    w.u8(config_.enable_coalition_victory ? 1U : 0U);
    w.u8(config_.enable_time_limit_victory ? 1U : 0U);
    w.i32(config_.solo_vp_target);
    w.i32(config_.coalition_vp_target);
    w.i32(config_.solo_min_territory_pct);
    w.i32(config_.coalition_min_territory_pct);
    w.i32(config_.min_military_pillar_score);
    w.i32(config_.min_stability_pillar_score);
    w.i32(config_.min_coalition_member_share_pct);
    w.i32(config_.min_campaign_days_for_victory);
    w.i32(config_.required_hold_cycles);
    w.i32(config_.max_campaign_days);

    // Nation states
    w.u16(static_cast<std::uint16_t>(nation_states_.size()));
    for (const auto& ns : nation_states_) {
        w.u8(ns.nation_id);
        w.u8(ns.alive ? 1U : 0U);
        w.i32(ns.province_count);
        w.i32(ns.peak_provinces);
        w.i32(ns.territory_share_pct);
        w.u32(ns.coalition_id);
        w.i32(ns.power.territory_score);
        w.i32(ns.power.morale_score);
        w.i32(ns.power.building_score);
        w.i32(ns.power.economy_score);
        w.i32(ns.power.military_score);
        w.i32(ns.power.stability_score);
        w.i32(ns.power.diplomatic_score);
        w.i32(ns.power.total_power_index);
        w.i32(ns.peak_power_index);
        w.i32(ns.victory_points);
        w.i32(ns.last_vp_gain);
        w.i32(ns.current_rank);
        w.i32(ns.previous_rank);
        w.i32(ns.rank_delta);
        w.i32(ns.consecutive_qualified_cycles);
    }

    // Coalitions
    w.u32(static_cast<std::uint32_t>(coalitions_.size()));
    for (const auto& c : coalitions_) {
        w.u32(c.coalition_id);
        w.u8(c.leader_nation);
        w.u8(static_cast<std::uint8_t>(c.status));
        w.u8(c.coordinated_target_nation);
        w.u16(c.coordinated_target_province);
        w.u8(c.mutual_defense_pledged ? 1U : 0U);
        w.u8(c.share_intel_pledged ? 1U : 0U);
        w.i64(c.formed_time);
        w.i64(c.dissolved_time);
        w.i32(c.combined_power_index);
        w.i32(c.combined_victory_points);
        w.i32(c.combined_territory_pct);
        w.bytes(c.name, sizeof(c.name));
        w.bytes(c.dissolve_reason, sizeof(c.dissolve_reason));
        w.u16(static_cast<std::uint16_t>(c.members.size()));
        for (std::uint8_t m : c.members) w.u8(m);
    }

    // Invitations
    w.u32(static_cast<std::uint32_t>(invitations_.size()));
    for (const auto& inv : invitations_) {
        w.u32(inv.invitation_id);
        w.u32(inv.coalition_id);
        w.u8(inv.inviter_nation);
        w.u8(inv.invitee_nation);
        w.i64(inv.created_time);
        w.i64(inv.expires_time);
        w.u8(inv.active ? 1U : 0U);
    }

    // Summary
    w.u8(static_cast<std::uint8_t>(summary_.outcome));
    w.u8(summary_.ended ? 1U : 0U);
    w.u8(summary_.winner_nation);
    w.u32(summary_.winner_coalition_id);
    w.u8(summary_.player_nation);
    w.i32(summary_.player_final_rank);
    w.i32(summary_.player_victory_points);
    w.i32(summary_.player_power_index);
    w.i32(summary_.player_peak_power);
    w.i32(summary_.player_peak_provinces);
    w.i32(summary_.elapsed_days);
    w.i64(summary_.ended_time);
    w.bytes(summary_.winner_label, sizeof(summary_.winner_label));
    w.bytes(summary_.end_reason_es, sizeof(summary_.end_reason_es));

    // Result history
    w.u32(static_cast<std::uint32_t>(result_history_.size()));
    for (const auto& r : result_history_) {
        w.u32(r.record_id);
        w.u8(static_cast<std::uint8_t>(r.outcome));
        w.u8(r.player_nation);
        w.u8(r.winner_nation);
        w.u32(r.winner_coalition_id);
        w.i32(r.player_rank);
        w.i32(r.player_vp);
        w.i32(r.player_power);
        w.i32(r.elapsed_days);
        w.i64(r.recorded_time);
        w.bytes(r.winner_label, sizeof(r.winner_label));
        w.bytes(r.summary_es, sizeof(r.summary_es));
    }

    w.u64(diagnostics_.scoring_cycles_run);
    w.u64(diagnostics_.coalitions_created);
    w.u64(diagnostics_.coalitions_dissolved);
    w.u64(diagnostics_.invitations_sent);
    w.u64(diagnostics_.invitations_accepted);
    w.u64(diagnostics_.members_left);
    w.u64(diagnostics_.members_expelled);
    w.u64(diagnostics_.next_score_event_id);
    w.i64(diagnostics_.next_score_time);
    return true;
}

bool CoalitionVictorySystem::import_binary(const std::uint8_t* data, std::size_t size) noexcept {
    if (!initialized_ || data == nullptr || size < 16U) return false;
    VicReader r(data, size);
    const std::uint32_t magic = r.u32();
    const std::uint16_t ver = r.u16();
    if (!r.ok() || magic != kVicMagic || ver == 0U || ver > kVicSchemaVersion) return false;

    player_nation_id_ = r.u8();
    const bool ended_hdr = (r.u8() != 0U);
    (void)ended_hdr;
    start_time_ = r.i64();
    next_coalition_id_ = r.u32();
    next_invitation_id_ = r.u32();
    next_history_record_id_ = r.u32();
    score_tick_event_id_ = r.u64();
    sync_event_id_ = r.u64();

    config_.scoring_interval_seconds = r.i64();
    config_.min_coalition_members = r.u32();
    config_.max_coalition_members = r.u32();
    config_.max_active_coalitions = r.u32();
    config_.max_vp_gain_per_cycle = r.i32();
    config_.invitation_expire_seconds = r.i64();
    config_.dissolve_on_leader_fall_if_no_successor = (r.u8() != 0U);
    config_.sync_diplomacy_on_coalition_join = (r.u8() != 0U);
    config_.enable_solo_victory = (r.u8() != 0U);
    config_.enable_coalition_victory = (r.u8() != 0U);
    config_.enable_time_limit_victory = (r.u8() != 0U);
    config_.solo_vp_target = r.i32();
    config_.coalition_vp_target = r.i32();
    config_.solo_min_territory_pct = r.i32();
    config_.coalition_min_territory_pct = r.i32();
    config_.min_military_pillar_score = r.i32();
    config_.min_stability_pillar_score = r.i32();
    config_.min_coalition_member_share_pct = r.i32();
    config_.min_campaign_days_for_victory = r.i32();
    config_.required_hold_cycles = r.i32();
    config_.max_campaign_days = r.i32();

    const std::uint16_t n_count = r.u16();
    if (!r.ok() || n_count > kMaxVictoryNations) return false;
    nation_states_.assign(n_count, NationVictoryState{});
    for (std::uint16_t i = 0U; i < n_count; ++i) {
        NationVictoryState& ns = nation_states_[i];
        ns.nation_id = r.u8();
        ns.alive = (r.u8() != 0U);
        ns.province_count = r.i32();
        ns.peak_provinces = r.i32();
        ns.territory_share_pct = r.i32();
        ns.coalition_id = r.u32();
        ns.power.territory_score = r.i32();
        ns.power.morale_score = r.i32();
        ns.power.building_score = r.i32();
        ns.power.economy_score = r.i32();
        ns.power.military_score = r.i32();
        ns.power.stability_score = r.i32();
        ns.power.diplomatic_score = r.i32();
        ns.power.total_power_index = r.i32();
        ns.peak_power_index = r.i32();
        ns.victory_points = r.i32();
        ns.last_vp_gain = r.i32();
        ns.current_rank = r.i32();
        ns.previous_rank = r.i32();
        ns.rank_delta = r.i32();
        ns.consecutive_qualified_cycles = r.i32();
    }

    const std::uint32_t col_count = r.u32();
    if (!r.ok() || col_count > 128U) return false;
    coalitions_.resize(col_count);
    for (std::uint32_t i = 0U; i < col_count; ++i) {
        Coalition& c = coalitions_[i];
        c.coalition_id = r.u32();
        c.leader_nation = r.u8();
        c.status = static_cast<CoalitionStatus>(r.u8());
        c.coordinated_target_nation = r.u8();
        c.coordinated_target_province = r.u16();
        c.mutual_defense_pledged = (r.u8() != 0U);
        c.share_intel_pledged = (r.u8() != 0U);
        c.formed_time = r.i64();
        c.dissolved_time = r.i64();
        c.combined_power_index = r.i32();
        c.combined_victory_points = r.i32();
        c.combined_territory_pct = r.i32();
        r.bytes(c.name, sizeof(c.name));
        r.bytes(c.dissolve_reason, sizeof(c.dissolve_reason));
        const std::uint16_t mc = r.u16();
        if (!r.ok() || mc > kMaxCoalitionMembersLimit) return false;
        c.members.resize(mc);
        for (std::uint16_t mi = 0U; mi < mc; ++mi) {
            c.members[mi] = r.u8();
        }
    }

    const std::uint32_t inv_count = r.u32();
    if (!r.ok() || inv_count > 256U) return false;
    invitations_.resize(inv_count);
    for (std::uint32_t i = 0U; i < inv_count; ++i) {
        CoalitionInvitation& inv = invitations_[i];
        inv.invitation_id = r.u32();
        inv.coalition_id = r.u32();
        inv.inviter_nation = r.u8();
        inv.invitee_nation = r.u8();
        inv.created_time = r.i64();
        inv.expires_time = r.i64();
        inv.active = (r.u8() != 0U);
    }

    summary_.outcome = static_cast<CampaignOutcome>(r.u8());
    summary_.ended = (r.u8() != 0U);
    summary_.winner_nation = r.u8();
    summary_.winner_coalition_id = r.u32();
    summary_.player_nation = r.u8();
    summary_.player_final_rank = r.i32();
    summary_.player_victory_points = r.i32();
    summary_.player_power_index = r.i32();
    summary_.player_peak_power = r.i32();
    summary_.player_peak_provinces = r.i32();
    summary_.elapsed_days = r.i32();
    summary_.ended_time = r.i64();
    r.bytes(summary_.winner_label, sizeof(summary_.winner_label));
    r.bytes(summary_.end_reason_es, sizeof(summary_.end_reason_es));

    const std::uint32_t hist_count = r.u32();
    if (!r.ok() || hist_count > kMaxCampaignHistoryRecords) return false;
    result_history_.resize(hist_count);
    for (std::uint32_t i = 0U; i < hist_count; ++i) {
        CampaignResultRecord& rec = result_history_[i];
        rec.record_id = r.u32();
        rec.outcome = static_cast<CampaignOutcome>(r.u8());
        rec.player_nation = r.u8();
        rec.winner_nation = r.u8();
        rec.winner_coalition_id = r.u32();
        rec.player_rank = r.i32();
        rec.player_vp = r.i32();
        rec.player_power = r.i32();
        rec.elapsed_days = r.i32();
        rec.recorded_time = r.i64();
        r.bytes(rec.winner_label, sizeof(rec.winner_label));
        r.bytes(rec.summary_es, sizeof(rec.summary_es));
    }

    diagnostics_.scoring_cycles_run = r.u64();
    diagnostics_.coalitions_created = r.u64();
    diagnostics_.coalitions_dissolved = r.u64();
    diagnostics_.invitations_sent = r.u64();
    diagnostics_.invitations_accepted = r.u64();
    diagnostics_.members_left = r.u64();
    diagnostics_.members_expelled = r.u64();
    diagnostics_.next_score_event_id = r.u64();
    diagnostics_.next_score_time = r.i64();

    if (!r.ok()) return false;
    rebuild_rankings();
    return true;
}

} // namespace engine::victory
