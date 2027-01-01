// Simulación de conquista total: verifica si la IA puede conquistar el mundo
// entero y si se estanca (punto muerto / muerte lógica) en algún momento.
//
// Objetivo (Task 17): correr una partida con IA total durante muchos días
// (360) y detectar:
//   - Si una nación llega a conquistar TODO el mapa (1 nación viva).
//   - Si el líder se estanca: territorio sin crecimiento durante 60+ días
//     mientras hay más naciones vivas (punto muerto de la lógica).
//   - Si alguna vez se conquistan las Islas Británicas (Reino Unido):
//     cambios de propietario en sus provincias o su eliminación.
//
// Uso: ejecutar desde la raíz del repo (lee data/europa_1908.ifgeo).
// Salida "VERDICT PASS/FAIL" con informe de estancamiento e Islas Británicas.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "engine/ai/ai_manager.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/geo/geo_binary.hpp"
#include "engine/geo/geo_economy_bridge.hpp"
#include "engine/geo/geo_projector.hpp"
#include "engine/military/military_system.hpp"
#include "engine/politics/historical_politics_system.hpp"
#include "engine/province/province_manager.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/victory/coalition_victory_system.hpp"
#include "engine/victory/victory_types.hpp"
#include "engine/world/world_generator.hpp"

namespace {

using namespace engine;

constexpr int kTotalDays = 540;      // 540 días (18 meses) de partida.
constexpr int kSampleEveryDays = 5;   // Muestra cada 5 días.
constexpr int kStagnationDays = 60;   // Sin crecimiento del líder => estancamiento.
constexpr std::uint64_t kRngSeed = 19081914ULL;

struct ConquestSim {
    geo::RealCountryPack pack;
    world::WorldMap world;
    geo::RealMapContext rctx;
    simulation::SimulationManager sim;
    economy::EconomySystem econ;
    military::MilitarySystem mil;
    ai::AIManager ai;
    province::ProvinceManager pm;
    politics::HistoricalPoliticsSystem politics;
    victory::CoalitionVictorySystem victory;

    bool init() {
        std::vector<std::uint8_t> raw;
        {
            const char* kPaths[] = {
                "data/europa_1908.ifgeo",
                "../data/europa_1908.ifgeo",
                "/data/europa_1908.ifgeo"
            };
            for (const char* p : kPaths) {
                std::FILE* f = std::fopen(p, "rb");
                if (!f) continue;
                std::fseek(f, 0, SEEK_END);
                const long sz = std::ftell(f);
                if (sz > 0) {
                    std::rewind(f);
                    raw.resize(static_cast<std::size_t>(sz));
                    const std::size_t rd = std::fread(raw.data(), 1U, raw.size(), f);
                    if (rd != raw.size()) raw.clear();
                }
                std::fclose(f);
                if (!raw.empty()) break;
            }
        }
        if (raw.empty() || !geo::load_geopack_from_memory(raw.data(), raw.size(), pack).is_ok() ||
            pack.periods.empty()) {
            return false;
        }
        const geo::RealScenarioPeriod* p1908 = &pack.periods[0];
        if (!geo::build_real_world_map(*p1908, geo::AdminDetailLevel::Admin1, false,
                                      960, 490, world, rctx).is_ok()) {
            return false;
        }

        simulation::SimulationConfig sc = {};
        sc.start_date = {p1908->effective_start_year(), p1908->start_month, p1908->start_day, 0, 0, 0};
        sc.rng_seed = kRngSeed;
        sc.start_paused = false;
        sc.enable_calendar_markers = true;
        sc.initial_event_capacity = 256U;
        sc.max_events_per_update = 0U;
        sc.max_update_budget_ms = 0U;
        sim.initialize(sc);
        sim.scheduler().clear();

        geo::RealToGameEconomyScale esc = {};
        if (!geo::initialize_real_world_economy(*p1908, rctx, world, esc, sim, econ).is_ok()) {
            return false;
        }
        if (!mil.initialize(world, sim, econ, military::make_default_military_config(),
                            p1908, &rctx, true).is_ok()) {
            return false;
        }
        ai::AIConfig ac = {};
        if (!ai.initialize(world, sim, econ, mil, ac, 0xFFU).is_ok()) return false;
        ai.doctrine().load_from_file("data/doctrina_iron_front.json");
        ai.diplomacy().apply_historical_1908_diplomacy();
        province::ProvinceConfig pc = {};
        if (!pm.initialize(world, sim, econ, mil, &ai.diplomacy(), &ai.intelligence(),
                           &rctx, pc, p1908).is_ok()) {
            return false;
        }
        ai.attach_province_manager(&pm);
        mil.set_province_morale_query(
            [](void* ctx, std::uint16_t province_id) noexcept -> std::int32_t {
                const auto* self = static_cast<const ConquestSim*>(ctx);
                if (self == nullptr) return 80;
                const auto* ps = self->pm.province_state(province_id);
                return (ps != nullptr) ? ps->morale : 80;
            }, this);
        if (!politics.initialize(world, sim, econ, mil, ai.diplomacy(), &pm, 0U, true).is_ok()) {
            return false;
        }
        if (!victory.initialize(world, sim, econ, mil, ai.diplomacy(),
                                &ai.intelligence(), &pm, &politics, 0U).is_ok()) {
            return false;
        }
        ai.attach_victory_system(&victory);
        return true;
    }
};

std::uint8_t find_nation_by_name(const world::WorldMap& w, const char* needle) {
    for (std::size_t i = 0; i < w.nations.size(); ++i) {
        if (w.nations[i].name.find(needle) != std::string::npos) {
            return static_cast<std::uint8_t>(i);
        }
    }
    return world::kNoNation;
}

} // namespace

int main() {
    std::printf("=== IRON FRONT: SIMULACION CONQUISTA TOTAL (%d dias, IA total) ===\n", kTotalDays);

    ConquestSim s;
    if (!s.init()) {
        std::printf("VERDICT FAIL (init_fallido)\n");
        return 1;
    }
    const std::size_t nation_count = s.world.nations.size();
    const std::uint8_t uk = find_nation_by_name(s.world, "Reino Unido");
    std::printf("INIT ok nations=%zu provinces=%zu uk_nid=%u\n",
                nation_count, s.world.provinces.size(), (unsigned)uk);

    // Estado inicial por nación: provincias + propietarios de las provincias del Reino Unido.
    std::vector<std::int64_t> prov_count(nation_count, 0);
    std::vector<std::uint16_t> uk_provs;
    if (uk != world::kNoNation) {
        uk_provs = s.world.nations[uk].provinces;
    }
    for (std::size_t i = 0; i < nation_count; ++i) {
        prov_count[i] = static_cast<std::int64_t>(s.world.nations[i].provinces.size());
    }

    std::int64_t leader_prov = 0;
    for (std::int64_t v : prov_count) leader_prov = std::max(leader_prov, v);

    // Seguimiento del estancamiento del líder.
    std::int64_t prev_leader_prov = leader_prov;
    int stagnant_days = 0;
    bool stagnation_reported = false;
    bool uk_invaded = false;
    bool uk_eliminated = false;
    std::size_t total_conquest_day = 0;  // 0 = no alcanzado
    std::size_t eliminated_at_day = 0;
    std::int64_t max_share = 0;
    std::size_t uk_war_samples = 0;      // Muestras en que el UK tiene ≥1 guerra activa.
    std::size_t uk_max_wars = 0;         // Máximo de guerras activas del UK.

    // --- Telemetría diplomática: pactos en vigor por muestra ---
    std::size_t d_alliances = 0, d_nonagression = 0, d_rop = 0, d_ceasefire = 0, d_wars = 0;
    // Historial de propuestas: aceptadas/rechazadas/expiradas por tipo.
    std::size_t h_accepted[7] = {};
    std::size_t h_rejected[7] = {};
    std::size_t h_expired[7] = {};
    std::size_t h_completed[7] = {};
    std::size_t h_breached[7] = {};
    std::size_t d_max_alliances = 0, d_max_nonagression = 0, d_max_rop = 0;

    const auto t0 = std::chrono::steady_clock::now();
    int next_sample = kSampleEveryDays;
    for (int day = 1; day <= kTotalDays; ++day) {
        s.sim.advance_by_seconds(simulation::kSecondsPerDay);

        // Muestra cada kSampleEveryDays.
        if (day == next_sample) {
            next_sample += kSampleEveryDays;

            // Recuenta provincias por nación.
            for (std::size_t i = 0; i < nation_count; ++i) {
                prov_count[i] = static_cast<std::int64_t>(s.world.nations[i].provinces.size());
            }
            std::int64_t new_leader = 0;
            std::uint8_t leader_id = world::kNoNation;
            std::size_t alive = 0;
            for (std::size_t i = 0; i < nation_count; ++i) {
                if (prov_count[i] > 0) ++alive;
                if (prov_count[i] > new_leader) {
                    new_leader = prov_count[i];
                    leader_id = static_cast<std::uint8_t>(i);
                }
            }
            leader_prov = new_leader;

            // Detectar conquista total.
            if (alive <= 1 && total_conquest_day == 0) {
                total_conquest_day = static_cast<std::size_t>(day);
            }
            if (alive <= 1 && total_conquest_day == 0) total_conquest_day = static_cast<std::size_t>(day);

            // Detectar estancamiento del líder.
            if (leader_prov == prev_leader_prov && alive > 1) {
                stagnant_days += kSampleEveryDays;
            } else {
                stagnant_days = 0;
            }
            prev_leader_prov = leader_prov;

            if (stagnant_days >= kStagnationDays && !stagnation_reported) {
                stagnation_reported = true;
                std::printf("STAGNATION day=%d leader=%u prov=%lld dias_sin_crecimiento=%d alive=%zu\n",
                            day, (unsigned)leader_id, (long long)leader_prov, stagnant_days, alive);
            }

            // Detectar invasión/conquista de las Islas Británicas.
            if (uk != world::kNoNation) {
                // Guerras activas del UK (cuántos la amenazan por mar/tierra).
                std::size_t uk_wars = 0;
                for (std::uint8_t x = 0; x < nation_count; ++x) {
                    if (x == uk) continue;
                    if (s.ai.diplomacy().is_at_war(uk, x)) ++uk_wars;
                }
                if (uk_wars > 0) ++uk_war_samples;
                uk_max_wars = std::max<std::size_t>(uk_max_wars, uk_wars);

                bool uk_alive = (prov_count[uk] > 0);
                if (!uk_alive && !uk_eliminated) {
                    uk_eliminated = true;
                    std::printf("UK_ELIMINATED day=%d (Islas Britanicas conquistadas)\n", day);
                }
                if (uk_alive) {
                    // ¿Alguna provincia del UK pertenece a otro?
                    for (std::uint16_t pid : uk_provs) {
                        if (pid >= s.world.provinces.size()) continue;
                        if (s.world.provinces[pid].nation_id != uk) {
                            if (!uk_invaded) {
                                uk_invaded = true;
                                std::printf("UK_INVADED day=%d provincia=%u propietario=%u\n",
                                            day, (unsigned)pid,
                                            (unsigned)s.world.provinces[pid].nation_id);
                            }
                            break;
                        }
                    }
                }
            }

            // Share del líder.
            const std::int64_t total = static_cast<std::int64_t>(s.world.provinces.size());
            const std::int64_t share = total > 0 ? leader_prov * 100 / total : 0;
            max_share = std::max(max_share, share);

            // Línea compacta de estado.
            std::printf("STATE day=%-3d leader=%-2u prov=%-3lld share=%-3lld%% alive=%-2zu "
                        "uk=%s eliminated_total=%zu\n",
                        day, (unsigned)leader_id, (long long)leader_prov, (long long)share,
                        alive, (uk != world::kNoNation && prov_count[uk] > 0) ? "viva" : "caida",
                        (std::size_t)std::count_if(prov_count.begin(), prov_count.end(),
                                                   [](std::int64_t v) { return v <= 0; }));

            // Conteo de pactos diplomáticos vigentes (pares a<b).
            d_alliances = d_nonagression = d_rop = d_ceasefire = d_wars = 0;
            for (std::uint8_t a = 0; a < nation_count; ++a) {
                for (std::uint8_t b = static_cast<std::uint8_t>(a + 1); b < nation_count; ++b) {
                    const ai::DiplomaticState st =
                        s.ai.diplomacy().relation(a, b).state;
                    switch (st) {
                        case ai::DiplomaticState::Alliance:      ++d_alliances; break;
                        case ai::DiplomaticState::NonAggression: ++d_nonagression; break;
                        case ai::DiplomaticState::RightOfPassage: ++d_rop; break;
                        case ai::DiplomaticState::Ceasefire:     ++d_ceasefire; break;
                        case ai::DiplomaticState::War:           ++d_wars; break;
                        default: break;
                    }
                }
            }
            d_max_alliances = std::max(d_max_alliances, d_alliances);
            d_max_nonagression = std::max(d_max_nonagression, d_nonagression);
            d_max_rop = std::max(d_max_rop, d_rop);
            std::printf("DIP day=%-3d alliances=%zu nonagression=%zu right_of_passage=%zu "
                        "ceasefire=%zu wars=%zu\n",
                        day, d_alliances, d_nonagression, d_rop, d_ceasefire, d_wars);
        }

        // Parada anticipada si ya hay una sola nación viva.
        std::size_t alive_now = 0;
        for (std::int64_t v : prov_count) if (v > 0) ++alive_now;
        // (prov_count se refresca en la muestra; fuera de muestra usa el último valor)
        if (total_conquest_day != 0 && day >= static_cast<int>(total_conquest_day) + 5) {
            // Refresco completo para confirmar.
            alive_now = 0;
            for (std::size_t i = 0; i < nation_count; ++i)
                if (s.world.nations[i].provinces.size() > 0) ++alive_now;
            if (alive_now <= 1) break;
        }
    }
    const double elapsed_ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

    // --- Informe final ---
    std::size_t alive = 0;
    std::int64_t final_leader_prov = 0;
    std::uint8_t final_leader = world::kNoNation;
    for (std::size_t i = 0; i < nation_count; ++i) {
        const std::int64_t pv = static_cast<std::int64_t>(s.world.nations[i].provinces.size());
        if (pv > 0) ++alive;
        if (pv > final_leader_prov) {
            final_leader_prov = pv;
            final_leader = static_cast<std::uint8_t>(i);
        }
    }
    const std::int64_t total = static_cast<std::int64_t>(s.world.provinces.size());
    const std::int64_t final_share = total > 0 ? final_leader_prov * 100 / total : 0;
    const std::string conquest_str = (total_conquest_day != 0)
        ? ("SI (dia " + std::to_string(total_conquest_day) + ")") : "NO";
    const std::string uk_str = uk_eliminated ? "ELIMINADA" : (uk_invaded ? "INVADIDA" : "intacta");

    std::printf("FINAL elapsed_ms=%.0f days_run=%d alive=%zu leader=%u (%s) prov=%lld (%lld%%) "
                "max_share=%lld%% total_conquest=%s uk=%s\n",
                elapsed_ms, kTotalDays, alive, (unsigned)final_leader,
                (final_leader < s.world.nations.size()) ? s.world.nations[final_leader].name.c_str() : "-",
                (long long)final_leader_prov, (long long)final_share, (long long)max_share,
                conquest_str.c_str(), uk_str.c_str());
    std::printf("UK_WARS muestras_en_guerra=%zu guerras_max=%zu\n", uk_war_samples, uk_max_wars);

    // Ranking final.
    const auto& ranking = s.victory.national_ranking();
    std::printf("RANKING top5:\n");
    const std::size_t top = std::min<std::size_t>(5, ranking.size());
    for (std::size_t i = 0; i < top; ++i) {
        const auto& r = ranking[i];
        const std::string name = (r.nation_id < s.world.nations.size())
                                     ? s.world.nations[r.nation_id].name
                                     : std::string("?");
        std::printf("  #%d %s vp=%lld power=%lld prov=%lld share=%lld%%\n",
                    r.rank, name.c_str(), (long long)r.victory_points,
                    (long long)r.power_index, (long long)r.province_count,
                    (long long)r.territory_share_pct);
    }

    // --- Historial de acuerdos diplomáticos (propuestas formalizadas) ---
    const char* kKindNames[7] = {
        "Peace", "Ceasefire", "NonAggression", "RightOfPassage",
        "Alliance", "BilateralOffer", "CallToArms"
    };
    const std::size_t hist_count = s.ai.diplomacy().agreement_history_count();
    std::printf("DIP_HISTORY total=%zu\n", hist_count);
    for (std::size_t hi = 0U; hi < hist_count; ++hi) {
        const auto* rec = s.ai.diplomacy().recent_agreement(hi);
        if (rec == nullptr) break;
        const std::size_t ki = static_cast<std::size_t>(rec->kind);
        if (ki >= 7U) continue;
        switch (rec->outcome) {
            case ai::AgreementOutcome::Accepted:         ++h_accepted[ki]; break;
            case ai::AgreementOutcome::Rejected:         ++h_rejected[ki]; break;
            case ai::AgreementOutcome::Expired:          ++h_expired[ki]; break;
            case ai::AgreementOutcome::Completed:        ++h_completed[ki]; break;
            case ai::AgreementOutcome::Breached:         ++h_breached[ki]; break;
            default: break;
        }
    }
    for (std::size_t ki = 0U; ki < 7U; ++ki) {
        if (h_accepted[ki] > 0 || h_rejected[ki] > 0 || h_expired[ki] > 0 ||
            h_completed[ki] > 0 || h_breached[ki] > 0) {
            std::printf("DIP_PROP %-14s aceptadas=%zu rechazadas=%zu expiradas=%zu "
                        "cumplidas=%zu violadas=%zu\n",
                        kKindNames[ki], h_accepted[ki], h_rejected[ki],
                        h_expired[ki], h_completed[ki], h_breached[ki]);
        }
    }
    std::printf("DIP_MAX max_alliances=%zu max_nonagression=%zu max_right_of_passage=%zu\n",
                d_max_alliances, d_max_nonagression, d_max_rop);

    // --- Decisiones de la IA: derecho de paso y tránsito por mar ---------
    // Cada nación tiene su propio log de decisiones (ring buffer): recorrer
    // las entradas vivas de todas las naciones con IA.
    std::size_t ai_rop_proposals = 0;
    std::size_t ai_sea_transits = 0;
    for (std::size_t ni = 0U; ni < nation_count; ++ni) {
        const ai::NationAI* na = s.ai.nation_ai(static_cast<std::uint8_t>(ni));
        if (na == nullptr) continue;
        const auto& dlog = na->decisions.raw_log();
        const std::size_t dcap = dlog.size();
        const std::size_t dhead = na->decisions.raw_head();
        const std::size_t dcount = na->decisions.count();
        for (std::size_t i = 0U; i < dcount; ++i) {
            const std::size_t idx = (dhead + i) % dcap;
            const ai::AIDecisionRecord& rec = dlog[idx];
            if (std::strcmp(rec.category, "Derecho de paso") == 0) ++ai_rop_proposals;
            if (std::strcmp(rec.category, "Tránsito por mar") == 0) ++ai_sea_transits;
        }
    }
    std::printf("AI_TOOLS rop_propuestas=%zu transitos_mar=%zu\n",
                ai_rop_proposals, ai_sea_transits);

    // --- CHECKS ---
    int failures = 0;
    auto check = [&](bool ok, const char* what) {
        std::printf("CHECK %s %s\n", ok ? "OK" : "FAIL", what);
        if (!ok) ++failures;
    };

    check(!s.world.nations.empty(), "escenario_cargado");
    check(stagnation_reported == false || total_conquest_day != 0,
          "no_estancamiento_sin_conquista");
    check(final_leader_prov > 0, "existe_lider");
    check(s.sim.current_time() >= static_cast<simulation::WorldTime>(kTotalDays) *
                 simulation::kSecondsPerDay || total_conquest_day != 0,
          "reloj_avanzó_o_conquista_total");
    check(ai_rop_proposals > 0 || d_max_rop > 0, "ia_usa_derecho_de_paso");

    std::printf("INFO conquista_total=%s estancamiento=%s islas_britanicas=%s\n",
                total_conquest_day != 0 ? "SI" : "NO",
                stagnation_reported ? "SINOP" : "NO",
                uk_eliminated ? "CONQUISTADAS" : (uk_invaded ? "INVADIDAS" : "INTACTAS"));

    if (failures == 0) {
        std::printf("VERDICT PASS\n");
        return 0;
    }
    std::printf("VERDICT FAIL (%d checks fallidos)\n", failures);
    return 1;
}
