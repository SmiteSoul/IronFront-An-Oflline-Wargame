#include "engine/ai/ai_manager.hpp"

#include <algorithm>

#include "engine/persistence/binary_codec.hpp"
#include "engine/platform/platform.hpp"
#include "engine/world/rng_noise.hpp"

namespace engine::ai {

void AIManager::reset() noexcept {
    if (mil_ != nullptr) {
        mil_->set_hostility_predicate(nullptr, nullptr);
        mil_->set_transit_predicate(nullptr, nullptr);
        mil_->set_neutral_trespass_callback(nullptr, nullptr);
    }
    doctrine_.clear();
    diplomacy_.reset();
    intelligence_.reset();
    nations_.clear();
    world_ = nullptr;
    sim_ = nullptr;
    econ_ = nullptr;
    mil_ = nullptr;
    pm_ = nullptr;
    market_ = nullptr;
    victory_ = nullptr;
    diagnostics_ = {};
    initialized_ = false;
}

core::Error AIManager::initialize(
    world::WorldMap& world,
    simulation::SimulationManager& sim,
    economy::EconomySystem& econ,
    military::MilitarySystem& mil,
    const AIConfig& config,
    std::uint8_t player_nation_id) noexcept {
    reset();
    world_ = &world;
    sim_ = &sim;
    econ_ = &econ;
    mil_ = &mil;
    config_ = config;
    player_nation_id_ = player_nation_id;

    doctrine_.load_builtin_doctrine();
    diplomacy_.initialize(world, sim, config_);
    diplomacy_.attach_economy(&econ);
    diplomacy_.attach_world_mut(&world);
    intelligence_.initialize(world, sim, econ, mil, diplomacy_, config_);

    if (config_.enforce_diplomacy_in_military) {
        mil_->set_hostility_predicate(&DiplomaticSystem::hostility_predicate, &diplomacy_);
        mil_->set_transit_predicate(&DiplomaticSystem::transit_predicate, &diplomacy_);
        mil_->set_neutral_trespass_callback(&DiplomaticSystem::neutral_trespass_callback, &diplomacy_);
    }

    const std::size_t n_count = std::min(world.nations.size(), kMaxAINations);
    nations_.resize(n_count);
    for (std::size_t i = 0; i < n_count; ++i) {
        NationAI& na = nations_[i];
        na.nation_id = static_cast<std::uint8_t>(i);
        na.ai_controlled = (static_cast<std::uint8_t>(i) != player_nation_id);
        na.initial_provinces = static_cast<std::int32_t>(world.nations[i].provinces.size());
        na.goals.reset();
        na.decisions.reset();
        na.planner.reset();
        na.last_battle_count_seen = static_cast<std::int32_t>(mil_->battle_report_count());
        na.last_territory_count_seen = static_cast<std::int32_t>(mil_->territory_history_count());
        na.last_eval_time = sim.current_time();
    }

    assign_default_personalities();

    if (!sim_->scheduler().register_subsystem(this)) {
        return core::Error::make(core::ErrorCode::InvalidState, "No se pudo registrar AIManager");
    }

    schedule_initial_events(sim.current_time());
    initialized_ = true;
    diagnostics_.ai_checksum = compute_checksum();
    return core::Error::ok();
}

void AIManager::assign_default_personalities() noexcept {
    static constexpr std::array<PersonalityType, 7> kDefaults = {
        PersonalityType::Balanced,
        PersonalityType::Expansionist,
        PersonalityType::Militarist,
        PersonalityType::Opportunist,
        PersonalityType::Diplomatic,
        PersonalityType::Industrial,
        PersonalityType::Defensive
    };
    auto lower_copy = [](const std::string& s) {
        std::string out = s;
        for (char& ch : out) {
            if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        }
        return out;
    };
    for (std::size_t i = 0; i < nations_.size(); ++i) {
        PersonalityType prof = kDefaults[i % kDefaults.size()];
        if (world_ != nullptr && i < world_->nations.size()) {
            const std::string nm = lower_copy(world_->nations[i].name);
            if (nm.find("alem") != std::string::npos) {
                prof = PersonalityType::Militarist;
            } else if (nm.find("austro") != std::string::npos) {
                prof = PersonalityType::Expansionist;
            } else if (nm.find("otomano") != std::string::npos) {
                prof = PersonalityType::Opportunist;
            } else if (nm.find("ruso") != std::string::npos) {
                prof = PersonalityType::Expansionist;
            } else if (nm.find("franc") != std::string::npos) {
                prof = PersonalityType::Militarist;
            } else if (nm.find("reino unido") != std::string::npos) {
                prof = PersonalityType::Diplomatic;
            } else if (nm.find("italia") != std::string::npos) {
                prof = PersonalityType::Opportunist;
            } else if (nm.find("serbia") != std::string::npos ||
                       nm.find("bulgaria") != std::string::npos ||
                       nm.find("grecia") != std::string::npos ||
                       nm.find("ruman") != std::string::npos ||
                       nm.find("espa") != std::string::npos) {
                prof = PersonalityType::Expansionist;
            } else if (nm.find("suiza") != std::string::npos ||
                       nm.find("luxemburgo") != std::string::npos ||
                       nm.find("dinamarca") != std::string::npos) {
                prof = PersonalityType::Defensive;
            } else if (nm.find("lgica") != std::string::npos ||
                       nm.find("ses bajos") != std::string::npos) {
                prof = PersonalityType::Industrial;
            }
        }
        nations_[i].personality.set_profile(prof);
    }
}

void AIManager::assign_random_personalities() noexcept {
    if (nations_.empty()) return;

    // RNG determinista (SplitMix64) basado en la semilla del world: el resultado
    // es reproducible para la misma partida y distinto entre partidas nuevas.
    engine::world::DeterministicRng rng(world_ != nullptr ? world_->params.seed : 1001ULL);

    for (std::size_t i = 0; i < nations_.size(); ++i) {
        NationAI& nation_ai = nations_[i];
        const std::uint8_t nation_id = static_cast<std::uint8_t>(i);
        // El jugador humano siempre queda Balanced: su personalidad no pilota la
        // IA y su experiencia de juego no debe cambiar por el random.
        if (nation_id == player_nation_id_) {
            nation_ai.personality.set_profile(engine::ai::PersonalityType::Balanced);
            continue;
        }
        // Elegimos uniformemente entre los 7 tipos del pool. Sustituye por
        // completo los defaults del escenario y los overrides por nombre: cada
        // nación recibe un tipo aleatorio, sin mantener el predeterminado.
        nation_ai.personality.set_profile(static_cast<engine::ai::PersonalityType>(
            rng.next_bounded(static_cast<std::uint32_t>(engine::ai::kPersonalityCount))));
    }
}

void AIManager::schedule_initial_events(simulation::WorldTime now) {
    (void)now;
    // Escalonamiento por nación para repartir carga en CPU mononúcleo de 1.6 GHz.
    for (std::size_t i = 0; i < nations_.size(); ++i) {
        if (world_ != nullptr && !world_->provinces.empty() &&
            i < world_->nations.size() && world_->nations[i].provinces.empty()) {
            continue;
        }
        const std::int64_t offset = static_cast<std::int64_t>(i) * 1800LL; // 30 min entre naciones
        sim_->schedule_in(config_.tactical_interval_seconds + offset, kAITacticalEvalEvent,
                          kAISubsystemId, 5, static_cast<std::uint64_t>(i), 0, "IA táctica");
        sim_->schedule_in(config_.military_interval_seconds + offset, kAIMilitaryEvalEvent,
                          kAISubsystemId, 4, static_cast<std::uint64_t>(i), 0, "IA militar");
        sim_->schedule_in(config_.economic_interval_seconds + offset, kAIEconomicEvalEvent,
                          kAISubsystemId, 3, static_cast<std::uint64_t>(i), 0, "IA económica");
        sim_->schedule_in(config_.diplomatic_interval_seconds + offset + 900LL, kAIDiplomaticEvalEvent,
                          kAISubsystemId, 2, static_cast<std::uint64_t>(i), 0, "IA diplomática");
        sim_->schedule_in(config_.intel_interval_seconds + offset + 600LL, kAIIntelEvalEvent,
                          kAISubsystemId, 2, static_cast<std::uint64_t>(i), 0, "IA inteligencia");
        sim_->schedule_in(config_.strategic_interval_seconds + offset, kAIStrategicEvalEvent,
                          kAISubsystemId, 1, static_cast<std::uint64_t>(i), 0, "IA estratégica");
    }
}

AIContext AIManager::make_context(std::uint8_t nation_id, simulation::WorldTime now) noexcept {
    AIContext ctx;
    ctx.nation_id = nation_id;
    ctx.world = world_;
    ctx.sim = sim_;
    ctx.econ = econ_;
    ctx.mil = mil_;
    ctx.pm = pm_;
    ctx.market = market_;
    ctx.victory = victory_;
    ctx.diplo = &diplomacy_;
    ctx.intel = &intelligence_;
    ctx.doctrine = &doctrine_;
    ctx.config = &config_;
    ctx.now = now;
    return ctx;
}

void AIManager::on_simulation_event(
    const simulation::SimulationEvent& event,
    const simulation::SimulationTick& tick) {
    if (!initialized_ || world_ == nullptr || sim_ == nullptr) return;
    const std::uint64_t t0 = engine::platform::get_monotonic_time_ns();

    if (event.type == kAIEspionageCompleteEvent) {
        intelligence_.handle_espionage_event(event, tick.world_time);
        diagnostics_.espionage_ops_launched = intelligence_.ops_launched();
        diagnostics_.espionage_ops_succeeded = intelligence_.ops_succeeded();
        diagnostics_.espionage_ops_detected = intelligence_.ops_detected();
        return;
    }
    if (event.type == kAIAgentTickEvent) {
        intelligence_.handle_agent_event(event, tick.world_time);
        diagnostics_.agents_recruited = intelligence_.agents_recruited();
        diagnostics_.agents_captured = intelligence_.agents_captured();
        diagnostics_.agents_recovered = intelligence_.agents_recovered();
        diagnostics_.sabotages_applied = intelligence_.sabotages_applied();
        diagnostics_.diplo_intercepts = intelligence_.diplo_intercepts();
        diagnostics_.strategic_thefts = intelligence_.strategic_thefts();
        return;
    }
    if (event.type == kAISabotageTickEvent) {
        intelligence_.handle_sabotage_tick_event(event, tick.world_time);
        return;
    }

    const auto nid = static_cast<std::uint8_t>(event.payload_a);
    if (nid >= nations_.size()) return;
    if (!world_->provinces.empty() && nid < world_->nations.size() &&
        world_->nations[nid].provinces.empty()) {
        nations_[nid].ai_controlled = false;
        return;
    }

    if (event.type == kAITacticalEvalEvent) {
        intelligence_.refresh_nation_intel(nid, tick.world_time);
        if (nations_[nid].ai_controlled) {
            run_tactical_eval_now(nid);
        }
        sim_->schedule_in(config_.tactical_interval_seconds, kAITacticalEvalEvent,
                          kAISubsystemId, 5, static_cast<std::uint64_t>(nid), 0, "IA táctica");
    } else if (event.type == kAIMilitaryEvalEvent) {
        if (nations_[nid].ai_controlled) {
            run_military_eval_now(nid);
        }
        sim_->schedule_in(config_.military_interval_seconds, kAIMilitaryEvalEvent,
                          kAISubsystemId, 4, static_cast<std::uint64_t>(nid), 0, "IA militar");
    } else if (event.type == kAIEconomicEvalEvent) {
        if (nations_[nid].ai_controlled) {
            run_economic_eval_now(nid);
        }
        sim_->schedule_in(config_.economic_interval_seconds, kAIEconomicEvalEvent,
                          kAISubsystemId, 3, static_cast<std::uint64_t>(nid), 0, "IA económica");
    } else if (event.type == kAIDiplomaticEvalEvent) {
        if (nations_[nid].ai_controlled) {
            run_diplomatic_eval_now(nid);
        } else {
            diplomacy_.refresh_borders_and_proposals(*world_, tick.world_time);
        }
        sim_->schedule_in(config_.diplomatic_interval_seconds, kAIDiplomaticEvalEvent,
                          kAISubsystemId, 2, static_cast<std::uint64_t>(nid), 0, "IA diplomática");
    } else if (event.type == kAIIntelEvalEvent) {
        intelligence_.refresh_nation_intel(nid, tick.world_time);
        if (nations_[nid].ai_controlled) {
            run_intel_eval_now(nid);
        }
        sim_->schedule_in(config_.intel_interval_seconds, kAIIntelEvalEvent,
                          kAISubsystemId, 2, static_cast<std::uint64_t>(nid), 0, "IA inteligencia");
    } else if (event.type == kAIStrategicEvalEvent) {
        if (nations_[nid].ai_controlled) {
            run_strategic_eval_now(nid);
        }
        sim_->schedule_in(config_.strategic_interval_seconds, kAIStrategicEvalEvent,
                          kAISubsystemId, 1, static_cast<std::uint64_t>(nid), 0, "IA estratégica");
    }

    const std::uint64_t t1 = engine::platform::get_monotonic_time_ns();
    diagnostics_.eval_ticks_total += 1ULL;
    diagnostics_.last_eval_us = (t1 - t0) / 1000ULL;
    diagnostics_.diplomatic_events = diplomacy_.event_count();
    if ((diagnostics_.eval_ticks_total & 63ULL) == 0ULL) {
        diagnostics_.ai_checksum = compute_checksum();
    }
}

void AIManager::set_nation_ai_controlled(std::uint8_t nation_id, bool controlled) noexcept {
    if (nation_id < nations_.size()) {
        nations_[nation_id].ai_controlled = controlled;
    }
}

bool AIManager::is_nation_ai_controlled(std::uint8_t nation_id) const noexcept {
    if (nation_id >= nations_.size()) return false;
    return nations_[nation_id].ai_controlled;
}

void AIManager::set_nation_personality(std::uint8_t nation_id, PersonalityType type) noexcept {
    if (nation_id < nations_.size()) {
        nations_[nation_id].personality.set_profile(type);
    }
}

void AIManager::on_nation_eliminated(
    std::uint8_t eliminated_nation,
    std::uint8_t victor_nation,
    simulation::WorldTime now) noexcept {
    if (eliminated_nation < nations_.size()) {
        nations_[eliminated_nation].ai_controlled = false;
        nations_[eliminated_nation].goals.reset();
        nations_[eliminated_nation].planner.reset();
    }
    diplomacy_.on_nation_eliminated(eliminated_nation, victor_nation, now);
    intelligence_.on_nation_eliminated(eliminated_nation, now);
    diagnostics_.diplomatic_events = diplomacy_.event_count();
    diagnostics_.ai_checksum = compute_checksum();
}

void AIManager::run_strategic_eval_now(std::uint8_t nation_id) {
    if (!initialized_ || nation_id >= nations_.size()) return;
    if (world_ != nullptr && !world_->provinces.empty() &&
        nation_id < world_->nations.size() && world_->nations[nation_id].provinces.empty()) {
        return;
    }
    NationAI& na = nations_[nation_id];
    const simulation::WorldTime now = sim_->current_time();
    intelligence_.refresh_nation_intel(nation_id, now);
    const AIContext ctx = make_context(nation_id, now);
    const std::size_t before = na.decisions.count();
    na.strategic_ai.evaluate(ctx, na.personality, na.goals, na.threats, na.econ_ai, na.planner, na.decisions);
    na.last_econ_plan = na.econ_ai.last_plan();
    if (na.decisions.count() > before) ++na.decisions_made;
    na.last_eval_time = now;
    diagnostics_.decisions_recorded += (na.decisions.count() > before) ? 1ULL : 0ULL;
}

void AIManager::run_economic_eval_now(std::uint8_t nation_id) {
    if (!initialized_ || nation_id >= nations_.size()) return;
    if (world_ != nullptr && !world_->provinces.empty() &&
        nation_id < world_->nations.size() && world_->nations[nation_id].provinces.empty()) {
        return;
    }
    NationAI& na = nations_[nation_id];
    const simulation::WorldTime now = sim_->current_time();
    const AIContext ctx = make_context(nation_id, now);
    na.last_econ_plan = na.econ_ai.analyze(ctx, &na.slider_state);
    const ThreatReport tr = na.threats.evaluate(ctx);
    const std::size_t before = na.decisions.count();
    EconomicActionStats estats;
    na.econ_ai.execute_full(ctx, na.personality.weights(), na.last_econ_plan, tr,
                            na.slider_state, na.decisions, estats);
    na.units_recruited += estats.recruited;
    na.recruits_cancelled += estats.recruits_cancelled;
    na.units_disbanded += estats.units_disbanded;
    na.buildings_built += estats.buildings_built;
    na.buildings_upgraded += estats.buildings_upgraded;
    na.buildings_disabled += estats.buildings_disabled;
    na.buildings_reactivated += estats.buildings_reactivated;
    na.buildings_repaired += estats.buildings_repaired;
    na.constructions_cancelled += estats.constructions_cancelled;
    na.market_sales += estats.market_sales;
    na.market_purchases += estats.market_purchases;
    na.slider_adjustments += estats.slider_adjustments;
    na.fiscal_recoveries += estats.fiscal_recoveries;
    na.trade_offers_sent += estats.trade_offers_sent;
    na.planning_errors += estats.errors;

    diagnostics_.buildings_built += static_cast<std::uint64_t>(estats.buildings_built);
    diagnostics_.buildings_upgraded += static_cast<std::uint64_t>(estats.buildings_upgraded);
    diagnostics_.buildings_disabled += static_cast<std::uint64_t>(estats.buildings_disabled);
    diagnostics_.buildings_reactivated += static_cast<std::uint64_t>(estats.buildings_reactivated);
    diagnostics_.buildings_repaired += static_cast<std::uint64_t>(estats.buildings_repaired);
    diagnostics_.constructions_cancelled += static_cast<std::uint64_t>(estats.constructions_cancelled);
    diagnostics_.recruits_cancelled += static_cast<std::uint64_t>(estats.recruits_cancelled);
    diagnostics_.units_disbanded += static_cast<std::uint64_t>(estats.units_disbanded);
    diagnostics_.market_sales += static_cast<std::uint64_t>(estats.market_sales);
    diagnostics_.market_purchases += static_cast<std::uint64_t>(estats.market_purchases);
    diagnostics_.slider_adjustments += static_cast<std::uint64_t>(estats.slider_adjustments);
    diagnostics_.fiscal_recoveries += static_cast<std::uint64_t>(estats.fiscal_recoveries);
    diagnostics_.trade_offers_sent += static_cast<std::uint64_t>(estats.trade_offers_sent);

    if (na.decisions.count() > before) {
        ++na.decisions_made;
        ++diagnostics_.decisions_recorded;
    }
    na.last_eval_time = now;
}

void AIManager::run_military_eval_now(std::uint8_t nation_id) {
    if (!initialized_ || nation_id >= nations_.size()) return;
    if (world_ != nullptr && !world_->provinces.empty() &&
        nation_id < world_->nations.size() && world_->nations[nation_id].provinces.empty()) {
        return;
    }
    NationAI& na = nations_[nation_id];
    const simulation::WorldTime now = sim_->current_time();
    intelligence_.refresh_nation_intel(nation_id, now);
    const AIContext ctx = make_context(nation_id, now);
    na.last_econ_plan = na.econ_ai.analyze(ctx);
    const ThreatReport tr = na.threats.evaluate(ctx);
    std::int32_t amph = 0;
    const std::size_t before = na.decisions.count();
    const std::int32_t c_before = na.planner.campaigns_created();
    const std::int32_t x_before = na.planner.campaigns_cancelled();
    na.military_ai.execute(ctx, na.personality.weights(), na.last_econ_plan, tr,
                           na.planner, na.logistics_ai, na.decisions, amph, na.planning_errors);
    diagnostics_.amphibious_ops_planned += static_cast<std::uint64_t>(amph);
    diagnostics_.campaigns_created += static_cast<std::uint64_t>(std::max(0, na.planner.campaigns_created() - c_before));
    diagnostics_.campaigns_cancelled += static_cast<std::uint64_t>(std::max(0, na.planner.campaigns_cancelled() - x_before));
    if (na.decisions.count() > before) {
        ++na.decisions_made;
        ++diagnostics_.decisions_recorded;
    }
    na.last_eval_time = now;
}

void AIManager::run_tactical_eval_now(std::uint8_t nation_id) {
    if (!initialized_ || nation_id >= nations_.size()) return;
    if (world_ != nullptr && !world_->provinces.empty() &&
        nation_id < world_->nations.size() && world_->nations[nation_id].provinces.empty()) {
        return;
    }
    NationAI& na = nations_[nation_id];
    const simulation::WorldTime now = sim_->current_time();
    intelligence_.refresh_nation_intel(nation_id, now);
    const AIContext ctx = make_context(nation_id, now);
    const ThreatReport tr = na.threats.evaluate(ctx);
    const std::size_t before = na.decisions.count();
    const std::uint64_t p_before = na.tactical_ai.posture_changes();
    const std::uint64_t am_before = na.tactical_ai.attack_moves_ordered();
    na.tactical_ai.execute(ctx, tr, na.decisions, na.retreats_ordered, na.planning_errors);
    diagnostics_.posture_changes += na.tactical_ai.posture_changes() - p_before;
    diagnostics_.attack_moves_ordered += na.tactical_ai.attack_moves_ordered() - am_before;
    if (na.decisions.count() > before) {
        ++na.decisions_made;
        ++diagnostics_.decisions_recorded;
    }
    na.last_eval_time = now;
}

void AIManager::run_diplomatic_eval_now(std::uint8_t nation_id) {
    if (!initialized_ || nation_id >= nations_.size()) return;
    if (world_ != nullptr && !world_->provinces.empty() &&
        nation_id < world_->nations.size() && world_->nations[nation_id].provinces.empty()) {
        return;
    }
    NationAI& na = nations_[nation_id];
    const simulation::WorldTime now = sim_->current_time();
    diplomacy_.refresh_borders_and_proposals(*world_, now);
    const AIContext ctx = make_context(nation_id, now);
    na.last_econ_plan = na.econ_ai.analyze(ctx);
    const ThreatReport tr = na.threats.evaluate(ctx);
    const std::size_t before = na.decisions.count();
    std::int32_t actions_this_eval = 0;
    na.diplomatic_ai.execute(ctx, na.personality.weights(), na.last_econ_plan, tr,
                             na.decisions, actions_this_eval);
    na.diplomatic_actions += actions_this_eval;
    if (na.decisions.count() > before) {
        ++na.decisions_made;
        ++diagnostics_.decisions_recorded;
    }
    diagnostics_.diplomatic_events = diplomacy_.event_count();
    na.last_eval_time = now;
}

void AIManager::run_intel_eval_now(std::uint8_t nation_id) {
    if (!initialized_ || nation_id >= nations_.size()) return;
    if (world_ != nullptr && !world_->provinces.empty() &&
        nation_id < world_->nations.size() && world_->nations[nation_id].provinces.empty()) {
        return;
    }
    NationAI& na = nations_[nation_id];
    const simulation::WorldTime now = sim_->current_time();
    intelligence_.refresh_nation_intel(nation_id, now);
    const AIContext ctx = make_context(nation_id, now);
    na.last_econ_plan = na.econ_ai.analyze(ctx);
    const ThreatReport tr = na.threats.evaluate(ctx);
    const std::size_t before = na.decisions.count();
    na.intel_ai.execute(ctx, na.personality.weights(), na.last_econ_plan, tr,
                        na.decisions, na.espionage_ops_run);
    if (na.decisions.count() > before) {
        ++na.decisions_made;
        ++diagnostics_.decisions_recorded;
    }
    diagnostics_.espionage_ops_launched = intelligence_.ops_launched();
    na.last_eval_time = now;
}

const NationAI* AIManager::nation_ai(std::uint8_t nation_id) const noexcept {
    if (nation_id >= nations_.size()) return nullptr;
    return &nations_[nation_id];
}

NationAI* AIManager::nation_ai_mut(std::uint8_t nation_id) noexcept {
    if (nation_id >= nations_.size()) return nullptr;
    return &nations_[nation_id];
}

NationEvaluation AIManager::evaluate_nation_metrics(std::uint8_t nation_id) const noexcept {
    NationEvaluation ev;
    if (world_ == nullptr || econ_ == nullptr || mil_ == nullptr || nation_id >= nations_.size()) {
        return ev;
    }
    const NationAI& na = nations_[nation_id];
    ev.nation_id = nation_id;
    for (const world::Province& p : world_->provinces) {
        if (p.nation_id == nation_id) ++ev.province_count;
    }
    ev.alive = (ev.province_count > 0);
    for (const military::Army& a : mil_->armies()) {
        if (a.is_alive() && a.owner_nation == nation_id) {
            ev.total_units += a.total_quantity();
            ev.total_strength += mil_->evaluate_army_strength(a.id, false, a.location_province).effective_defense;
        }
    }
    if (const auto* ne = econ_->nation_economy(nation_id)) {
        ev.money_stock = ne->resources[static_cast<std::size_t>(economy::ResourceId::Money)].stock;
        ev.food_stock = ne->resources[static_cast<std::size_t>(economy::ResourceId::Food)].stock;
        ev.econ_balance = ne->balance;
        for (const auto& r : ne->resources) {
            ev.shortage_cycles += static_cast<std::int32_t>(r.shortage_count);
        }
    }
    ev.decisions_made = na.decisions_made;
    ev.units_recruited = na.units_recruited;
    ev.campaigns_launched = na.planner.campaigns_created();
    ev.campaigns_cancelled = na.planner.campaigns_cancelled();
    ev.diplomatic_actions = na.diplomatic_actions;
    ev.espionage_ops_run = na.espionage_ops_run;
    ev.retreats_ordered = na.retreats_ordered;
    ev.planning_errors = na.planning_errors;
    ev.territories_gained = std::max(0, ev.province_count - na.initial_provinces);
    ev.territories_lost = std::max(0, na.initial_provinces - ev.province_count);
    ev.global_popularity = diplomacy_.global_popularity(nation_id);
    ev.fiscal_state = na.last_econ_plan.fiscal_state;
    ev.buildings_built = na.buildings_built;
    ev.buildings_upgraded = na.buildings_upgraded;
    ev.buildings_disabled = na.buildings_disabled;
    ev.buildings_reactivated = na.buildings_reactivated;
    ev.buildings_repaired = na.buildings_repaired;
    ev.constructions_cancelled = na.constructions_cancelled;
    ev.recruits_cancelled = na.recruits_cancelled;
    ev.units_disbanded = na.units_disbanded;
    ev.market_sales = na.market_sales;
    ev.market_purchases = na.market_purchases;
    ev.slider_adjustments = na.slider_adjustments;
    ev.fiscal_recoveries = na.fiscal_recoveries;
    ev.trade_offers_sent = na.trade_offers_sent;
    ev.composite_score = ev.province_count * 40 + ev.total_strength +
                         static_cast<std::int32_t>(ev.money_stock / 20) +
                         ev.global_popularity + ev.buildings_built * 25 +
                         ev.fiscal_recoveries * 20 - ev.shortage_cycles * 15 -
                         ev.planning_errors * 10;
    return ev;
}

std::uint64_t AIManager::compute_checksum() const noexcept {
    std::uint64_t h = 14695981039346656037ULL;
    auto mix = [&](std::uint64_t v) {
        h ^= v;
        h *= 1099511628211ULL;
    };
    mix(doctrine_.compute_checksum());
    mix(diplomacy_.compute_checksum());
    mix(intelligence_.compute_checksum());
    mix(nations_.size());
    for (const NationAI& na : nations_) {
        mix(static_cast<std::uint64_t>(na.personality.profile()));
        mix(static_cast<std::uint64_t>(na.decisions_made));
        mix(static_cast<std::uint64_t>(na.units_recruited));
        mix(static_cast<std::uint64_t>(na.planner.campaigns_created()));
        mix(static_cast<std::uint64_t>(na.diplomatic_actions));
        mix(static_cast<std::uint64_t>(na.slider_state.last_fiscal_state));
        mix(static_cast<std::uint64_t>(na.buildings_built));
        mix(static_cast<std::uint64_t>(na.slider_adjustments));
        mix(static_cast<std::uint64_t>(na.units_disbanded));
        mix(static_cast<std::uint64_t>(na.trade_offers_sent));
        mix(static_cast<std::uint64_t>(na.slider_state.last_ic_adjust_time));
        mix(static_cast<std::uint64_t>(na.slider_state.last_trade_review_time));
    }
    return h;
}

namespace {

void write_econ_plan(persistence::BinaryWriter& w, const EconomicPlan& ep) {
    w.write_bool(ep.in_crisis);
    w.write_bool(ep.deficit_food);
    w.write_bool(ep.deficit_money);
    w.write_bool(ep.deficit_iron);
    w.write_bool(ep.deficit_oil);
    w.write_bool(ep.deficit_coal);
    w.write_bool(ep.deficit_wood);
    w.write_bool(ep.allow_recruitment);
    w.write_i32(ep.reserve_ratio_pct);
    w.write_i32(ep.upkeep_to_income_pct);
    w.write_u8(static_cast<std::uint8_t>(ep.scarce_resource));
    w.write_u16(ep.key_economic_province);
    w.write_fixed_cstr(ep.summary, sizeof(ep.summary));
}

bool read_econ_plan(persistence::BinaryReader& r, EconomicPlan& ep) noexcept {
    std::uint8_t res = 0;
    if (!r.read_bool(ep.in_crisis) || !r.read_bool(ep.deficit_food) ||
        !r.read_bool(ep.deficit_money) || !r.read_bool(ep.deficit_iron) ||
        !r.read_bool(ep.deficit_oil) || !r.read_bool(ep.deficit_coal) ||
        !r.read_bool(ep.deficit_wood) || !r.read_bool(ep.allow_recruitment) ||
        !r.read_i32(ep.reserve_ratio_pct) || !r.read_i32(ep.upkeep_to_income_pct) ||
        !r.read_u8(res) || !r.read_u16(ep.key_economic_province) ||
        !r.read_fixed_cstr(ep.summary, sizeof(ep.summary))) {
        return false;
    }
    ep.scarce_resource = (res < economy::kResourceCount)
        ? static_cast<economy::ResourceId>(res) : economy::ResourceId::Food;
    return true;
}

} // namespace

bool AIManager::export_binary(std::vector<std::uint8_t>& out) const noexcept {
    try {
        out.clear();
        persistence::BinaryWriter w(out);
        w.write_u32(3U); // schema AI01 v3 (CI + histéresis comercial + v2)

        w.write_u32(static_cast<std::uint32_t>(nations_.size()));
        for (const NationAI& na : nations_) {
            w.write_u8(na.nation_id);
            w.write_bool(na.ai_controlled);
            w.write_i32(na.initial_provinces);

            w.write_u8(static_cast<std::uint8_t>(na.personality.profile()));
            const PersonalityWeights& pw = na.personality.weights();
            w.write_i32(pw.expansion);
            w.write_i32(pw.defense);
            w.write_i32(pw.economy);
            w.write_i32(pw.military);
            w.write_i32(pw.diplomacy);
            w.write_i32(pw.opportunism);
            w.write_i32(pw.espionage);
            w.write_i32(pw.risk_tolerance);

            const ThreatReport& tr = na.threats.last_report();
            w.write_i32(tr.total_threat_score);
            w.write_i32(tr.active_war_fronts);
            w.write_i32(tr.known_enemy_total_strength);
            w.write_i32(tr.own_total_strength);
            w.write_i32(tr.power_ratio_pct);
            w.write_bool(tr.two_front_risk);
            w.write_bool(tr.capital_in_danger);
            w.write_bool(tr.coastal_landing_threat);
            w.write_u8(tr.primary_rival);
            w.write_u16(tr.most_threatened_province);
            w.write_u32(static_cast<std::uint32_t>(tr.borders.size()));
            for (const BorderThreat& bt : tr.borders) {
                w.write_u16(bt.own_province);
                w.write_u16(bt.enemy_province);
                w.write_u8(bt.enemy_nation);
                w.write_i32(bt.known_enemy_strength);
                w.write_i32(bt.own_garrison_strength);
                w.write_i32(bt.threat_score);
                w.write_bool(bt.is_coastal);
                w.write_bool(bt.is_capital_adjacent);
                w.write_bool(bt.enemy_observed);
            }

            w.write_u32(na.goals.next_goal_id());
            w.write_u32(static_cast<std::uint32_t>(na.goals.goals().size()));
            for (const StrategicGoal& g : na.goals.goals()) {
                w.write_u32(g.goal_id);
                w.write_u8(static_cast<std::uint8_t>(g.type));
                w.write_u8(static_cast<std::uint8_t>(g.status));
                w.write_i32(g.priority_score);
                w.write_u8(g.target_nation);
                w.write_u16(g.target_province);
                w.write_u8(static_cast<std::uint8_t>(g.target_resource));
                w.write_i64(g.created_time);
                w.write_i64(g.last_eval_time);
                w.write_fixed_cstr(g.reason, sizeof(g.reason));
            }

            w.write_u32(static_cast<std::uint32_t>(na.decisions.raw_head()));
            w.write_u32(static_cast<std::uint32_t>(na.decisions.count()));
            const auto& dlog = na.decisions.raw_log();
            for (std::size_t i = 0; i < kDecisionLogCapacity; ++i) {
                const AIDecisionRecord& rec = dlog[i];
                w.write_i64(rec.world_time);
                w.write_u8(rec.nation_id);
                w.write_i32(rec.winning_score);
                w.write_i32(rec.alternatives_evaluated);
                w.write_fixed_cstr(rec.category, sizeof(rec.category));
                w.write_fixed_cstr(rec.doctrine_ref, sizeof(rec.doctrine_ref));
                w.write_fixed_cstr(rec.action_summary, sizeof(rec.action_summary));
                w.write_fixed_cstr(rec.error_note, sizeof(rec.error_note));
                w.write_fixed_cstr(rec.detected, sizeof(rec.detected));
                w.write_fixed_cstr(rec.objective, sizeof(rec.objective));
                w.write_fixed_cstr(rec.rejected_reason, sizeof(rec.rejected_reason));
            }

            w.write_u32(na.planner.next_campaign_id());
            w.write_i32(na.planner.campaigns_created());
            w.write_i32(na.planner.campaigns_cancelled());
            w.write_u32(static_cast<std::uint32_t>(na.planner.campaigns().size()));
            for (const Campaign& c : na.planner.campaigns()) {
                w.write_u32(c.campaign_id);
                w.write_u8(static_cast<std::uint8_t>(c.kind));
                w.write_u8(static_cast<std::uint8_t>(c.status));
                w.write_u8(c.target_nation);
                w.write_u16(c.target_province);
                w.write_u16(c.staging_province);
                w.write_u32(static_cast<std::uint32_t>(c.assigned_armies.size()));
                for (const std::uint32_t aid : c.assigned_armies) w.write_u32(aid);
                w.write_u32(c.transport_fleet_id);
                w.write_i32(c.required_strength);
                w.write_i32(c.available_strength);
                w.write_i32(c.reserve_strength);
                w.write_i32(c.estimated_risk_pct);
                w.write_i32(c.logistics_cost_est);
                w.write_bool(c.is_amphibious);
                w.write_bool(c.embarked);
                w.write_u32(static_cast<std::uint32_t>(c.approach_route.size()));
                for (const std::uint16_t pid : c.approach_route) w.write_u16(pid);
                w.write_u32(static_cast<std::uint32_t>(c.naval_route.size()));
                for (const std::uint32_t nid : c.naval_route) w.write_u32(nid);
                w.write_i64(c.started_time);
                w.write_i64(c.last_update_time);
                w.write_fixed_cstr(c.start_condition, sizeof(c.start_condition));
                w.write_fixed_cstr(c.cancel_condition, sizeof(c.cancel_condition));
                w.write_fixed_cstr(c.risk_summary, sizeof(c.risk_summary));
            }

            write_econ_plan(w, na.econ_ai.last_plan());
            write_econ_plan(w, na.last_econ_plan);
            w.write_i32(na.decisions_made);
            w.write_i32(na.units_recruited);
            w.write_i32(na.diplomatic_actions);
            w.write_i32(na.espionage_ops_run);
            w.write_i32(na.retreats_ordered);
            w.write_i32(na.planning_errors);
            w.write_i32(na.last_battle_count_seen);
            w.write_i32(na.last_territory_count_seen);
            w.write_i64(na.last_eval_time);
            w.write_u8(static_cast<std::uint8_t>(na.slider_state.last_fiscal_state));
            w.write_i64(na.slider_state.last_food_adjust_time);
            w.write_i64(na.slider_state.last_energy_adjust_time);
            w.write_i64(na.slider_state.last_tax_adjust_time);
            w.write_i64(na.slider_state.last_ration_adjust_time);
            w.write_i64(na.slider_state.last_disband_time);
            w.write_i32(na.slider_state.fiscal_state_streak);
            w.write_i32(na.slider_state.consecutive_negative_evals);
            w.write_i32(na.slider_state.consecutive_positive_evals);
            w.write_i32(na.buildings_built);
            w.write_i32(na.buildings_upgraded);
            w.write_i32(na.buildings_disabled);
            w.write_i32(na.buildings_reactivated);
            w.write_i32(na.buildings_repaired);
            w.write_i32(na.constructions_cancelled);
            w.write_i32(na.recruits_cancelled);
            w.write_i32(na.units_disbanded);
            w.write_i32(na.market_sales);
            w.write_i32(na.market_purchases);
            w.write_i32(na.slider_adjustments);
            w.write_i32(na.fiscal_recoveries);
            w.write_i32(na.trade_offers_sent);
            w.write_i64(na.slider_state.last_ic_adjust_time);
            w.write_i64(na.slider_state.last_trade_review_time);
        }

        w.write_u64(diagnostics_.eval_ticks_total);
        w.write_u64(diagnostics_.decisions_recorded);
        w.write_u64(diagnostics_.campaigns_created);
        w.write_u64(diagnostics_.campaigns_cancelled);
        w.write_u64(diagnostics_.diplomatic_events);
        w.write_u64(diagnostics_.espionage_ops_launched);
        w.write_u64(diagnostics_.espionage_ops_succeeded);
        w.write_u64(diagnostics_.espionage_ops_detected);
        w.write_u64(diagnostics_.amphibious_ops_planned);
        w.write_u64(diagnostics_.last_eval_us);
        w.write_u64(diagnostics_.ai_checksum);
        return true;
    } catch (...) {
        return false;
    }
}

bool AIManager::import_binary(const std::uint8_t* data, std::size_t size) noexcept {
    if (data == nullptr || size == 0U) return false;
    try {
        persistence::BinaryReader r(data, size);
        std::uint32_t schema = 0;
        if (!r.read_u32(schema) || (schema != 1U && schema != 2U && schema != 3U)) return false;

        std::uint32_t ncount = 0;
        if (!r.read_u32(ncount) || ncount > kMaxAINations) return false;
        std::vector<NationAI> nations(ncount);
        for (std::uint32_t ni = 0; ni < ncount; ++ni) {
            NationAI& na = nations[ni];
            std::uint8_t ptype = 0;
            PersonalityWeights pw = {};
            if (!r.read_u8(na.nation_id) || !r.read_bool(na.ai_controlled) ||
                !r.read_i32(na.initial_provinces) || !r.read_u8(ptype) ||
                !r.read_i32(pw.expansion) || !r.read_i32(pw.defense) ||
                !r.read_i32(pw.economy) || !r.read_i32(pw.military) ||
                !r.read_i32(pw.diplomacy) || !r.read_i32(pw.opportunism) ||
                !r.read_i32(pw.espionage) || !r.read_i32(pw.risk_tolerance)) {
                return false;
            }
            const auto prof = (ptype < kPersonalityCount)
                ? static_cast<PersonalityType>(ptype) : PersonalityType::Balanced;
            na.personality.restore_state(prof, pw);

            ThreatReport tr = {};
            std::uint32_t bcount = 0;
            if (!r.read_i32(tr.total_threat_score) || !r.read_i32(tr.active_war_fronts) ||
                !r.read_i32(tr.known_enemy_total_strength) || !r.read_i32(tr.own_total_strength) ||
                !r.read_i32(tr.power_ratio_pct) || !r.read_bool(tr.two_front_risk) ||
                !r.read_bool(tr.capital_in_danger) || !r.read_bool(tr.coastal_landing_threat) ||
                !r.read_u8(tr.primary_rival) || !r.read_u16(tr.most_threatened_province) ||
                !r.read_u32(bcount) || bcount > 2048U) {
                return false;
            }
            tr.borders.resize(bcount);
            for (std::uint32_t bi = 0; bi < bcount; ++bi) {
                BorderThreat& bt = tr.borders[bi];
                if (!r.read_u16(bt.own_province) || !r.read_u16(bt.enemy_province) ||
                    !r.read_u8(bt.enemy_nation) || !r.read_i32(bt.known_enemy_strength) ||
                    !r.read_i32(bt.own_garrison_strength) || !r.read_i32(bt.threat_score) ||
                    !r.read_bool(bt.is_coastal) || !r.read_bool(bt.is_capital_adjacent) ||
                    !r.read_bool(bt.enemy_observed)) {
                    return false;
                }
            }
            na.threats.set_last_report(tr);

            std::uint32_t ngid = 1U, gcount = 0;
            if (!r.read_u32(ngid) || !r.read_u32(gcount) || gcount > 256U) return false;
            std::vector<StrategicGoal> goals(gcount);
            for (std::uint32_t gi = 0; gi < gcount; ++gi) {
                StrategicGoal& g = goals[gi];
                std::uint8_t gt = 0, gs = 0, gr = 0;
                if (!r.read_u32(g.goal_id) || !r.read_u8(gt) || !r.read_u8(gs) ||
                    !r.read_i32(g.priority_score) || !r.read_u8(g.target_nation) ||
                    !r.read_u16(g.target_province) || !r.read_u8(gr) ||
                    !r.read_i64(g.created_time) || !r.read_i64(g.last_eval_time) ||
                    !r.read_fixed_cstr(g.reason, sizeof(g.reason))) {
                    return false;
                }
                g.type = (gt < kGoalTypeCount) ? static_cast<GoalType>(gt) : GoalType::DefendStrategicProvince;
                g.status = (gs <= static_cast<std::uint8_t>(GoalStatus::Abandoned))
                    ? static_cast<GoalStatus>(gs) : GoalStatus::Active;
                g.target_resource = (gr < economy::kResourceCount)
                    ? static_cast<economy::ResourceId>(gr) : economy::ResourceId::Food;
            }
            na.goals.restore_state(std::move(goals), ngid);

            std::uint32_t dh = 0, dc = 0;
            if (!r.read_u32(dh) || !r.read_u32(dc) ||
                dh >= kDecisionLogCapacity || dc > kDecisionLogCapacity) {
                return false;
            }
            std::array<AIDecisionRecord, kDecisionLogCapacity> dlog = {};
            for (std::size_t di = 0; di < kDecisionLogCapacity; ++di) {
                AIDecisionRecord& rec = dlog[di];
                if (!r.read_i64(rec.world_time) || !r.read_u8(rec.nation_id) ||
                    !r.read_i32(rec.winning_score) || !r.read_i32(rec.alternatives_evaluated) ||
                    !r.read_fixed_cstr(rec.category, sizeof(rec.category)) ||
                    !r.read_fixed_cstr(rec.doctrine_ref, sizeof(rec.doctrine_ref)) ||
                    !r.read_fixed_cstr(rec.action_summary, sizeof(rec.action_summary)) ||
                    !r.read_fixed_cstr(rec.error_note, sizeof(rec.error_note))) {
                    return false;
                }
                if (schema >= 2U) {
                    if (!r.read_fixed_cstr(rec.detected, sizeof(rec.detected)) ||
                        !r.read_fixed_cstr(rec.objective, sizeof(rec.objective)) ||
                        !r.read_fixed_cstr(rec.rejected_reason, sizeof(rec.rejected_reason))) {
                        return false;
                    }
                }
            }
            na.decisions.restore_raw(dlog, dh, dc);

            std::uint32_t ncid = 1U, ccount = 0;
            std::int32_t c_cr = 0, c_ca = 0;
            if (!r.read_u32(ncid) || !r.read_i32(c_cr) || !r.read_i32(c_ca) ||
                !r.read_u32(ccount) || ccount > 256U) {
                return false;
            }
            std::vector<Campaign> camps(ccount);
            for (std::uint32_t ci = 0; ci < ccount; ++ci) {
                Campaign& c = camps[ci];
                std::uint8_t ck = 0, cs = 0;
                std::uint32_t aalen = 0, arlen = 0, nrlen = 0;
                if (!r.read_u32(c.campaign_id) || !r.read_u8(ck) || !r.read_u8(cs) ||
                    !r.read_u8(c.target_nation) || !r.read_u16(c.target_province) ||
                    !r.read_u16(c.staging_province) || !r.read_u32(aalen) || aalen > 1024U) {
                    return false;
                }
                c.kind = (ck <= static_cast<std::uint8_t>(CampaignKind::AmphibiousInvasion))
                    ? static_cast<CampaignKind>(ck) : CampaignKind::BorderDefense;
                c.status = (cs <= static_cast<std::uint8_t>(CampaignStatus::Cancelled))
                    ? static_cast<CampaignStatus>(cs) : CampaignStatus::Planning;
                c.assigned_armies.resize(aalen);
                for (std::uint32_t k = 0; k < aalen; ++k) { if (!r.read_u32(c.assigned_armies[k])) return false; }
                if (!r.read_u32(c.transport_fleet_id) || !r.read_i32(c.required_strength) ||
                    !r.read_i32(c.available_strength) || !r.read_i32(c.reserve_strength) ||
                    !r.read_i32(c.estimated_risk_pct) || !r.read_i32(c.logistics_cost_est) ||
                    !r.read_bool(c.is_amphibious) || !r.read_bool(c.embarked) ||
                    !r.read_u32(arlen) || arlen > 4096U) {
                    return false;
                }
                c.approach_route.resize(arlen);
                for (std::uint32_t k = 0; k < arlen; ++k) { if (!r.read_u16(c.approach_route[k])) return false; }
                if (!r.read_u32(nrlen) || nrlen > 8192U) return false;
                c.naval_route.resize(nrlen);
                for (std::uint32_t k = 0; k < nrlen; ++k) { if (!r.read_u32(c.naval_route[k])) return false; }
                if (!r.read_i64(c.started_time) || !r.read_i64(c.last_update_time) ||
                    !r.read_fixed_cstr(c.start_condition, sizeof(c.start_condition)) ||
                    !r.read_fixed_cstr(c.cancel_condition, sizeof(c.cancel_condition)) ||
                    !r.read_fixed_cstr(c.risk_summary, sizeof(c.risk_summary))) {
                    return false;
                }
            }
            na.planner.restore_state(std::move(camps), ncid, c_cr, c_ca);

            EconomicPlan ep1 = {}, ep2 = {};
            if (!read_econ_plan(r, ep1) || !read_econ_plan(r, ep2) ||
                !r.read_i32(na.decisions_made) || !r.read_i32(na.units_recruited) ||
                !r.read_i32(na.diplomatic_actions) || !r.read_i32(na.espionage_ops_run) ||
                !r.read_i32(na.retreats_ordered) || !r.read_i32(na.planning_errors) ||
                !r.read_i32(na.last_battle_count_seen) || !r.read_i32(na.last_territory_count_seen) ||
                !r.read_i64(na.last_eval_time)) {
                return false;
            }
            if (schema >= 2U) {
                std::uint8_t fst = 0;
                if (!r.read_u8(fst) ||
                    !r.read_i64(na.slider_state.last_food_adjust_time) ||
                    !r.read_i64(na.slider_state.last_energy_adjust_time) ||
                    !r.read_i64(na.slider_state.last_tax_adjust_time) ||
                    !r.read_i64(na.slider_state.last_ration_adjust_time) ||
                    !r.read_i64(na.slider_state.last_disband_time) ||
                    !r.read_i32(na.slider_state.fiscal_state_streak) ||
                    !r.read_i32(na.slider_state.consecutive_negative_evals) ||
                    !r.read_i32(na.slider_state.consecutive_positive_evals) ||
                    !r.read_i32(na.buildings_built) ||
                    !r.read_i32(na.buildings_upgraded) ||
                    !r.read_i32(na.buildings_disabled) ||
                    !r.read_i32(na.buildings_reactivated) ||
                    !r.read_i32(na.buildings_repaired) ||
                    !r.read_i32(na.constructions_cancelled) ||
                    !r.read_i32(na.recruits_cancelled) ||
                    !r.read_i32(na.units_disbanded) ||
                    !r.read_i32(na.market_sales) ||
                    !r.read_i32(na.market_purchases) ||
                    !r.read_i32(na.slider_adjustments) ||
                    !r.read_i32(na.fiscal_recoveries) ||
                    !r.read_i32(na.trade_offers_sent)) {
                    return false;
                }
                na.slider_state.last_fiscal_state = (fst <= static_cast<std::uint8_t>(FiscalState::Recovering))
                    ? static_cast<FiscalState>(fst) : FiscalState::Healthy;
                if (schema >= 3U) {
                    if (!r.read_i64(na.slider_state.last_ic_adjust_time) ||
                        !r.read_i64(na.slider_state.last_trade_review_time)) {
                        return false;
                    }
                }
            }
            na.econ_ai.set_last_plan(ep1);
            na.last_econ_plan = ep2;
        }

        AIDiagnostics diag = {};
        if (!r.read_u64(diag.eval_ticks_total) || !r.read_u64(diag.decisions_recorded) ||
            !r.read_u64(diag.campaigns_created) || !r.read_u64(diag.campaigns_cancelled) ||
            !r.read_u64(diag.diplomatic_events) || !r.read_u64(diag.espionage_ops_launched) ||
            !r.read_u64(diag.espionage_ops_succeeded) || !r.read_u64(diag.espionage_ops_detected) ||
            !r.read_u64(diag.amphibious_ops_planned) || !r.read_u64(diag.last_eval_us) ||
            !r.read_u64(diag.ai_checksum)) {
            return false;
        }

        nations_ = std::move(nations);
        diagnostics_ = diag;
        diagnostics_.ai_checksum = compute_checksum();
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace engine::ai
