#include "engine/newspaper/newspaper_system.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

#include "engine/newspaper/news_language_es.hpp"
#include "engine/persistence/binary_codec.hpp"

namespace engine::newspaper {

namespace {

constexpr char kNewsMagic[4] = {'N', 'E', 'W', '1'};
constexpr std::uint32_t kNewsSchemaVersionV1 = 1U;
constexpr std::uint32_t kNewsSchemaVersionV2 = 2U;
constexpr std::uint32_t kNewsSchemaVersionV3 = 3U;
constexpr std::uint32_t kNewsSchemaVersionV4 = 4U;

void copy_cstr(char* dst, std::size_t cap, const char* src) noexcept {
    if (dst == nullptr || cap == 0U) return;
    if (src == nullptr) {
        dst[0] = '\0';
        return;
    }
    std::size_t i = 0U;
    while (i + 1U < cap && src[i] != '\0') {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = '\0';
}

bool contains_icase(const char* haystack, const char* needle) noexcept {
    if (haystack == nullptr || needle == nullptr || needle[0] == '\0') return false;
    const std::size_t nlen = std::strlen(needle);
    for (std::size_t i = 0U; haystack[i] != '\0'; ++i) {
        std::size_t j = 0U;
        while (j < nlen && haystack[i + j] != '\0') {
            const auto ca = static_cast<unsigned char>(haystack[i + j]);
            const auto cb = static_cast<unsigned char>(needle[j]);
            if (std::tolower(ca) != std::tolower(cb)) break;
            ++j;
        }
        if (j == nlen) return true;
    }
    return false;
}

std::uint64_t fnv1a_mix_u64(std::uint64_t h, std::uint64_t v) noexcept {
    for (unsigned int i = 0U; i < 8U; ++i) {
        h ^= ((v >> (i * 8U)) & 0xFFULL);
        h *= 1099511628211ULL;
    }
    return h;
}

std::uint64_t fnv1a_mix_bytes(std::uint64_t h, const void* ptr, std::size_t len) noexcept {
    const auto* p = static_cast<const std::uint8_t*>(ptr);
    for (std::size_t i = 0U; i < len; ++i) {
        h ^= static_cast<std::uint64_t>(p[i]);
        h *= 1099511628211ULL;
    }
    return h;
}

std::uint64_t fnv1a_mix_cstr(std::uint64_t h, const char* s) noexcept {
    if (s == nullptr) return h;
    for (std::size_t i = 0U; s[i] != '\0'; ++i) {
        h ^= static_cast<std::uint64_t>(static_cast<unsigned char>(s[i]));
        h *= 1099511628211ULL;
    }
    return h;
}

std::int32_t date_day_key(const simulation::WorldDate& d) noexcept {
    return d.year * 10000 + d.month * 100 + d.day;
}

bool same_date(const simulation::WorldDate& a, const simulation::WorldDate& b) noexcept {
    return a.year == b.year && a.month == b.month && a.day == b.day;
}

void set_event_ref(
    NewsEventRef& ref,
    NewsSourceSubsystem src,
    std::uint32_t rec_id,
    simulation::WorldTime wt) noexcept {
    ref.source = src;
    ref.source_record_id = rec_id;
    ref.world_time = wt;
    std::snprintf(ref.code, sizeof(ref.code), "%s#%u",
                  news_source_code(src),
                  static_cast<unsigned int>(rec_id));
}

int severity_rank(AlertSeverity s) noexcept {
    return static_cast<int>(s);
}

int topic_priority(NewsTopic t) noexcept {
    switch (t) {
        case NewsTopic::CapitalFall:         return 100;
        case NewsTopic::WarDeclaration:      return 96;
        case NewsTopic::ArmyDestroyed:       return 92;
        case NewsTopic::HistoricalEvent:     return 90;
        case NewsTopic::TerritorialLoss:     return 86;
        case NewsTopic::Conquest:            return 84;
        case NewsTopic::Revolt:              return 80;
        case NewsTopic::Battle:              return 76;
        case NewsTopic::BorderThreat:        return 74;
        case NewsTopic::Treaty:              return 72;
        case NewsTopic::TradeDisruption:     return 70;
        case NewsTopic::EspionageDiscovered: return 68;
        case NewsTopic::EconomicCrisis:      return 66;
        case NewsTopic::DiplomaticMove:      return 58;
        case NewsTopic::MajorConstruction:   return 48;
        case NewsTopic::RankingUpdate:       return 40;
        default:                             return 10;
    }
}

std::uint32_t make_short_hash32(const char* text) noexcept {
    std::uint64_t h = 14695981039346656037ULL;
    h = fnv1a_mix_cstr(h, text);
    return static_cast<std::uint32_t>((h ^ (h >> 32U)) & 0xFFFFFFFFULL);
}

void apply_composed_text(NewsArticle& art, const lang::ComposedNewsText& txt) noexcept {
    copy_cstr(art.headline, sizeof(art.headline), txt.headline.c_str());
    copy_cstr(art.body, sizeof(art.body), txt.body.c_str());
    copy_cstr(art.alert_headline, sizeof(art.alert_headline), txt.alert_headline.c_str());
    copy_cstr(art.alert_body, sizeof(art.alert_body), txt.alert_body.c_str());
    copy_cstr(art.alert_action_hint, sizeof(art.alert_action_hint), txt.alert_action_hint.c_str());
}

void apply_evaluation(NewsArticle& art, const EventEvaluation& ev) noexcept {
    art.publish_newspaper = ev.publish_newspaper;
    art.is_player_alert = ev.raise_alert;
    art.intervention_needed = ev.intervention_needed;
    art.severity = ev.severity;
    art.tier = ev.tier;
    art.strategic_score = ev.strategic_score;
}

std::int32_t count_army_units(const military::Army& a) noexcept {
    std::int32_t total = 0;
    for (const auto& g : a.units) {
        if (g.quantity > 0 && g.hp_total > 0) {
            total += g.quantity;
        }
    }
    return total;
}

} // namespace

core::Error NewspaperSystem::initialize(
    const world::WorldMap& world,
    simulation::SimulationManager& sim,
    const economy::EconomySystem* econ,
    const military::MilitarySystem* mil,
    const ai::DiplomaticSystem* diplo,
    const ai::IntelligenceSystem* intel,
    const province::ProvinceManager* pm,
    const politics::HistoricalPoliticsSystem* politics,
    const victory::CoalitionVictorySystem* victory,
    std::uint8_t player_nation_id,
    const NewspaperConfig& config) noexcept {
    reset();

    world_ = &world;
    sim_ = &sim;
    econ_ = econ;
    mil_ = mil;
    diplo_ = diplo;
    intel_ = intel;
    pm_ = pm;
    politics_ = politics;
    victory_ = victory;
    player_nation_id_ = player_nation_id;
    config_ = config;
    if (config_.publish_interval_seconds <= 0) {
        config_.publish_interval_seconds = simulation::kSecondsPerDay;
    }
    if (config_.max_archived_articles < 16U) {
        config_.max_archived_articles = 16U;
    }
    if (config_.max_archived_editions < 4U) {
        config_.max_archived_editions = 4U;
    }

    last_known_capital_.fill(world::kNoProvince);
    last_known_insolvency_.fill(static_cast<std::uint8_t>(economy::InsolvencyRisk::Healthy));

    const std::size_t nc = std::min<std::size_t>(world.nations.size(), 32U);
    if (pm_ != nullptr) {
        for (std::size_t i = 0U; i < nc; ++i) {
            last_known_capital_[i] = pm_->nation_capital(static_cast<std::uint8_t>(i));
        }
    }
    if (econ_ != nullptr) {
        for (std::size_t i = 0U; i < nc; ++i) {
            const auto* ne = econ_->nation_economy(static_cast<std::uint8_t>(i));
            if (ne != nullptr) {
                last_known_insolvency_[i] = static_cast<std::uint8_t>(ne->forecast.insolvency_risk);
            }
        }
    }

    (void)sim_->scheduler().register_subsystem(this);

    initialized_ = true;
    const simulation::WorldTime now = sim_->current_time();
    schedule_next_publish(now);

    // Abrir edición inaugural N.º 1 sin inventar acontecimientos.
    (void)ensure_edition_for_date(sim_->current_date(), now);
    diagnostics_.checksum = compute_checksum();
    return core::Error::ok();
}

void NewspaperSystem::reset() noexcept {
    articles_.clear();
    editions_.clear();
    seen_keys_.fill(0ULL);
    seen_head_ = 0U;
    seen_count_ = 0U;
    next_article_id_ = 1U;
    next_edition_number_ = 1U;
    last_known_capital_.fill(world::kNoProvince);
    last_known_insolvency_.fill(0U);
    campaign_end_reported_ = false;
    last_ranking_day_key_ = -1;
    notif_prefs_ = NotificationPreferences{};
    diagnostics_ = {};
    initialized_ = false;
}

void NewspaperSystem::schedule_next_publish(simulation::WorldTime from_time) noexcept {
    if (sim_ == nullptr) return;
    const simulation::WorldTime target = from_time + config_.publish_interval_seconds;
    diagnostics_.next_publish_time = target;
    diagnostics_.next_publish_event_id = sim_->schedule_event(
        target,
        kNewspaperDailyPublishEvent,
        kNewspaperSubsystemId,
        90,
        static_cast<std::uint64_t>(next_edition_number_ + 1U),
        0,
        "EDICIÓN DIARIA");
}

void NewspaperSystem::on_simulation_event(
    const simulation::SimulationEvent& event,
    const simulation::SimulationTick& tick) {
    if (!initialized_ || event.type != kNewspaperDailyPublishEvent) return;
    (void)compile_daily_edition(tick.world_time);
    schedule_next_publish(tick.world_time);
}

std::uint64_t NewspaperSystem::hash_key(
    NewsSourceSubsystem source,
    NewsTopic topic,
    std::uint64_t a,
    std::uint64_t b,
    std::int64_t world_time) noexcept {
    std::uint64_t h = 14695981039346656037ULL;
    h = fnv1a_mix_u64(h, static_cast<std::uint64_t>(source));
    h = fnv1a_mix_u64(h, static_cast<std::uint64_t>(topic));
    h = fnv1a_mix_u64(h, a);
    h = fnv1a_mix_u64(h, b);
    h = fnv1a_mix_u64(h, static_cast<std::uint64_t>(world_time));
    return (h == 0ULL) ? 1ULL : h;
}

bool NewspaperSystem::has_seen_key(std::uint64_t key) const noexcept {
    if (key == 0ULL) return false;
    for (std::size_t i = 0U; i < seen_count_; ++i) {
        if (seen_keys_[i] == key) return true;
    }
    return false;
}

void NewspaperSystem::record_seen_key(std::uint64_t key) noexcept {
    if (key == 0ULL) return;
    seen_keys_[seen_head_] = key;
    seen_head_ = (seen_head_ + 1U) % kMaxSeenDedupKeys;
    if (seen_count_ < kMaxSeenDedupKeys) {
        ++seen_count_;
    }
}

std::string NewspaperSystem::nation_name_safe(std::uint8_t nation_id) const {
    if (world_ != nullptr && nation_id < world_->nations.size() && !world_->nations[nation_id].name.empty()) {
        return world_->nations[nation_id].name;
    }
    if (diplo_ != nullptr && nation_id < diplo_->nation_count()) {
        const auto& dn = diplo_->nation_name(nation_id);
        if (!dn.empty()) return dn;
    }
    if (nation_id == world::kNoNation) return "Desconocida";
    char buf[24];
    std::snprintf(buf, sizeof(buf), "Nación %u", static_cast<unsigned int>(nation_id));
    return std::string(buf);
}

std::string NewspaperSystem::province_name_safe(std::uint16_t province_id) const {
    if (world_ != nullptr && province_id < world_->provinces.size() &&
        !world_->provinces[province_id].name.empty()) {
        return world_->provinces[province_id].name;
    }
    if (province_id == world::kNoProvince) return "";
    char buf[24];
    std::snprintf(buf, sizeof(buf), "Provincia %u", static_cast<unsigned int>(province_id));
    return std::string(buf);
}

void NewspaperSystem::format_participants(NewsArticle& art) const noexcept {
    std::string out;
    for (std::uint8_t i = 0U; i < art.participant_count && i < kMaxArticleParticipants; ++i) {
        if (art.participants[i] == world::kNoNation) continue;
        if (!out.empty()) out += ", ";
        out += nation_name_safe(art.participants[i]);
    }
    if (out.empty()) out = "Europa";
    copy_cstr(art.participants_label, sizeof(art.participants_label), out.c_str());

    if (art.province_id != world::kNoProvince) {
        const std::string pname = province_name_safe(art.province_id);
        copy_cstr(art.province_label, sizeof(art.province_label), pname.c_str());
    } else {
        art.province_label[0] = '\0';
    }
}

NewspaperEdition& NewspaperSystem::ensure_edition_for_date(
    const simulation::WorldDate& date,
    simulation::WorldTime now) noexcept {
    if (!editions_.empty() && same_date(editions_.back().date, date)) {
        return editions_.back();
    }
    for (auto it = editions_.rbegin(); it != editions_.rend(); ++it) {
        if (same_date(it->date, date)) {
            return *it;
        }
    }

    NewspaperEdition ed;
    ed.edition_number = next_edition_number_++;
    ed.date = date;
    ed.publish_time = now;
    ed.lead_article_id = 0U;
    ed.total_articles_published = 0U;
    copy_cstr(ed.lead_headline, sizeof(ed.lead_headline), "Sin despachos extraordinarios en la jornada");
    editions_.push_back(std::move(ed));
    ++diagnostics_.editions_published;

    if (editions_.size() > config_.max_archived_editions) {
        const std::size_t excess = editions_.size() - config_.max_archived_editions;
        editions_.erase(editions_.begin(), editions_.begin() + static_cast<std::ptrdiff_t>(excess));
        diagnostics_.editions_compacted += excess;
    }
    return editions_.back();
}

void NewspaperSystem::recompute_edition_lead(NewspaperEdition& ed) const noexcept {
    const NewsArticle* best = nullptr;
    int best_score = -1;
    for (std::uint32_t aid : ed.article_ids) {
        const NewsArticle* a = find_article(aid);
        if (a == nullptr || !a->publish_newspaper) continue;
        const int score = static_cast<int>(a->strategic_score) * 4 +
                          severity_rank(a->severity) * 180 +
                          topic_priority(a->topic);
        if (best == nullptr || score > best_score ||
            (score == best_score && a->article_id > best->article_id)) {
            best = a;
            best_score = score;
        }
    }
    if (best != nullptr) {
        ed.lead_article_id = best->article_id;
        copy_cstr(ed.lead_headline, sizeof(ed.lead_headline), best->headline);
    }
}

void NewspaperSystem::enforce_compact_limits() noexcept {
    if (articles_.size() > config_.max_archived_articles) {
        const std::size_t remove_count = articles_.size() - config_.max_archived_articles;
        std::vector<std::uint32_t> removed_ids;
        removed_ids.reserve(remove_count);
        for (std::size_t i = 0U; i < remove_count; ++i) {
            removed_ids.push_back(articles_[i].article_id);
        }
        articles_.erase(articles_.begin(), articles_.begin() + static_cast<std::ptrdiff_t>(remove_count));
        diagnostics_.articles_compacted += remove_count;

        for (auto& ed : editions_) {
            ed.article_ids.erase(
                std::remove_if(
                    ed.article_ids.begin(),
                    ed.article_ids.end(),
                    [&](std::uint32_t aid) {
                        return std::find(removed_ids.begin(), removed_ids.end(), aid) != removed_ids.end();
                    }),
                ed.article_ids.end());
            recompute_edition_lead(ed);
        }
    }

    if (editions_.size() > config_.max_archived_editions) {
        const std::size_t remove_ed = editions_.size() - config_.max_archived_editions;
        editions_.erase(editions_.begin(), editions_.begin() + static_cast<std::ptrdiff_t>(remove_ed));
        diagnostics_.editions_compacted += remove_ed;
    }
}

bool NewspaperSystem::push_article(NewsArticle& art) noexcept {
    // Puerta editorial estricta: descartar si no merece ni periódico ni alerta.
    if (!art.publish_newspaper && !art.is_player_alert) {
        ++diagnostics_.events_suppressed;
        return false;
    }

    if (art.dedup_key == 0ULL) {
        art.dedup_key = hash_key(
            art.event_ref.source,
            art.topic,
            static_cast<std::uint64_t>(art.event_ref.source_record_id),
            static_cast<std::uint64_t>(make_short_hash32(art.headline)),
            art.world_time);
    }
    if (has_seen_key(art.dedup_key)) {
        ++diagnostics_.duplicates_blocked;
        return false;
    }
    record_seen_key(art.dedup_key);

    if (sim_ != nullptr) {
        art.date = simulation::time_to_date(art.world_time, sim_->clock().epoch());
    }
    art.category = news_topic_category(art.topic);
    art.tier = alert_tier_from_severity(art.severity);
    format_participants(art);

    // Agrupación de alertas relacionadas no leídas del mismo día (evita spam repetido).
    if (art.group_key != 0ULL) {
        for (auto it = articles_.rbegin(); it != articles_.rend(); ++it) {
            if (it->group_key == art.group_key && !it->read && same_date(it->date, art.date)) {
                if (it->group_count < 65535U) {
                    ++it->group_count;
                }
                it->world_time = std::max(it->world_time, art.world_time);
                if (severity_rank(art.severity) > severity_rank(it->severity)) {
                    it->severity = art.severity;
                    it->tier = art.tier;
                    copy_cstr(it->alert_headline, sizeof(it->alert_headline), art.alert_headline);
                    copy_cstr(it->alert_body, sizeof(it->alert_body), art.alert_body);
                }
                if (art.publish_newspaper) {
                    it->publish_newspaper = true;
                }
                if (art.is_player_alert) {
                    it->is_player_alert = true;
                }
                ++diagnostics_.alerts_grouped;
                return true;
            }
        }
    }

    NewspaperEdition& ed = ensure_edition_for_date(art.date, art.world_time);
    art.article_id = next_article_id_++;
    art.edition_number = ed.edition_number;

    const std::uint32_t saved_id = art.article_id;
    const std::uint32_t saved_ed_num = ed.edition_number;
    const bool pub_news = art.publish_newspaper;
    const bool raise_al = art.is_player_alert;
    articles_.push_back(art);
    ++diagnostics_.articles_generated;
    if (pub_news) ++diagnostics_.newspaper_published;
    if (raise_al) ++diagnostics_.player_alerts_raised;

    NewspaperEdition* target_ed = const_cast<NewspaperEdition*>(find_edition(saved_ed_num));
    if (target_ed != nullptr && pub_news) {
        target_ed->article_ids.push_back(saved_id);
        ++target_ed->total_articles_published;
        recompute_edition_lead(*target_ed);
    }
    enforce_compact_limits();
    return true;
}

std::size_t NewspaperSystem::collect_events_now(simulation::WorldTime now) noexcept {
    if (!initialized_) return 0U;
    const std::uint64_t before = diagnostics_.articles_generated;

    collect_diplomacy(now);
    collect_military(now);
    collect_provinces(now);
    collect_economy(now);
    collect_market(now);
    collect_border_threats(now);
    collect_intelligence(now);
    collect_politics(now);
    collect_victory_and_ranking(now, false);

    diagnostics_.checksum = compute_checksum();
    return static_cast<std::size_t>(diagnostics_.articles_generated - before);
}

std::uint32_t NewspaperSystem::compile_daily_edition(simulation::WorldTime now) noexcept {
    if (!initialized_) return 0U;
    (void)ensure_edition_for_date(simulation::time_to_date(now, sim_->clock().epoch()), now);
    collect_diplomacy(now);
    collect_military(now);
    collect_provinces(now);
    collect_economy(now);
    collect_market(now);
    collect_border_threats(now);
    collect_intelligence(now);
    collect_politics(now);
    collect_victory_and_ranking(now, config_.publish_daily_ranking);
    diagnostics_.checksum = compute_checksum();
    return editions_.empty() ? 0U : editions_.back().edition_number;
}

void NewspaperSystem::collect_diplomacy(simulation::WorldTime /*now*/) noexcept {
    if (diplo_ == nullptr) return;

    // 1. Eventos diplomáticos (guerras, alianzas, embargos, rupturas).
    const std::size_t ev_count = diplo_->event_count();
    for (std::size_t i = ev_count; i > 0U; --i) {
        const auto* rec = diplo_->recent_event(i - 1U);
        if (rec == nullptr) continue;

        const bool p_a = is_player_nation(rec->nation_a);
        const bool p_b = is_player_nation(rec->nation_b);
        const bool p_inv = p_a || p_b;
        const bool is_war = (rec->new_state == ai::DiplomaticState::War) &&
                            !contains_icase(rec->summary, "reputación") &&
                            !contains_icase(rec->summary, "repudio");
        const bool is_embargo = contains_icase(rec->summary, "embargo");
        const bool is_alliance = (rec->new_state == ai::DiplomaticState::Alliance);
        const bool is_treaty =
            is_alliance ||
            rec->new_state == ai::DiplomaticState::NonAggression ||
            rec->new_state == ai::DiplomaticState::Ceasefire ||
            contains_icase(rec->summary, "paz") ||
            contains_icase(rec->summary, "tratado");

        const std::uint32_t rec_hash = make_short_hash32(rec->summary);
        const std::uint64_t seed =
            static_cast<std::uint64_t>(rec_hash) ^ (static_cast<std::uint64_t>(rec->world_time) * 31ULL);

        const std::string na = nation_name_safe(rec->nation_a);
        const std::string nb = nation_name_safe(rec->nation_b);

        NewsArticle art;
        art.world_time = rec->world_time;
        art.participants[0] = rec->nation_a;
        art.participants[1] = rec->nation_b;
        art.participant_count = 2U;

        EventEvaluation ev{};
        if (is_war) {
            art.topic = NewsTopic::WarDeclaration;
            ev.strategic_score = 95U;
            ev.magnitude_score = rec->is_betrayal ? 100U : 88U;
            ev.player_relevance = p_inv ? 100U : 55U;
            ev.impact_score = 95U;
            ev.intervention_needed = p_b;
            ev.publish_newspaper = true;
            ev.raise_alert = p_inv; // Todas las guerras van al periódico; las alertas se centran en el jugador
            ev.severity = (p_b || rec->is_betrayal) ? AlertSeverity::Critical : AlertSeverity::Urgent;
            ev.tier = alert_tier_from_severity(ev.severity);
            apply_composed_text(art, lang::format_war_declaration(na, nb, rec->is_betrayal, p_a, p_b, seed));
        } else if (is_treaty && !rec->is_betrayal) {
            art.topic = NewsTopic::Treaty;
            ev.strategic_score = is_alliance ? 82U : 62U;
            ev.magnitude_score = is_alliance ? 78U : 55U;
            ev.player_relevance = p_inv ? 85U : 25U;
            ev.impact_score = is_alliance ? 76U : 50U;
            ev.intervention_needed = false;
            ev.publish_newspaper = is_alliance || p_inv || rec->new_state == ai::DiplomaticState::Ceasefire;
            ev.raise_alert = p_inv; // Tratados extranjeros no saturan las alertas del jugador
            ev.severity = p_inv ? (is_alliance ? AlertSeverity::Urgent : AlertSeverity::Info) : AlertSeverity::Info;
            ev.tier = alert_tier_from_severity(ev.severity);
            apply_composed_text(art, lang::format_diplomatic_state(na, nb, rec->new_state, false, false, p_inv, seed));
        } else {
            art.topic = NewsTopic::DiplomaticMove;
            ev.strategic_score = rec->is_betrayal ? 76U : (is_embargo ? 64U : 25U);
            ev.magnitude_score = rec->is_betrayal ? 75U : (is_embargo ? 60U : 22U);
            ev.player_relevance = p_inv ? 80U : 15U;
            ev.impact_score = rec->is_betrayal ? 72U : (is_embargo ? 58U : 20U);
            ev.intervention_needed = p_inv && (rec->is_betrayal || is_embargo);
            ev.publish_newspaper = rec->is_betrayal || is_embargo;
            ev.raise_alert = p_inv && (rec->is_betrayal || is_embargo);
            ev.severity = (rec->is_betrayal && p_inv) ? AlertSeverity::Urgent : AlertSeverity::Warning;
            ev.tier = alert_tier_from_severity(ev.severity);
            apply_composed_text(art, lang::format_diplomatic_state(na, nb, rec->new_state, rec->is_betrayal, is_embargo, p_inv, seed));
        }

        apply_evaluation(art, ev);
        art.dedup_key = hash_key(
            NewsSourceSubsystem::Diplomacy,
            art.topic,
            (static_cast<std::uint64_t>(rec->nation_a) << 8U) | static_cast<std::uint64_t>(rec->nation_b),
            static_cast<std::uint64_t>(rec_hash),
            rec->world_time);
        set_event_ref(art.event_ref, NewsSourceSubsystem::Diplomacy, rec_hash % 100000U, rec->world_time);
        (void)push_article(art);
    }

    // 2. Acuerdos diplomáticos resueltos.
    const std::size_t ag_count = diplo_->agreement_history_count();
    for (std::size_t i = ag_count; i > 0U; --i) {
        const auto* ag = diplo_->recent_agreement(i - 1U);
        if (ag == nullptr) continue;

        const bool p_inv = is_player_nation(ag->from_nation) || is_player_nation(ag->to_nation);
        const bool is_breach = (ag->outcome == ai::AgreementOutcome::Breached);
        const bool is_accepted = (ag->outcome == ai::AgreementOutcome::Accepted);
        const bool is_major_kind =
            (ag->kind == ai::DiplomaticProposalKind::Alliance ||
             ag->kind == ai::DiplomaticProposalKind::NonAggression ||
             ag->kind == ai::DiplomaticProposalKind::Peace);

        EventEvaluation ev{};
        if (is_breach) {
            ev.strategic_score = 80U;
            ev.magnitude_score = 78U;
            ev.player_relevance = p_inv ? 95U : 35U;
            ev.impact_score = 82U;
            ev.intervention_needed = p_inv;
            ev.publish_newspaper = true;
            ev.raise_alert = p_inv;
            ev.severity = p_inv ? AlertSeverity::Critical : AlertSeverity::Warning;
        } else if (is_accepted && (is_major_kind || p_inv)) {
            ev.strategic_score = is_major_kind ? 70U : 45U;
            ev.magnitude_score = 60U;
            ev.player_relevance = p_inv ? 75U : 20U;
            ev.impact_score = 60U;
            ev.intervention_needed = false;
            ev.publish_newspaper = is_major_kind;
            ev.raise_alert = p_inv;
            ev.severity = AlertSeverity::Info;
        } else if (p_inv && ag->outcome == ai::AgreementOutcome::Rejected) {
            ev.strategic_score = 20U;
            ev.magnitude_score = 25U;
            ev.player_relevance = 70U;
            ev.impact_score = 30U;
            ev.intervention_needed = false;
            ev.publish_newspaper = false; // Rechazos rutinarios no van al periódico mundial
            ev.raise_alert = true;
            ev.severity = AlertSeverity::Info;
        } else {
            // Acuerdos extranjeros menores rechazados o expirados se descartan.
            ++diagnostics_.events_suppressed;
            continue;
        }
        ev.tier = alert_tier_from_severity(ev.severity);

        NewsArticle art;
        art.world_time = ag->resolved_time;
        art.topic = is_breach ? NewsTopic::DiplomaticMove : NewsTopic::Treaty;
        art.participants[0] = ag->from_nation;
        art.participants[1] = ag->to_nation;
        art.participant_count = 2U;

        const std::string na = nation_name_safe(ag->from_nation);
        const std::string nb = nation_name_safe(ag->to_nation);
        apply_composed_text(
            art,
            lang::format_diplomatic_agreement(na, nb, ag->kind, ag->outcome, p_inv, ag->agreement_id));
        apply_evaluation(art, ev);

        art.dedup_key = hash_key(
            NewsSourceSubsystem::Diplomacy,
            NewsTopic::Treaty,
            static_cast<std::uint64_t>(ag->agreement_id),
            static_cast<std::uint64_t>(ag->outcome),
            ag->resolved_time);
        set_event_ref(art.event_ref, NewsSourceSubsystem::Diplomacy, ag->agreement_id, ag->resolved_time);
        (void)push_article(art);
    }
}

void NewspaperSystem::collect_military(simulation::WorldTime /*now*/) noexcept {
    if (mil_ == nullptr) return;

    // 1. Batallas relevantes y ejércitos destruidos.
    const std::size_t bc = mil_->battle_report_count();
    for (std::size_t i = bc; i > 0U; --i) {
        const auto* br = mil_->recent_battle(i - 1U);
        if (br == nullptr) continue;

        const bool p_atk = is_player_nation(br->attacker_nation);
        const bool p_def = is_player_nation(br->defender_nation);
        const bool p_inv = p_atk || p_def;
        const std::int32_t total_lost = br->attacker_total_lost + br->defender_total_lost;
        const std::uint16_t loc_pid =
            (br->is_ranged_strike && br->target_province_id != world::kNoProvince)
                ? br->target_province_id : br->province_id;

        const std::string atk = nation_name_safe(br->attacker_nation);
        const std::string def = nation_name_safe(br->defender_nation);
        const std::string prov = province_name_safe(loc_pid);

        // Detección de ejército destruido a partir del estado real de la formación.
        auto check_destroyed = [&](std::uint32_t army_id, std::uint8_t owner, std::uint8_t enemy,
                                   std::int32_t lost, const std::string& owner_n, const std::string& enemy_n) {
            if (army_id == military::kInvalidMilitaryId || lost <= 0) return;
            const auto* ar = mil_->find_army(army_id);
            if (ar != nullptr && (ar->is_alive() || ar->awaiting_spoil_decision)) return;
            const bool player_lost = is_player_nation(owner);
            const bool player_won = is_player_nation(enemy);
            if (!player_lost && !player_won && lost < config_.min_foreign_battle_casualties) {
                ++diagnostics_.events_suppressed;
                return;
            }
            NewsArticle da;
            da.world_time = br->end_time;
            da.topic = NewsTopic::ArmyDestroyed;
            da.participants[0] = owner;
            da.participants[1] = enemy;
            da.participant_count = 2U;
            da.province_id = loc_pid;

            EventEvaluation dev{};
            dev.strategic_score = (lost >= 8 || player_lost) ? 90U : 66U;
            dev.magnitude_score = static_cast<std::uint8_t>(std::min<std::int32_t>(100, lost * 10));
            dev.player_relevance = player_lost ? 100U : (player_won ? 82U : 25U);
            dev.impact_score = dev.strategic_score;
            dev.intervention_needed = player_lost;
            dev.publish_newspaper = (lost >= 2) || player_lost;
            dev.raise_alert = player_lost || player_won;
            dev.severity = player_lost ? AlertSeverity::Critical : AlertSeverity::Warning;
            dev.tier = alert_tier_from_severity(dev.severity);

            apply_composed_text(
                da,
                lang::format_army_destroyed(owner_n, enemy_n, prov, lost, player_lost,
                                            static_cast<std::uint64_t>(br->battle_id) * 7ULL + army_id));
            apply_evaluation(da, dev);
            da.dedup_key = hash_key(
                NewsSourceSubsystem::Military,
                NewsTopic::ArmyDestroyed,
                static_cast<std::uint64_t>(br->battle_id),
                static_cast<std::uint64_t>(army_id),
                br->end_time);
            set_event_ref(da.event_ref, NewsSourceSubsystem::Military, br->battle_id, br->end_time);
            (void)push_article(da);
        };

        check_destroyed(br->attacker_army_id, br->attacker_nation, br->defender_nation,
                        br->attacker_total_lost, atk, def);
        check_destroyed(br->defender_army_id, br->defender_nation, br->attacker_nation,
                        br->defender_total_lost, def, atk);

        // Clasificación de la batalla propiamente dicha.
        const bool is_major_battle =
            br->province_captured ||
            br->is_amphibious_assault ||
            total_lost >= config_.min_foreign_battle_casualties;

        if (!p_inv && !is_major_battle) {
            // Escaramuza extranjera menor sin importancia estratégica: suprimir por completo.
            ++diagnostics_.events_suppressed;
            continue;
        }

        EventEvaluation ev{};
        ev.strategic_score = br->province_captured ? 84U : (br->is_amphibious_assault ? 78U : (is_major_battle ? 68U : 35U));
        ev.magnitude_score = static_cast<std::uint8_t>(std::min<std::int32_t>(100, total_lost * 8));
        ev.player_relevance = p_def ? 100U : (p_atk ? 85U : 20U);
        ev.impact_score = ev.strategic_score;
        ev.intervention_needed = p_def;
        ev.publish_newspaper = is_major_battle || (p_inv && (br->province_captured || total_lost >= 2 || br->is_ranged_strike));
        ev.raise_alert = p_inv; // Nunca alertar por batallas puramente extranjeras
        if (p_def && (br->province_captured || br->defender_total_lost >= 8)) {
            ev.severity = AlertSeverity::Critical;
        } else if (p_inv && (br->province_captured || total_lost >= 4 || br->is_ranged_strike)) {
            ev.severity = AlertSeverity::Urgent;
        } else if (p_inv) {
            ev.severity = AlertSeverity::Warning;
        } else {
            ev.severity = (total_lost >= 12) ? AlertSeverity::Urgent : AlertSeverity::Warning;
        }
        ev.tier = alert_tier_from_severity(ev.severity);

        NewsArticle art;
        art.world_time = br->end_time;
        art.topic = NewsTopic::Battle;
        art.participants[0] = br->attacker_nation;
        art.participants[1] = br->defender_nation;
        art.participant_count = 2U;
        art.province_id = loc_pid;

        apply_composed_text(
            art,
            lang::format_battle(
                atk, def, prov, br->domain, br->terrain, br->outcome,
                br->is_ranged_strike, br->is_amphibious_assault, br->province_captured,
                br->rounds, br->attacker_total_lost, br->defender_total_lost,
                p_atk, p_def,
                static_cast<std::uint64_t>(br->battle_id) * 13ULL + loc_pid));
        apply_evaluation(art, ev);

        art.dedup_key = hash_key(
            NewsSourceSubsystem::Military,
            NewsTopic::Battle,
            static_cast<std::uint64_t>(br->battle_id),
            static_cast<std::uint64_t>(br->province_id),
            br->end_time);
        set_event_ref(art.event_ref, NewsSourceSubsystem::Military, br->battle_id, br->end_time);
        (void)push_article(art);
    }

    // 2. Cambios territoriales (evita duplicar conquistas/pérdidas extranjeras para un mismo suceso).
    const std::size_t tc = mil_->territory_history_count();
    for (std::size_t i = tc; i > 0U; --i) {
        const auto* rec = mil_->recent_territory_change(i - 1U);
        if (rec == nullptr) continue;

        const bool p_won = is_player_nation(rec->new_owner);
        const bool p_lost = is_player_nation(rec->previous_owner);
        const std::string prev_n = nation_name_safe(rec->previous_owner);
        const std::string new_n = nation_name_safe(rec->new_owner);
        const std::string prov = province_name_safe(rec->province_id);

        // Conquista (siempre en periódico; alerta solo si el jugador conquistó).
        {
            NewsArticle art;
            art.world_time = rec->world_time;
            art.topic = NewsTopic::Conquest;
            art.participants[0] = rec->new_owner;
            art.participants[1] = rec->previous_owner;
            art.participant_count = 2U;
            art.province_id = rec->province_id;

            EventEvaluation ev{};
            ev.strategic_score = 78U;
            ev.magnitude_score = 70U;
            ev.player_relevance = p_won ? 92U : (p_lost ? 95U : 28U);
            ev.impact_score = 76U;
            ev.intervention_needed = false;
            ev.publish_newspaper = true;
            ev.raise_alert = p_won; // Si el jugador perdió, la alerta crítica va en TerritorialLoss
            ev.severity = p_won ? AlertSeverity::Urgent : AlertSeverity::Warning;
            ev.tier = alert_tier_from_severity(ev.severity);

            apply_composed_text(
                art,
                lang::format_territory_conquest(
                    new_n, prev_n, prov, p_won, p_lost,
                    static_cast<std::uint64_t>(rec->change_id) * 17ULL + rec->province_id));
            apply_evaluation(art, ev);

            art.dedup_key = hash_key(
                NewsSourceSubsystem::Military,
                NewsTopic::Conquest,
                static_cast<std::uint64_t>(rec->change_id),
                static_cast<std::uint64_t>(rec->province_id),
                rec->world_time);
            set_event_ref(art.event_ref, NewsSourceSubsystem::Military, rec->change_id, rec->world_time);
            (void)push_article(art);
        }

        // Pérdida territorial explícita únicamente cuando la nación perdida es la del jugador
        // (evita duplicar la noticia extranjera en dos artículos idénticos).
        if (rec->previous_owner != world::kNoNation && p_lost) {
            NewsArticle loss;
            loss.world_time = rec->world_time;
            loss.topic = NewsTopic::TerritorialLoss;
            loss.participants[0] = rec->previous_owner;
            loss.participants[1] = rec->new_owner;
            loss.participant_count = 2U;
            loss.province_id = rec->province_id;

            EventEvaluation ev{};
            ev.strategic_score = 86U;
            ev.magnitude_score = 82U;
            ev.player_relevance = 100U;
            ev.impact_score = 88U;
            ev.intervention_needed = true;
            ev.publish_newspaper = true;
            ev.raise_alert = true;
            ev.severity = AlertSeverity::Critical;
            ev.tier = AlertTier::Critical;

            apply_composed_text(
                loss,
                lang::format_territory_loss(
                    prev_n, new_n, prov, true,
                    static_cast<std::uint64_t>(rec->change_id) * 19ULL + rec->province_id));
            apply_evaluation(loss, ev);

            loss.dedup_key = hash_key(
                NewsSourceSubsystem::Military,
                NewsTopic::TerritorialLoss,
                static_cast<std::uint64_t>(rec->change_id),
                static_cast<std::uint64_t>(rec->previous_owner),
                rec->world_time);
            set_event_ref(loss.event_ref, NewsSourceSubsystem::Military, rec->change_id, rec->world_time);
            (void)push_article(loss);
        }
    }

    // 3. Naciones derrotadas por completo / anexionadas.
    for (const auto& rec : mil_->conflict_defeats()) {
        const bool p_victor = is_player_nation(rec.victor_nation);
        const bool p_defeated = is_player_nation(rec.defeated_nation);
        const std::string victor_n = nation_name_safe(rec.victor_nation);
        const std::string def_n = nation_name_safe(rec.defeated_nation);
        const std::string prov_n = province_name_safe(rec.last_province_id);

        std::int32_t naval_spoils = 0;
        std::int32_t air_spoils = 0;
        for (const auto& sp : rec.spoils) {
            if (sp.domain == military::UnitDomain::Naval) ++naval_spoils;
            else if (sp.domain == military::UnitDomain::Air) ++air_spoils;
        }

        NewsArticle art;
        art.world_time = rec.world_time;
        art.topic = NewsTopic::NationEliminated;
        art.participants[0] = rec.victor_nation;
        art.participants[1] = rec.defeated_nation;
        art.participant_count = 2U;
        art.province_id = rec.last_province_id;

        EventEvaluation ev{};
        ev.strategic_score = 98U;
        ev.magnitude_score = 100U;
        ev.player_relevance = (p_victor || p_defeated) ? 100U : 60U;
        ev.impact_score = 98U;
        ev.intervention_needed = p_victor && !rec.spoils_resolved && !rec.spoils.empty();
        ev.publish_newspaper = true;
        ev.raise_alert = p_victor || p_defeated || (!rec.spoils_resolved && !rec.spoils.empty());
        ev.severity = AlertSeverity::Critical;
        ev.tier = AlertTier::Critical;

        apply_composed_text(
            art,
            lang::format_nation_eliminated(
                victor_n, def_n, prov_n, naval_spoils, air_spoils, p_victor, p_defeated,
                static_cast<std::uint64_t>(rec.defeat_id) * 29ULL + rec.defeated_nation));
        apply_evaluation(art, ev);

        art.dedup_key = hash_key(
            NewsSourceSubsystem::Military,
            NewsTopic::NationEliminated,
            static_cast<std::uint64_t>(rec.defeat_id),
            static_cast<std::uint64_t>(rec.defeated_nation),
            rec.world_time);
        set_event_ref(art.event_ref, NewsSourceSubsystem::Military, rec.defeat_id, rec.world_time);
        (void)push_article(art);
    }
}

void NewspaperSystem::collect_provinces(simulation::WorldTime now) noexcept {
    if (pm_ == nullptr) return;

    // 1. Cambios de capital por caída / anexión.
    if (world_ != nullptr) {
        const std::size_t nc = std::min<std::size_t>(world_->nations.size(), 32U);
        for (std::size_t n = 0U; n < nc; ++n) {
            const std::uint16_t cur_cap = pm_->nation_capital(static_cast<std::uint8_t>(n));
            const std::uint16_t prev_cap = last_known_capital_[n];
            if (prev_cap != world::kNoProvince && cur_cap != prev_cap) {
                const std::string nat = nation_name_safe(static_cast<std::uint8_t>(n));
                const std::string old_c = province_name_safe(prev_cap);
                const std::string new_c = (cur_cap != world::kNoProvince) ? province_name_safe(cur_cap) : "una sede provisional";

                std::uint8_t captor = world::kNoNation;
                if (prev_cap < world_->provinces.size()) {
                    captor = world_->provinces[prev_cap].nation_id;
                }
                const bool was_captured = (captor != world::kNoNation && captor != n);
                const bool p_lost = is_player_nation(static_cast<std::uint8_t>(n));
                const bool p_cap = was_captured && is_player_nation(captor);

                NewsArticle art;
                art.world_time = now;
                art.topic = NewsTopic::CapitalFall;
                art.participants[0] = static_cast<std::uint8_t>(n);
                art.participant_count = 1U;
                if (was_captured) {
                    art.participants[1] = captor;
                    art.participant_count = 2U;
                }
                art.province_id = prev_cap;

                EventEvaluation ev{};
                ev.strategic_score = was_captured ? 100U : 72U;
                ev.magnitude_score = was_captured ? 95U : 60U;
                ev.player_relevance = p_lost ? 100U : (p_cap ? 92U : 50U);
                ev.impact_score = ev.strategic_score;
                ev.intervention_needed = p_lost;
                ev.publish_newspaper = true;
                ev.raise_alert = was_captured || p_lost; // Caída de capital sí alerta a Europa
                ev.severity = (p_lost || was_captured) ? AlertSeverity::Critical : AlertSeverity::Warning;
                ev.tier = alert_tier_from_severity(ev.severity);

                const std::string cap_n = was_captured ? nation_name_safe(captor) : "";
                apply_composed_text(
                    art,
                    lang::format_capital_event(nat, old_c, new_c, cap_n, was_captured, p_lost, p_cap,
                                               static_cast<std::uint64_t>(prev_cap) + static_cast<std::uint64_t>(now)));
                apply_evaluation(art, ev);

                art.dedup_key = hash_key(
                    NewsSourceSubsystem::Province,
                    NewsTopic::CapitalFall,
                    static_cast<std::uint64_t>(n),
                    static_cast<std::uint64_t>(prev_cap),
                    static_cast<std::int64_t>(cur_cap));
                set_event_ref(art.event_ref, NewsSourceSubsystem::Province, static_cast<std::uint32_t>(prev_cap), now);
                (void)push_article(art);
            }
            last_known_capital_[n] = cur_cap;
        }
    }

    // 2. Sucesos provinciales: revueltas, crisis de capital y obras estratégicas propias.
    const std::size_t pc = pm_->event_log_count();
    for (std::size_t i = pc; i > 0U; --i) {
        const auto* rec = pm_->recent_event(i - 1U);
        if (rec == nullptr) continue;

        const bool p_inv = is_player_nation(rec->nation_id);
        const bool is_revolt =
            contains_icase(rec->text, "revuelta") ||
            contains_icase(rec->text, "subleva") ||
            contains_icase(rec->text, "levantamiento");
        const bool is_capital =
            contains_icase(rec->text, "capital") &&
            (contains_icase(rec->text, "cae") || contains_icase(rec->text, "caída") ||
             contains_icase(rec->text, "caida") || contains_icase(rec->text, "traslad"));
        const bool is_construction =
            contains_icase(rec->text, "complet") ||
            contains_icase(rec->text, "finaliz") ||
            contains_icase(rec->text, "inaugur") ||
            contains_icase(rec->text, "reparad") ||
            contains_icase(rec->text, "reconstruid");

        const bool is_factory =
            contains_icase(rec->text, "Fábrica") ||
            contains_icase(rec->text, "Fabrica");
        const bool is_minor_bldg =
            contains_icase(rec->text, "Cuartel") ||
            contains_icase(rec->text, "Oficina") ||
            contains_icase(rec->text, "Taller");

        const bool is_strategic_work =
            is_factory ||
            contains_icase(rec->text, "Fortaleza") ||
            contains_icase(rec->text, "Ferrocarril") ||
            contains_icase(rec->text, "Puerto") ||
            contains_icase(rec->text, "Aeródromo") ||
            contains_icase(rec->text, "Aerodromo");

        if (!is_revolt && !is_capital && !is_construction) {
            continue;
        }

        // Regla editorial: las construcciones extranjeras rutinarias (p. ej. "cuartel en Chipre")
        // NO se publican ni en el periódico ni como alertas al jugador.
        if (is_construction && !is_revolt && !is_capital) {
            if (!p_inv && !config_.include_secondary_constructions) {
                ++diagnostics_.events_suppressed;
                continue;
            }
            if (is_minor_bldg && !config_.include_secondary_constructions) {
                ++diagnostics_.events_suppressed;
                continue;
            }
            if (!is_strategic_work && !config_.include_secondary_constructions) {
                ++diagnostics_.events_suppressed;
                continue;
            }
        }

        const std::string nat = nation_name_safe(rec->nation_id);
        const std::string prov = province_name_safe(rec->province_id);
        const std::uint32_t thash = make_short_hash32(rec->text);

        NewsArticle art;
        art.world_time = rec->world_time;
        art.participants[0] = rec->nation_id;
        art.participant_count = 1U;
        art.province_id = rec->province_id;

        EventEvaluation ev{};
        if (is_revolt) {
            art.topic = NewsTopic::Revolt;
            ev.strategic_score = 72U;
            ev.magnitude_score = 68U;
            ev.player_relevance = p_inv ? 95U : 22U;
            ev.impact_score = 70U;
            ev.intervention_needed = p_inv;
            ev.publish_newspaper = true;
            ev.raise_alert = p_inv;
            ev.severity = p_inv ? AlertSeverity::Critical : AlertSeverity::Warning;
            apply_composed_text(art, lang::format_revolt(nat, prov, p_inv, thash));
        } else if (is_capital) {
            art.topic = NewsTopic::CapitalFall;
            ev.strategic_score = 95U;
            ev.magnitude_score = 92U;
            ev.player_relevance = p_inv ? 100U : 45U;
            ev.impact_score = 92U;
            ev.intervention_needed = p_inv;
            ev.publish_newspaper = true;
            ev.raise_alert = true;
            ev.severity = AlertSeverity::Critical;
            apply_composed_text(art, lang::format_capital_event(nat, prov, "nueva sede", "", false, p_inv, false, thash));
        } else {
            art.topic = NewsTopic::MajorConstruction;
            ev.strategic_score = is_factory ? 52U : 38U;
            ev.magnitude_score = is_factory ? 58U : 40U;
            ev.player_relevance = p_inv ? 65U : 10U;
            ev.impact_score = 45U;
            ev.intervention_needed = false;
            ev.publish_newspaper = p_inv && is_factory; // Solo obras industriales mayores propias van a prensa
            ev.raise_alert = p_inv;                     // Aviso informativo de obra propia terminada
            ev.severity = AlertSeverity::Info;
            apply_composed_text(art, lang::format_major_construction(nat, prov, rec->text, p_inv, thash));
        }
        ev.tier = alert_tier_from_severity(ev.severity);
        apply_evaluation(art, ev);

        art.dedup_key = hash_key(
            NewsSourceSubsystem::Province,
            art.topic,
            static_cast<std::uint64_t>(rec->province_id),
            static_cast<std::uint64_t>(thash),
            rec->world_time);
        set_event_ref(art.event_ref, NewsSourceSubsystem::Province, thash % 100000U, rec->world_time);
        (void)push_article(art);
    }
}

void NewspaperSystem::collect_economy(simulation::WorldTime now) noexcept {
    if (econ_ == nullptr) return;

    // 1. Escaseces registradas por EconomySystem.
    const std::size_t sc = econ_->shortage_log_count();
    for (std::size_t i = sc; i > 0U; --i) {
        const auto* sw = econ_->recent_shortage(i - 1U);
        if (sw == nullptr || sw->deficit <= 0) continue;

        const bool p_inv = is_player_nation(sw->nation_id);
        const bool is_severe = (sw->deficit >= config_.min_foreign_shortage_deficit);
        if (!p_inv && !is_severe) {
            // Déficit extranjero leve y rutinario: ignorar.
            ++diagnostics_.events_suppressed;
            continue;
        }

        const std::string nat = nation_name_safe(sw->nation_id);
        const bool is_vital = (sw->resource == economy::ResourceId::Grain ||
                               sw->resource == economy::ResourceId::Coal ||
                               sw->resource == economy::ResourceId::Oil ||
                               sw->resource == economy::ResourceId::Money);

        EventEvaluation ev{};
        ev.strategic_score = is_severe ? 66U : 40U;
        ev.magnitude_score = static_cast<std::uint8_t>(std::min<std::int64_t>(100, sw->deficit * 2));
        ev.player_relevance = p_inv ? 92U : 18U;
        ev.impact_score = is_vital ? 75U : 52U;
        ev.intervention_needed = p_inv;
        ev.publish_newspaper = is_severe; // Solo crisis de abastecimiento graves van al periódico
        ev.raise_alert = p_inv;           // Solo escasez propia genera alerta
        if (p_inv && (sw->deficit >= 20 || is_vital)) {
            ev.severity = (sw->deficit >= 30) ? AlertSeverity::Critical : AlertSeverity::Urgent;
        } else {
            ev.severity = AlertSeverity::Warning;
        }
        ev.tier = alert_tier_from_severity(ev.severity);

        NewsArticle art;
        art.world_time = sw->world_time;
        art.topic = NewsTopic::EconomicCrisis;
        art.participants[0] = sw->nation_id;
        art.participant_count = 1U;
        if (sim_ != nullptr) {
            const auto d = simulation::time_to_date(sw->world_time, sim_->clock().epoch());
            art.group_key = hash_key(
                NewsSourceSubsystem::Economy,
                NewsTopic::EconomicCrisis,
                static_cast<std::uint64_t>(sw->nation_id),
                static_cast<std::uint64_t>(sw->resource),
                static_cast<std::int64_t>(date_day_key(d)));
        }

        apply_composed_text(
            art,
            lang::format_resource_shortage(nat, sw->resource, sw->deficit, p_inv,
                                           static_cast<std::uint64_t>(sw->cycle_number) + static_cast<std::uint64_t>(sw->resource)));
        apply_evaluation(art, ev);

        art.dedup_key = hash_key(
            NewsSourceSubsystem::Economy,
            NewsTopic::EconomicCrisis,
            static_cast<std::uint64_t>(sw->cycle_number),
            (static_cast<std::uint64_t>(sw->nation_id) << 8U) | static_cast<std::uint64_t>(sw->resource),
            sw->world_time);
        set_event_ref(art.event_ref, NewsSourceSubsystem::Economy,
                      static_cast<std::uint32_t>(sw->cycle_number & 0xFFFFFFFFULL), sw->world_time);
        (void)push_article(art);
    }

    // 2. Transiciones a riesgo fiscal Crítico / Insolvente.
    const std::size_t nc = std::min<std::size_t>(econ_->nation_count(), 32U);
    for (std::size_t n = 0U; n < nc; ++n) {
        const auto* ne = econ_->nation_economy(static_cast<std::uint8_t>(n));
        if (ne == nullptr) continue;
        const auto cur_risk = ne->forecast.insolvency_risk;
        const auto prev_risk = static_cast<economy::InsolvencyRisk>(last_known_insolvency_[n]);
        if ((cur_risk == economy::InsolvencyRisk::Critical ||
             cur_risk == economy::InsolvencyRisk::Insolvent) &&
            cur_risk != prev_risk) {
            const bool p_inv = is_player_nation(static_cast<std::uint8_t>(n));
            const std::string nat = nation_name_safe(static_cast<std::uint8_t>(n));
            const std::int64_t treasury =
                ne->resources[static_cast<std::size_t>(economy::ResourceId::Money)].stock;

            EventEvaluation ev{};
            ev.strategic_score = (cur_risk == economy::InsolvencyRisk::Insolvent) ? 84U : 68U;
            ev.magnitude_score = static_cast<std::uint8_t>(std::clamp(ne->forecast.insolvency_risk_score, 0, 100));
            ev.player_relevance = p_inv ? 100U : 25U;
            ev.impact_score = ev.strategic_score;
            ev.intervention_needed = p_inv;
            ev.publish_newspaper = true; // Crisis económicas nacionales sí son noticia mundial
            ev.raise_alert = p_inv;      // Alerta solo si afecta al jugador
            ev.severity = (p_inv && cur_risk == economy::InsolvencyRisk::Insolvent)
                ? AlertSeverity::Critical
                : (p_inv ? AlertSeverity::Urgent : AlertSeverity::Warning);
            ev.tier = alert_tier_from_severity(ev.severity);

            NewsArticle art;
            art.world_time = now;
            art.topic = NewsTopic::EconomicCrisis;
            art.participants[0] = static_cast<std::uint8_t>(n);
            art.participant_count = 1U;

            apply_composed_text(
                art,
                lang::format_fiscal_crisis(nat, cur_risk, ne->balance, treasury, p_inv,
                                           static_cast<std::uint64_t>(n) * 29ULL + static_cast<std::uint64_t>(cur_risk)));
            apply_evaluation(art, ev);

            art.dedup_key = hash_key(
                NewsSourceSubsystem::Economy,
                NewsTopic::EconomicCrisis,
                static_cast<std::uint64_t>(n) + 10000ULL,
                static_cast<std::uint64_t>(cur_risk),
                static_cast<std::int64_t>(date_day_key(simulation::time_to_date(now, sim_->clock().epoch()))));
            set_event_ref(art.event_ref, NewsSourceSubsystem::Economy,
                          static_cast<std::uint32_t>(n), now);
            (void)push_article(art);
        }
        last_known_insolvency_[n] = static_cast<std::uint8_t>(cur_risk);
    }
}

void NewspaperSystem::collect_market(simulation::WorldTime now) noexcept {
    if (market_ == nullptr) return;

    const auto& list = market_->agreements();
    for (std::size_t i = list.size(); i > 0U; --i) {
        const auto& ag = list[i - 1U];
        const bool is_disrupted =
            ag.state == economy::ContractState::SuspendedWar ||
            ag.state == economy::ContractState::SuspendedEmbargo ||
            ag.state == economy::ContractState::SuspendedBlockade ||
            ag.state == economy::ContractState::SuspendedShortage ||
            ag.state == economy::ContractState::SuspendedLogistics ||
            (ag.state == economy::ContractState::Cancelled &&
             (ag.end_reason == economy::AgreementEndReason::WarDeclared ||
              ag.end_reason == economy::AgreementEndReason::EmbargoImposed ||
              ag.end_reason == economy::AgreementEndReason::Blockade ||
              ag.end_reason == economy::AgreementEndReason::MissedPayments));
        if (!is_disrupted) continue;

        const bool a_player = !economy::is_outmap_actor(ag.actor_a) && is_player_nation(static_cast<std::uint8_t>(ag.actor_a));
        const bool b_player = !economy::is_outmap_actor(ag.actor_b) && is_player_nation(static_cast<std::uint8_t>(ag.actor_b));
        const bool p_inv = a_player || b_player;
        const bool major_geo =
            ag.state == economy::ContractState::SuspendedWar ||
            ag.state == economy::ContractState::SuspendedBlockade ||
            ag.state == economy::ContractState::SuspendedEmbargo ||
            ag.end_reason == economy::AgreementEndReason::WarDeclared ||
            ag.end_reason == economy::AgreementEndReason::Blockade;

        if (!p_inv && !major_geo) {
            continue;
        }

        const std::uint16_t self_actor = a_player ? ag.actor_a : (b_player ? ag.actor_b : ag.actor_a);
        const std::uint16_t partner_actor = (self_actor == ag.actor_a) ? ag.actor_b : ag.actor_a;
        const std::string na = market_->actor_name_es(self_actor);
        const std::string np = market_->actor_name_es(partner_actor);

        EventEvaluation ev{};
        ev.strategic_score = major_geo ? 68U : 48U;
        ev.magnitude_score = major_geo ? 64U : 50U;
        ev.player_relevance = p_inv ? 88U : 20U;
        ev.impact_score = major_geo ? 66U : 52U;
        ev.intervention_needed = p_inv;
        ev.publish_newspaper = major_geo;
        ev.raise_alert = p_inv;
        ev.severity = (p_inv && (ag.state == economy::ContractState::SuspendedWar ||
                                 ag.state == economy::ContractState::SuspendedBlockade ||
                                 ag.end_reason == economy::AgreementEndReason::MissedPayments))
            ? AlertSeverity::Urgent
            : AlertSeverity::Warning;
        ev.tier = alert_tier_from_severity(ev.severity);

        NewsArticle art;
        art.world_time = (ag.last_settled_time > 0) ? ag.last_settled_time : now;
        art.topic = NewsTopic::TradeDisruption;
        if (!economy::is_outmap_actor(self_actor)) {
            art.participants[0] = static_cast<std::uint8_t>(self_actor);
            art.participant_count = 1U;
        }
        if (!economy::is_outmap_actor(partner_actor) && art.participant_count < kMaxArticleParticipants) {
            art.participants[art.participant_count++] = static_cast<std::uint8_t>(partner_actor);
        }

        apply_composed_text(
            art,
            lang::format_trade_disruption(
                na, np, ag.state, ag.end_reason, ag.primary_resource(), p_inv, ag.agreement_id));
        apply_evaluation(art, ev);

        art.dedup_key = hash_key(
            NewsSourceSubsystem::Market,
            NewsTopic::TradeDisruption,
            ag.agreement_id,
            (static_cast<std::uint64_t>(ag.state) << 8U) | static_cast<std::uint64_t>(ag.end_reason),
            0);
        set_event_ref(art.event_ref, NewsSourceSubsystem::Market,
                      static_cast<std::uint32_t>(ag.agreement_id & 0xFFFFFFFFULL), art.world_time);
        (void)push_article(art);
    }
}

void NewspaperSystem::collect_border_threats(simulation::WorldTime now) noexcept {
    if (mil_ == nullptr || world_ == nullptr || diplo_ == nullptr || sim_ == nullptr) return;
    const std::int32_t dk = date_day_key(simulation::time_to_date(now, sim_->clock().epoch()));

    for (const auto& ar : mil_->armies()) {
        if (!ar.is_alive() || ar.owner_nation == player_nation_id_) continue;
        if (ar.location_province >= world_->provinces.size()) continue;
        const bool at_war = diplo_->is_at_war(ar.owner_nation, player_nation_id_);
        const auto rel = diplo_->relation(ar.owner_nation, player_nation_id_);
        const bool hostile = at_war || rel.state == ai::DiplomaticState::War || rel.opinion <= -35;
        if (!hostile) continue;

        const std::int32_t units = count_army_units(ar);
        const std::int32_t threshold = at_war ? config_.border_threat_war_units : config_.border_threat_peace_units;
        if (units < threshold) continue;

        const auto& src_prov = world_->provinces[ar.location_province];
        std::uint16_t threatened_pid = world::kNoProvince;
        for (const auto& nb : src_prov.neighbors) {
            if (nb.province_id < world_->provinces.size() &&
                world_->provinces[nb.province_id].nation_id == player_nation_id_) {
                threatened_pid = nb.province_id;
                break;
            }
        }
        if (threatened_pid == world::kNoProvince) continue;

        const std::string enemy_n = nation_name_safe(ar.owner_nation);
        const std::string p_prov = province_name_safe(threatened_pid);
        const std::string s_prov = province_name_safe(ar.location_province);

        EventEvaluation ev{};
        ev.strategic_score = at_war ? 78U : 58U;
        ev.magnitude_score = static_cast<std::uint8_t>(std::min<std::int32_t>(100, units * 8));
        ev.player_relevance = 96U;
        ev.impact_score = ev.strategic_score;
        ev.intervention_needed = true;
        ev.publish_newspaper = false; // Amenaza táctica fronteriza: alerta directa al jugador, no prensa mundial
        ev.raise_alert = true;
        ev.severity = at_war ? AlertSeverity::Critical : AlertSeverity::Urgent;
        ev.tier = alert_tier_from_severity(ev.severity);

        NewsArticle art;
        art.world_time = now;
        art.topic = NewsTopic::BorderThreat;
        art.participants[0] = ar.owner_nation;
        art.participants[1] = player_nation_id_;
        art.participant_count = 2U;
        art.province_id = threatened_pid;
        art.group_key = hash_key(
            NewsSourceSubsystem::Military,
            NewsTopic::BorderThreat,
            static_cast<std::uint64_t>(ar.owner_nation),
            static_cast<std::uint64_t>(threatened_pid),
            static_cast<std::int64_t>(dk));

        apply_composed_text(
            art,
            lang::format_border_threat(enemy_n, p_prov, s_prov, units, at_war,
                                       static_cast<std::uint64_t>(ar.id) + static_cast<std::uint64_t>(dk)));
        apply_evaluation(art, ev);

        art.dedup_key = hash_key(
            NewsSourceSubsystem::Military,
            NewsTopic::BorderThreat,
            static_cast<std::uint64_t>(ar.owner_nation),
            static_cast<std::uint64_t>(threatened_pid),
            static_cast<std::int64_t>(dk));
        set_event_ref(art.event_ref, NewsSourceSubsystem::Military, ar.id, now);
        (void)push_article(art);
    }
}

void NewspaperSystem::collect_intelligence(simulation::WorldTime /*now*/) noexcept {
    if (intel_ == nullptr) return;

    // Regla estricta de niebla de guerra: solo se publica espionaje DESCUBIERTO (detected == true).
    const std::size_t ic = intel_->event_count();
    for (std::size_t i = ic; i > 0U; --i) {
        const auto* rec = intel_->recent_event(i - 1U);
        if (rec == nullptr || !rec->detected) continue;

        const bool p_tgt = is_player_nation(rec->target_nation);
        const bool p_act = is_player_nation(rec->actor_nation);
        const bool p_inv = p_tgt || p_act;
        const std::string actor = nation_name_safe(rec->actor_nation);
        const std::string target = nation_name_safe(rec->target_nation);
        const std::uint32_t shash = make_short_hash32(rec->summary);

        EventEvaluation ev{};
        ev.strategic_score = 56U;
        ev.magnitude_score = rec->succeeded ? 65U : 45U;
        ev.player_relevance = p_inv ? 88U : 15U;
        ev.impact_score = rec->succeeded ? 62U : 40U;
        ev.intervention_needed = p_tgt;
        ev.publish_newspaper = true;
        ev.raise_alert = p_inv; // Solo espionaje que nos afecte genera alerta directa
        ev.severity = p_tgt ? AlertSeverity::Urgent : AlertSeverity::Warning;
        ev.tier = alert_tier_from_severity(ev.severity);

        NewsArticle art;
        art.world_time = rec->world_time;
        art.topic = NewsTopic::EspionageDiscovered;
        art.participants[0] = rec->actor_nation;
        art.participants[1] = rec->target_nation;
        art.participant_count = 2U;

        apply_composed_text(
            art,
            lang::format_espionage_discovered(actor, target, rec->op_type, rec->succeeded, p_tgt, p_act, shash));
        apply_evaluation(art, ev);

        art.dedup_key = hash_key(
            NewsSourceSubsystem::Intelligence,
            NewsTopic::EspionageDiscovered,
            (static_cast<std::uint64_t>(rec->actor_nation) << 8U) | static_cast<std::uint64_t>(rec->target_nation),
            static_cast<std::uint64_t>(shash),
            rec->world_time);
        set_event_ref(art.event_ref, NewsSourceSubsystem::Intelligence, shash % 100000U, rec->world_time);
        (void)push_article(art);
    }
}

void NewspaperSystem::collect_politics(simulation::WorldTime /*now*/) noexcept {
    if (politics_ == nullptr) return;

    const std::size_t lc = politics_->log_count();
    for (std::size_t i = lc; i > 0U; --i) {
        const auto* rec = politics_->recent_log(i - 1U);
        if (rec == nullptr) continue;

        const bool is_hyp = (rec->origin == politics::EventOrigin::Hypothetical);
        const bool p_inv = (rec->focus_nation == player_nation_id_) || (rec->focus_nation == world::kNoNation);
        const std::string nat = nation_name_safe(rec->focus_nation);

        EventEvaluation ev{};
        ev.strategic_score = is_hyp ? 74U : 90U;
        ev.magnitude_score = is_hyp ? 70U : 85U;
        ev.player_relevance = p_inv ? 85U : 40U;
        ev.impact_score = ev.strategic_score;
        ev.intervention_needed = false;
        ev.publish_newspaper = true;
        ev.raise_alert = p_inv || !is_hyp; // Grandes crisis históricas sí merecen conciencia informativa
        ev.severity = is_hyp ? AlertSeverity::Warning : AlertSeverity::Urgent;
        ev.tier = alert_tier_from_severity(ev.severity);

        NewsArticle art;
        art.world_time = rec->world_time;
        art.topic = NewsTopic::HistoricalEvent;
        art.is_hypothetical = is_hyp;
        art.participants[0] = rec->focus_nation;
        art.participant_count = (rec->focus_nation != world::kNoNation) ? 1U : 0U;

        apply_composed_text(
            art,
            lang::format_historical_event(
                nat, rec->title, rec->source_short, rec->effect_summary, is_hyp, p_inv,
                static_cast<std::uint64_t>(rec->event_id)));
        apply_evaluation(art, ev);

        art.dedup_key = hash_key(
            NewsSourceSubsystem::Politics,
            NewsTopic::HistoricalEvent,
            static_cast<std::uint64_t>(rec->event_id),
            static_cast<std::uint64_t>(rec->chosen_option),
            rec->world_time);
        set_event_ref(art.event_ref, NewsSourceSubsystem::Politics,
                      static_cast<std::uint32_t>(rec->event_id), rec->world_time);
        (void)push_article(art);
    }
}

void NewspaperSystem::collect_victory_and_ranking(
    simulation::WorldTime now,
    bool force_daily_bulletin) noexcept {
    if (victory_ == nullptr) return;

    // 1. Fin de campaña (publicado una sola vez).
    if (victory_->has_ended() && !campaign_end_reported_) {
        campaign_end_reported_ = true;
        const auto& sum = victory_->campaign_summary();
        NewsArticle art;
        art.world_time = (sum.ended_time > 0) ? sum.ended_time : now;
        art.topic = NewsTopic::RankingUpdate;
        art.participants[0] = sum.winner_nation;
        art.participant_count = (sum.winner_nation != world::kNoNation) ? 1U : 0U;

        EventEvaluation ev{};
        ev.strategic_score = 100U;
        ev.magnitude_score = 100U;
        ev.player_relevance = 100U;
        ev.impact_score = 100U;
        ev.intervention_needed = true;
        ev.publish_newspaper = true;
        ev.raise_alert = true;
        ev.severity = AlertSeverity::Critical;
        ev.tier = AlertTier::Critical;
        apply_evaluation(art, ev);

        char hbuf[96];
        std::snprintf(hbuf, sizeof(hbuf), "Fin de campaña: %s", victory::campaign_outcome_es(sum.outcome));
        copy_cstr(art.headline, sizeof(art.headline), hbuf);
        copy_cstr(art.alert_headline, sizeof(art.alert_headline), hbuf);
        char bbuf[512];
        std::snprintf(bbuf, sizeof(bbuf),
                      "Vencedor: %s. %s. Jornada %d, puesto final del jugador: #%d (%d puntos de victoria).",
                      sum.winner_label, sum.end_reason_es,
                      static_cast<int>(sum.elapsed_days),
                      static_cast<int>(sum.player_final_rank),
                      static_cast<int>(sum.player_victory_points));
        copy_cstr(art.body, sizeof(art.body), bbuf);
        copy_cstr(art.alert_body, sizeof(art.alert_body), bbuf);

        art.dedup_key = hash_key(
            NewsSourceSubsystem::Victory,
            NewsTopic::RankingUpdate,
            999999ULL,
            static_cast<std::uint64_t>(sum.outcome),
            art.world_time);
        set_event_ref(art.event_ref, NewsSourceSubsystem::Victory, 999U, art.world_time);
        (void)push_article(art);
    }

    // 2. Boletín diario de clasificación (solo en el periódico, NO genera alerta en la campana).
    if (!force_daily_bulletin) return;
    const auto& nr = victory_->national_ranking();
    if (nr.empty() || sim_ == nullptr) return;

    const simulation::WorldDate cur_d = simulation::time_to_date(now, sim_->clock().epoch());
    const std::int32_t dk = date_day_key(cur_d);
    if (dk == last_ranking_day_key_) return;
    last_ranking_day_key_ = dk;

    NewsArticle art;
    art.world_time = now;
    art.topic = NewsTopic::RankingUpdate;

    EventEvaluation ev{};
    ev.strategic_score = 45U;
    ev.magnitude_score = 40U;
    ev.player_relevance = 30U;
    ev.impact_score = 35U;
    ev.intervention_needed = false;
    ev.publish_newspaper = true;
    ev.raise_alert = false; // El boletín de puntos no debe distraer las alertas operativas
    ev.severity = AlertSeverity::Info;
    ev.tier = AlertTier::Informative;
    apply_evaluation(art, ev);

    const std::size_t top_n = std::min<std::size_t>(nr.size(), 3U);
    art.participant_count = static_cast<std::uint8_t>(top_n);
    for (std::size_t i = 0U; i < top_n; ++i) {
        art.participants[i] = nr[i].nation_id;
    }

    const std::string leader = nation_name_safe(nr[0].nation_id);
    std::snprintf(art.headline, sizeof(art.headline),
                  "Balance de potencias: %s encabeza la clasificación", leader.c_str());

    std::string body = "Principales potencias del día: ";
    for (std::size_t i = 0U; i < top_n; ++i) {
        if (i > 0U) body += "; ";
        char entry[96];
        std::snprintf(entry, sizeof(entry), "%d.º %s (%d PV)",
                      static_cast<int>(nr[i].rank),
                      nation_name_safe(nr[i].nation_id).c_str(),
                      static_cast<int>(nr[i].victory_points));
        body += entry;
    }
    body += ".";
    copy_cstr(art.body, sizeof(art.body), body.c_str());

    art.dedup_key = hash_key(
        NewsSourceSubsystem::Victory,
        NewsTopic::RankingUpdate,
        static_cast<std::uint64_t>(dk),
        static_cast<std::uint64_t>(nr[0].nation_id),
        static_cast<std::int64_t>(nr[0].victory_points));
    set_event_ref(art.event_ref, NewsSourceSubsystem::Victory, static_cast<std::uint32_t>(dk), now);
    (void)push_article(art);
}

const NewspaperEdition* NewspaperSystem::edition_at(std::size_t index) const noexcept {
    return (index < editions_.size()) ? &editions_[index] : nullptr;
}

const NewspaperEdition* NewspaperSystem::find_edition(std::uint32_t edition_number) const noexcept {
    for (const auto& ed : editions_) {
        if (ed.edition_number == edition_number) return &ed;
    }
    return nullptr;
}

const NewspaperEdition* NewspaperSystem::latest_edition() const noexcept {
    return editions_.empty() ? nullptr : &editions_.back();
}

const NewsArticle* NewspaperSystem::find_article(std::uint32_t article_id) const noexcept {
    for (const auto& a : articles_) {
        if (a.article_id == article_id) return &a;
    }
    return nullptr;
}

std::vector<const NewsArticle*> NewspaperSystem::articles_in_edition(std::uint32_t edition_number) const {
    std::vector<const NewsArticle*> out;
    const NewspaperEdition* ed = find_edition(edition_number);
    if (ed == nullptr) return out;
    out.reserve(ed->article_ids.size());
    for (std::uint32_t aid : ed->article_ids) {
        const NewsArticle* a = find_article(aid);
        if (a != nullptr && a->publish_newspaper) out.push_back(a);
    }
    std::sort(out.begin(), out.end(), [](const NewsArticle* a, const NewsArticle* b) {
        const int sa = static_cast<int>(a->strategic_score) * 4 + severity_rank(a->severity) * 180 + topic_priority(a->topic);
        const int sb = static_cast<int>(b->strategic_score) * 4 + severity_rank(b->severity) * 180 + topic_priority(b->topic);
        if (sa != sb) return sa > sb;
        return a->article_id > b->article_id;
    });
    return out;
}

std::vector<const NewsArticle*> NewspaperSystem::query_alerts(
    bool filter_by_category,
    AlertCategory category,
    bool unread_only,
    AlertSeverity min_severity) const {
    std::vector<const NewsArticle*> out;
    for (auto it = articles_.rbegin(); it != articles_.rend(); ++it) {
        if (!it->is_player_alert) continue;
        if (filter_by_category && it->category != category) continue;
        if (unread_only && it->read) continue;
        if (severity_rank(it->severity) < severity_rank(min_severity)) continue;
        out.push_back(&(*it));
    }
    return out;
}

std::vector<const NewsArticle*> NewspaperSystem::query_alerts_by_tier(
    bool filter_by_category,
    AlertCategory category,
    bool filter_by_tier,
    AlertTier tier,
    bool unread_only) const {
    std::vector<const NewsArticle*> out;
    for (auto it = articles_.rbegin(); it != articles_.rend(); ++it) {
        if (!it->is_player_alert) continue;
        if (filter_by_category && it->category != category) continue;
        if (filter_by_tier && it->tier != tier) continue;
        if (unread_only && it->read) continue;
        out.push_back(&(*it));
    }
    return out;
}

std::size_t NewspaperSystem::unread_alert_count() const noexcept {
    std::size_t count = 0U;
    for (const auto& a : articles_) {
        if (a.is_player_alert && !a.read) ++count;
    }
    return count;
}

std::size_t NewspaperSystem::unread_count_for_category(AlertCategory category) const noexcept {
    std::size_t count = 0U;
    for (const auto& a : articles_) {
        if (a.is_player_alert && !a.read && a.category == category) ++count;
    }
    return count;
}

std::size_t NewspaperSystem::unread_count_for_tier(AlertTier tier) const noexcept {
    std::size_t count = 0U;
    for (const auto& a : articles_) {
        if (a.is_player_alert && !a.read && a.tier == tier) ++count;
    }
    return count;
}

bool NewspaperSystem::should_notify_toast(const NewsArticle& article) const noexcept {
    return notif_prefs_.matches_toast(
        article.is_player_alert,
        article.publish_newspaper,
        article.strategic_score,
        article.topic,
        article.tier);
}

bool NewspaperSystem::matches_notification_filter(const NewsArticle& article) const noexcept {
    if (!article.is_player_alert) return false;
    if (!notif_prefs_.apply_filter_to_center) return true;
    return notif_prefs_.matches_alert(true, article.topic, article.tier);
}

std::vector<const NewsArticle*> NewspaperSystem::query_alerts_filtered(
    bool filter_by_category,
    AlertCategory category,
    bool unread_only,
    bool apply_preferences) const {
    std::vector<const NewsArticle*> out;
    for (auto it = articles_.rbegin(); it != articles_.rend(); ++it) {
        if (!it->is_player_alert) continue;
        if (apply_preferences && !matches_notification_filter(*it)) continue;
        if (filter_by_category && it->category != category) continue;
        if (unread_only && it->read) continue;
        out.push_back(&(*it));
    }
    return out;
}

std::size_t NewspaperSystem::filtered_unread_alert_count() const noexcept {
    std::size_t count = 0U;
    for (const auto& a : articles_) {
        if (!a.read && matches_notification_filter(a)) ++count;
    }
    return count;
}

std::size_t NewspaperSystem::filtered_unread_count_for_category(AlertCategory category) const noexcept {
    std::size_t count = 0U;
    for (const auto& a : articles_) {
        if (!a.read && a.category == category && matches_notification_filter(a)) ++count;
    }
    return count;
}

std::size_t NewspaperSystem::mark_filtered_read(bool filter_by_category, AlertCategory category) noexcept {
    std::size_t n = 0U;
    for (auto& a : articles_) {
        if (!a.read && matches_notification_filter(a)) {
            if (filter_by_category && a.category != category) continue;
            a.read = true;
            ++n;
        }
    }
    if (n > 0U) diagnostics_.checksum = compute_checksum();
    return n;
}

bool NewspaperSystem::mark_article_read(std::uint32_t article_id) noexcept {
    for (auto& a : articles_) {
        if (a.article_id == article_id) {
            if (a.read) return false;
            a.read = true;
            diagnostics_.checksum = compute_checksum();
            return true;
        }
    }
    return false;
}

std::size_t NewspaperSystem::mark_all_read() noexcept {
    std::size_t n = 0U;
    for (auto& a : articles_) {
        if (a.is_player_alert && !a.read) {
            a.read = true;
            ++n;
        }
    }
    if (n > 0U) diagnostics_.checksum = compute_checksum();
    return n;
}

std::size_t NewspaperSystem::mark_category_read(AlertCategory category) noexcept {
    std::size_t n = 0U;
    for (auto& a : articles_) {
        if (a.is_player_alert && !a.read && a.category == category) {
            a.read = true;
            ++n;
        }
    }
    if (n > 0U) diagnostics_.checksum = compute_checksum();
    return n;
}

std::string NewspaperSystem::build_edition_report_es(std::uint32_t edition_number) const {
    const NewspaperEdition* ed = find_edition(edition_number);
    if (ed == nullptr) return "Edición no encontrada en el archivo.";
    char hdr[160];
    std::snprintf(hdr, sizeof(hdr), "EL DIARIO EUROPEO — Edición N.º %u (%02d/%02d/%04d)\n",
                  static_cast<unsigned int>(ed->edition_number),
                  ed->date.day, ed->date.month, ed->date.year);
    std::string out(hdr);
    const auto list = articles_in_edition(edition_number);
    for (const NewsArticle* a : list) {
        char line[680];
        std::snprintf(line, sizeof(line), "[%s | %s] %s\n  %s\n  Naciones: %s\n",
                      alert_category_short_es(a->category),
                      news_topic_es(a->topic),
                      a->headline,
                      a->body,
                      a->participants_label);
        out += line;
    }
    return out;
}

std::uint64_t NewspaperSystem::compute_checksum() const noexcept {
    std::uint64_t h = 14695981039346656037ULL;
    h = fnv1a_mix_u64(h, next_article_id_);
    h = fnv1a_mix_u64(h, next_edition_number_);
    h = fnv1a_mix_u64(h, diagnostics_.articles_generated);
    h = fnv1a_mix_u64(h, diagnostics_.editions_published);
    h = fnv1a_mix_u64(h, static_cast<std::uint64_t>(articles_.size()));
    for (const auto& a : articles_) {
        h = fnv1a_mix_u64(h, a.article_id);
        h = fnv1a_mix_u64(h, a.edition_number);
        h = fnv1a_mix_u64(h, a.dedup_key);
        h = fnv1a_mix_u64(h, static_cast<std::uint64_t>(a.read ? 1U : 0U));
        h = fnv1a_mix_u64(h, static_cast<std::uint64_t>(a.group_count));
        h = fnv1a_mix_u64(h, static_cast<std::uint64_t>((a.publish_newspaper ? 2U : 0U) | (a.is_player_alert ? 1U : 0U)));
        h = fnv1a_mix_bytes(h, a.headline, std::strlen(a.headline));
    }
    h = fnv1a_mix_u64(h, static_cast<std::uint64_t>(editions_.size()));
    for (const auto& ed : editions_) {
        h = fnv1a_mix_u64(h, ed.edition_number);
        h = fnv1a_mix_u64(h, ed.lead_article_id);
        h = fnv1a_mix_u64(h, ed.total_articles_published);
    }
    return h;
}

bool NewspaperSystem::export_binary(std::vector<std::uint8_t>& out) const noexcept {
    try {
        out.clear();
        persistence::BinaryWriter w(out);
        w.write_bytes(kNewsMagic, sizeof(kNewsMagic));
        w.write_u32(kNewsSchemaVersionV4);
        w.write_u8(player_nation_id_);
        w.write_u32(next_article_id_);
        w.write_u32(next_edition_number_);
        w.write_bool(campaign_end_reported_);
        w.write_i32(last_ranking_day_key_);

        w.write_u64(diagnostics_.articles_generated);
        w.write_u64(diagnostics_.duplicates_blocked);
        w.write_u64(diagnostics_.editions_published);
        w.write_u64(diagnostics_.articles_compacted);
        w.write_u64(diagnostics_.editions_compacted);
        w.write_u64(diagnostics_.next_publish_event_id);
        w.write_i64(diagnostics_.next_publish_time);
        w.write_u64(diagnostics_.newspaper_published);
        w.write_u64(diagnostics_.player_alerts_raised);
        w.write_u64(diagnostics_.events_suppressed);
        w.write_u64(diagnostics_.alerts_grouped);

        for (std::size_t i = 0U; i < 64U; ++i) {
            w.write_u16(last_known_capital_[i]);
            w.write_u8(last_known_insolvency_[i]);
        }

        w.write_u32(static_cast<std::uint32_t>(seen_count_));
        w.write_u32(static_cast<std::uint32_t>(seen_head_));
        for (std::size_t i = 0U; i < seen_count_; ++i) {
            w.write_u64(seen_keys_[i]);
        }

        w.write_u32(static_cast<std::uint32_t>(articles_.size()));
        for (const auto& a : articles_) {
            w.write_u32(a.article_id);
            w.write_u32(a.edition_number);
            w.write_i64(a.world_time);
            w.write_i32(a.date.year);
            w.write_i32(a.date.month);
            w.write_i32(a.date.day);
            w.write_i32(a.date.hour);
            w.write_i32(a.date.minute);
            w.write_i32(a.date.second);
            w.write_u8(static_cast<std::uint8_t>(a.topic));
            w.write_u8(static_cast<std::uint8_t>(a.category));
            w.write_u8(static_cast<std::uint8_t>(a.severity));
            w.write_u8(static_cast<std::uint8_t>(a.tier));
            w.write_bool(a.publish_newspaper);
            w.write_bool(a.is_player_alert);
            w.write_bool(a.intervention_needed);
            w.write_u16(a.group_count);
            w.write_u8(a.strategic_score);
            w.write_u8(a.participant_count);
            for (std::size_t p = 0U; p < kMaxArticleParticipants; ++p) {
                w.write_u8(a.participants[p]);
            }
            w.write_u16(a.province_id);
            w.write_bool(a.read);
            w.write_bool(a.is_hypothetical);
            w.write_u64(a.dedup_key);
            w.write_u64(a.group_key);
            w.write_u8(static_cast<std::uint8_t>(a.event_ref.source));
            w.write_u32(a.event_ref.source_record_id);
            w.write_i64(a.event_ref.world_time);
            w.write_fixed_cstr(a.event_ref.code, sizeof(a.event_ref.code));
            w.write_fixed_cstr(a.headline, sizeof(a.headline));
            w.write_fixed_cstr(a.body, sizeof(a.body));
            w.write_fixed_cstr(a.alert_headline, sizeof(a.alert_headline));
            w.write_fixed_cstr(a.alert_body, sizeof(a.alert_body));
            w.write_fixed_cstr(a.alert_action_hint, sizeof(a.alert_action_hint));
            w.write_fixed_cstr(a.participants_label, sizeof(a.participants_label));
            w.write_fixed_cstr(a.province_label, sizeof(a.province_label));
        }

        w.write_u32(static_cast<std::uint32_t>(editions_.size()));
        for (const auto& ed : editions_) {
            w.write_u32(ed.edition_number);
            w.write_i32(ed.date.year);
            w.write_i32(ed.date.month);
            w.write_i32(ed.date.day);
            w.write_i64(ed.publish_time);
            w.write_u32(ed.lead_article_id);
            w.write_u32(ed.total_articles_published);
            w.write_fixed_cstr(ed.lead_headline, sizeof(ed.lead_headline));
            w.write_u32(static_cast<std::uint32_t>(ed.article_ids.size()));
            for (std::uint32_t aid : ed.article_ids) {
                w.write_u32(aid);
            }
        }

        // Bloque v3: preferencias personalizables de notificaciones
        for (std::size_t i = 0U; i < kNewsTopicCount; ++i) {
            w.write_bool(notif_prefs_.enabled_topics[i]);
        }
        w.write_u8(static_cast<std::uint8_t>(notif_prefs_.min_tier));
        w.write_bool(notif_prefs_.notify_world_headlines);
        w.write_bool(notif_prefs_.play_sound);
        w.write_bool(notif_prefs_.show_province_pulse);
        w.write_bool(notif_prefs_.apply_filter_to_center);
        return true;
    } catch (...) {
        return false;
    }
}

bool NewspaperSystem::import_binary(const std::uint8_t* data, std::size_t size) noexcept {
    if (data == nullptr || size < 16U) return false;
    try {
        persistence::BinaryReader r(data, size);
        char magic[4] = {};
        std::uint32_t version = 0U;
        if (!r.read_bytes(magic, sizeof(magic)) || std::memcmp(magic, kNewsMagic, sizeof(kNewsMagic)) != 0) {
            return false;
        }
        if (!r.read_u32(version) ||
            (version != kNewsSchemaVersionV1 && version != kNewsSchemaVersionV2 &&
             version != kNewsSchemaVersionV3 && version != kNewsSchemaVersionV4)) {
            return false;
        }
        const bool is_v2 = (version >= kNewsSchemaVersionV2);
        const bool is_v3 = (version >= kNewsSchemaVersionV3);
        const bool is_v4 = (version >= kNewsSchemaVersionV4);

        std::uint8_t pn = 0U;
        std::uint32_t na = 1U, ne = 1U;
        bool cer = false;
        std::int32_t lrdk = -1;
        if (!r.read_u8(pn) || !r.read_u32(na) || !r.read_u32(ne) ||
            !r.read_bool(cer) || !r.read_i32(lrdk)) {
            return false;
        }

        NewspaperDiagnostics diag = {};
        if (!r.read_u64(diag.articles_generated) || !r.read_u64(diag.duplicates_blocked) ||
            !r.read_u64(diag.editions_published) || !r.read_u64(diag.articles_compacted) ||
            !r.read_u64(diag.editions_compacted) || !r.read_u64(diag.next_publish_event_id) ||
            !r.read_i64(diag.next_publish_time)) {
            return false;
        }
        if (is_v2) {
            if (!r.read_u64(diag.newspaper_published) || !r.read_u64(diag.player_alerts_raised) ||
                !r.read_u64(diag.events_suppressed) || !r.read_u64(diag.alerts_grouped)) {
                return false;
            }
        }

        std::array<std::uint16_t, 64> cap = {};
        std::array<std::uint8_t, 64> ins = {};
        for (std::size_t i = 0U; i < 64U; ++i) {
            if (!r.read_u16(cap[i]) || !r.read_u8(ins[i])) return false;
        }

        std::uint32_t sc = 0U, sh = 0U;
        if (!r.read_u32(sc) || !r.read_u32(sh) || sc > kMaxSeenDedupKeys) return false;
        std::array<std::uint64_t, kMaxSeenDedupKeys> sk = {};
        for (std::size_t i = 0U; i < sc; ++i) {
            if (!r.read_u64(sk[i])) return false;
        }

        std::uint32_t ac = 0U;
        if (!r.read_u32(ac) || ac > 4096U) return false;
        std::vector<NewsArticle> arts(ac);
        for (std::uint32_t i = 0U; i < ac; ++i) {
            auto& a = arts[i];
            std::uint8_t t = 0U, c = 0U, s = 0U, tier_b = 0U, src = 0U;
            if (!r.read_u32(a.article_id) || !r.read_u32(a.edition_number) || !r.read_i64(a.world_time) ||
                !r.read_i32(a.date.year) || !r.read_i32(a.date.month) || !r.read_i32(a.date.day) ||
                !r.read_i32(a.date.hour) || !r.read_i32(a.date.minute) || !r.read_i32(a.date.second) ||
                !r.read_u8(t) || !r.read_u8(c) || !r.read_u8(s)) {
                return false;
            }
            a.topic = static_cast<NewsTopic>(t);
            a.category = static_cast<AlertCategory>(c);
            a.severity = static_cast<AlertSeverity>(s);
            if (is_v2) {
                if (!r.read_u8(tier_b) || !r.read_bool(a.publish_newspaper) ||
                    !r.read_bool(a.is_player_alert) || !r.read_bool(a.intervention_needed) ||
                    !r.read_u16(a.group_count) || !r.read_u8(a.strategic_score)) {
                    return false;
                }
                a.tier = static_cast<AlertTier>(tier_b);
            } else {
                a.tier = alert_tier_from_severity(a.severity);
                a.publish_newspaper = true;
                a.is_player_alert = true;
                a.group_count = 1U;
            }
            if (!r.read_u8(a.participant_count)) return false;
            for (std::size_t p = 0U; p < kMaxArticleParticipants; ++p) {
                if (!r.read_u8(a.participants[p])) return false;
            }
            if (!r.read_u16(a.province_id) || !r.read_bool(a.read) || !r.read_bool(a.is_hypothetical) ||
                !r.read_u64(a.dedup_key)) {
                return false;
            }
            if (is_v2) {
                if (!r.read_u64(a.group_key)) return false;
            }
            if (!r.read_u8(src) ||
                !r.read_u32(a.event_ref.source_record_id) || !r.read_i64(a.event_ref.world_time) ||
                !r.read_fixed_cstr(a.event_ref.code, sizeof(a.event_ref.code)) ||
                !r.read_fixed_cstr(a.headline, sizeof(a.headline)) ||
                !r.read_fixed_cstr(a.body, sizeof(a.body))) {
                return false;
            }
            if (is_v2) {
                if (!r.read_fixed_cstr(a.alert_headline, sizeof(a.alert_headline)) ||
                    !r.read_fixed_cstr(a.alert_body, sizeof(a.alert_body)) ||
                    !r.read_fixed_cstr(a.alert_action_hint, sizeof(a.alert_action_hint))) {
                    return false;
                }
            }
            if (!r.read_fixed_cstr(a.participants_label, sizeof(a.participants_label)) ||
                !r.read_fixed_cstr(a.province_label, sizeof(a.province_label))) {
                return false;
            }
            a.event_ref.source = static_cast<NewsSourceSubsystem>(src);
        }

        std::uint32_t ec = 0U;
        if (!r.read_u32(ec) || ec > 512U) return false;
        std::vector<NewspaperEdition> eds(ec);
        for (std::uint32_t i = 0U; i < ec; ++i) {
            auto& ed = eds[i];
            std::uint32_t idc = 0U;
            if (!r.read_u32(ed.edition_number) || !r.read_i32(ed.date.year) ||
                !r.read_i32(ed.date.month) || !r.read_i32(ed.date.day) ||
                !r.read_i64(ed.publish_time) || !r.read_u32(ed.lead_article_id) ||
                !r.read_u32(ed.total_articles_published) ||
                !r.read_fixed_cstr(ed.lead_headline, sizeof(ed.lead_headline)) ||
                !r.read_u32(idc) || idc > 4096U) {
                return false;
            }
            ed.article_ids.resize(idc);
            for (std::uint32_t j = 0U; j < idc; ++j) {
                if (!r.read_u32(ed.article_ids[j])) return false;
            }
        }

        NotificationPreferences loaded_prefs;
        if (is_v3) {
            const std::size_t topic_count = is_v4 ? kNewsTopicCount : 16U;
            for (std::size_t i = 0U; i < topic_count; ++i) {
                if (!r.read_bool(loaded_prefs.enabled_topics[i])) return false;
            }
            if (!is_v4 && kNewsTopicCount > 16U) {
                loaded_prefs.enabled_topics[16U] = true;
            }
            std::uint8_t min_tier_b = 0U;
            if (!r.read_u8(min_tier_b) ||
                !r.read_bool(loaded_prefs.notify_world_headlines) ||
                !r.read_bool(loaded_prefs.play_sound) ||
                !r.read_bool(loaded_prefs.show_province_pulse) ||
                !r.read_bool(loaded_prefs.apply_filter_to_center)) {
                return false;
            }
            if (min_tier_b <= static_cast<std::uint8_t>(AlertTier::Critical)) {
                loaded_prefs.min_tier = static_cast<AlertTier>(min_tier_b);
            }
        }

        player_nation_id_ = pn;
        next_article_id_ = na;
        next_edition_number_ = ne;
        campaign_end_reported_ = cer;
        last_ranking_day_key_ = lrdk;
        last_known_capital_ = cap;
        last_known_insolvency_ = ins;
        seen_count_ = sc;
        seen_head_ = (sh < kMaxSeenDedupKeys) ? sh : 0U;
        seen_keys_ = sk;
        articles_ = std::move(arts);
        editions_ = std::move(eds);
        notif_prefs_ = loaded_prefs;
        diagnostics_ = diag;
        diagnostics_.checksum = compute_checksum();
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace engine::newspaper
