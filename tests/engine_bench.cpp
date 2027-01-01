// Benchmark del motor de IronFront: simulacion, IA y renderizado.
//
// Objetivo: identificar cuellos de botella y limitaciones de rendimiento para
// equipos low-spec (Windows 7 x86) y WebAssembly (Chromebook).
//
// Mide:
//   A) Simulacion + IA: costo de avanzar un dia (step_one_day) dia a dia, con
//      conteo de ejercitos/unidades, para ver la acumulacion de tropas y el
//      enlentecimento de los dias 152-160. Es la metrica que coincide con el
//      "42 s/dia en la PC" vs "5 s/dia en el Chromebook".
//   B) IA aislada: costo de las evaluaciones forzadas (strategica, economica,
//      militar, tactica, diplomatica, inteligencia) por nación.
//   C) Renderizado: throughput de sprites (1000/2000/5000/10000) via
//      PixelRenderer + Camera2D con culling, en ms/frame y FPS. Verifica el
//      objetivo minimo de >=1000 sprites de unidades.
//
// Uso (ejecutar desde la raiz del repo, lee data/europa_1908.ifgeo):
//   engine_bench [dias] [--no-render]
//     dias         numero de dias a avanzar (por defecto 180, cubre el rango 152-160)
//     --no-render  omitir la seccion de renderizado (util en headless)
//
// La seccion de renderizado solo se compila si se enlaza con SDL2
// (ENGINE_BENCH_HAS_SDL2). Sin display, definir SDL_VIDEODRIVER=dummy.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "engine/ai/ai_manager.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/economy/world_market.hpp"
#include "engine/geo/geo_binary.hpp"
#include "engine/geo/geo_economy_bridge.hpp"
#include "engine/geo/geo_projector.hpp"
#include "engine/military/military_system.hpp"
#include "engine/platform/platform.hpp"
#include "engine/province/province_manager.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/simulation/world_clock.hpp"
#include "engine/world/world_generator.hpp"

#if defined(ENGINE_BENCH_HAS_SDL2)
#include "engine/graphics/camera2d.hpp"
#include "engine/graphics/pixel_renderer.hpp"
#include "engine/graphics/test_sprites.hpp"
#include "engine/graphics/types.hpp"
#include <SDL2/SDL.h>
#endif

namespace {

using namespace engine;

std::uint64_t now_ns() noexcept {
    return platform::get_monotonic_time_ns();
}

double ns_to_ms(std::uint64_t a, std::uint64_t b) noexcept {
    return static_cast<double>(b - a) / 1000000.0;
}

std::vector<std::uint8_t> read_file_bytes(const char* path) {
    std::vector<std::uint8_t> out;
    std::FILE* f = std::fopen(path, "rb");
    if (!f) return out;
    std::fseek(f, 0, SEEK_END);
    const long sz = std::ftell(f);
    if (sz <= 0) { std::fclose(f); return out; }
    std::rewind(f);
    out.resize(static_cast<std::size_t>(sz));
    const std::size_t rd = std::fread(out.data(), 1U, out.size(), f);
    std::fclose(f);
    if (rd != out.size()) out.clear();
    return out;
}

// ---- World enlazado completo (igual que telemetry_match) ----
struct BenchWorld {
    geo::RealCountryPack pack;
    world::WorldMap world;
    geo::RealMapContext rctx;
    simulation::SimulationManager sim;
    economy::EconomySystem econ;
    military::MilitarySystem mil;
    ai::AIManager ai;
    province::ProvinceManager pm;
    economy::WorldMarket market;

    bool init(const std::vector<std::uint8_t>& bytes) {
        if (!geo::load_geopack_from_memory(bytes.data(), bytes.size(), pack).is_ok() ||
            pack.periods.empty()) return false;
        const auto* p1908 = &pack.periods[0];
        if (!geo::build_real_world_map(*p1908, geo::AdminDetailLevel::Admin1, false,
                                       960, 490, world, rctx).is_ok()) return false;
        simulation::SimulationConfig sc = {};
        sc.start_date = {p1908->effective_start_year(), p1908->start_month, p1908->start_day, 0, 0, 0};
        sc.rng_seed = 19081914ULL;
        sim.initialize(sc);
        geo::RealToGameEconomyScale esc = {};
        if (!geo::initialize_real_world_economy(*p1908, rctx, world, esc, sim, econ).is_ok()) return false;
        if (!mil.initialize(world, sim, econ, military::make_default_military_config(),
                            p1908, &rctx, true).is_ok()) return false;
        ai::AIConfig ac = {};
        if (!ai.initialize(world, sim, econ, mil, ac, 0xFFU).is_ok()) return false;
        ai.doctrine().load_from_file("data/doctrina_iron_front.json");
        ai.diplomacy().apply_historical_1908_diplomacy();
        province::ProvinceConfig pc = {};
        if (!pm.initialize(world, sim, econ, mil, &ai.diplomacy(), &ai.intelligence(),
                           &rctx, pc, p1908).is_ok()) return false;
        ai.attach_province_manager(&pm);
        std::vector<std::string> names;
        for (const auto& wn : world.nations) names.push_back(wn.name);
        economy::MarketConfig mc = {};
        if (!market.initialize(econ, sim, mc, &ai.diplomacy(), &names).is_ok()) return false;
        ai.attach_world_market(&market);
        return true;
    }

    // Conteo de fuerzas: ejercitos vivos y total de unidades (cantidad).
    struct ForceCount {
        std::uint64_t armies = 0;
        std::uint64_t unit_qty = 0;
    };
    ForceCount count_forces() const {
        ForceCount fc{};
        for (const auto& a : mil.armies()) {
            if (!a.is_alive()) continue;
            ++fc.armies;
            for (const auto& g : a.units) {
                if (g.quantity > 0) fc.unit_qty += static_cast<std::uint64_t>(g.quantity);
            }
        }
        return fc;
    }
};

struct DaySample {
    int day = 0;
    double ms = 0.0;
    std::uint64_t armies = 0;
    std::uint64_t unit_qty = 0;
};

// ---- Seccion A: simulacion dia a dia ----
void bench_simulation(BenchWorld& bw, int total_days) {
    std::printf("\n=== A) Simulacion + IA: avance dia a dia ===\n");
    std::printf("dias_totales=%d nations=%zu provinces=%zu\n",
                total_days, bw.world.nations.size(), bw.world.provinces.size());

    std::vector<DaySample> samples;
    samples.reserve(static_cast<std::size_t>(total_days));
    std::uint64_t total_events = 0;

    for (int d = 1; d <= total_days; ++d) {
        const std::uint64_t t0 = now_ns();
        const std::uint64_t ev = bw.sim.step_one_day();
        const std::uint64_t t1 = now_ns();
        total_events += ev;

        DaySample s{};
        s.day = d;
        s.ms = ns_to_ms(t0, t1);
        const auto fc = bw.count_forces();
        s.armies = fc.armies;
        s.unit_qty = fc.unit_qty;
        samples.push_back(s);

        if (d % 10 == 0 || d == total_days) {
            std::printf("  dia %3d: %8.2f ms | ejercitos=%-5llu unidades=%-7llu\n",
                        d, s.ms,
                        (unsigned long long)s.armies, (unsigned long long)s.unit_qty);
            std::fflush(stdout);
        }
    }

    // Agrupado por rangos de 30 dias.
    std::printf("\n  Rango        dias  ms/dia(prom)  ms/dia(max)  ejercitos  unidades\n");
    const int range = 30;
    for (int r0 = 1; r0 <= total_days; r0 += range) {
        int r1 = std::min(total_days, r0 + range - 1);
        double sum = 0.0, mx = 0.0;
        std::uint64_t armies = 0, qty = 0;
        std::size_t n = 0;
        for (int d = r0; d <= r1; ++d) {
            const DaySample& s = samples[static_cast<std::size_t>(d - 1)];
            sum += s.ms;
            if (s.ms > mx) mx = s.ms;
            armies = s.armies;
            qty = s.unit_qty;
            ++n;
        }
        std::printf("  %3d-%-3d     %4zu  %11.2f  %11.2f  %9llu  %8llu\n",
                    r0, r1, n, sum / static_cast<double>(n), mx,
                    (unsigned long long)armies, (unsigned long long)qty);
    }

    // Destacado: el rango 152-160 (acumulacion de tropas).
    auto range_stats = [&](int a, int b) {
        double sum = 0.0, mx = 0.0;
        std::uint64_t armies = 0, qty = 0;
        std::size_t n = 0;
        for (int d = a; d <= b && d <= total_days; ++d) {
            const DaySample& s = samples[static_cast<std::size_t>(d - 1)];
            sum += s.ms;
            if (s.ms > mx) mx = s.ms;
            armies = s.armies;
            qty = s.unit_qty;
            ++n;
        }
        if (n == 0) return;
        std::printf("  rango %d-%d: prom=%.2f ms/dia  max=%.2f ms/dia  ejercitos=%llu  unidades=%llu\n",
                    a, b, sum / static_cast<double>(n), mx,
                    (unsigned long long)armies, (unsigned long long)qty);
    };
    std::printf("\n  Rangos criticos:\n");
    range_stats(1, 30);
    range_stats(91, 120);
    range_stats(121, 150);
    range_stats(151, 160);
    if (total_days >= 161) range_stats(161, std::min(180, total_days));

    // Estimacion: costo de "pasar un dia" a la velocidad maxima del juego.
    // El juego avanza un dia en un frame; el tiempo real depende de la carga.
    double avg = 0.0;
    for (const auto& s : samples) avg += s.ms;
    avg /= static_cast<double>(samples.size());
    std::printf("\n  EVENTOS_PROCESADOS_TOTAL=%llu\n", (unsigned long long)total_events);
    std::printf("  PROMEDIO_MS_POR_DIA=%.2f\n", avg);
    std::printf("  TARGET comparacion: PC ~42000 ms/dia (observado), Chromebook ~5000 ms/dia\n");
}

// ---- Seccion B: IA aislada ----
void bench_ai(BenchWorld& bw) {
    std::printf("\n=== B) IA aislada: evaluaciones forzadas por nación ===\n");
    const std::size_t nations = bw.world.nations.size();
    std::printf("nations=%zu\n", nations);

    struct EvalSet {
        const char* name;
        void (ai::AIManager::*fn)(std::uint8_t);
    };
    const EvalSet evals[] = {
        {"strategica",  &ai::AIManager::run_strategic_eval_now},
        {"economica",   &ai::AIManager::run_economic_eval_now},
        {"militar",     &ai::AIManager::run_military_eval_now},
        {"tactica",     &ai::AIManager::run_tactical_eval_now},
        {"diplomatica", &ai::AIManager::run_diplomatic_eval_now},
        {"inteligencia", &ai::AIManager::run_intel_eval_now},
    };

    std::printf("  evaluacion   ms_total   ms/nacion\n");
    for (const auto& e : evals) {
        const std::uint64_t t0 = now_ns();
        for (std::size_t i = 0; i < nations; ++i) {
            (bw.ai.*(e.fn))(static_cast<std::uint8_t>(i));
        }
        const std::uint64_t t1 = now_ns();
        const double total_ms = ns_to_ms(t0, t1);
        std::printf("  %-11s  %8.2f  %8.2f\n", e.name, total_ms,
                    total_ms / static_cast<double>(nations));
    }

    const auto& ad = bw.ai.diagnostics();
    std::printf("  IA diagnostics: decisions=%llu buildings_built=%llu espionage=%llu agents=%llu\n",
                (unsigned long long)ad.decisions_recorded,
                (unsigned long long)ad.buildings_built,
                (unsigned long long)ad.espionage_ops_launched,
                (unsigned long long)ad.agents_recruited);
}

// ---- Seccion C: renderizado de sprites ----
#if defined(ENGINE_BENCH_HAS_SDL2)
void bench_render() {
    std::printf("\n=== C) Renderizado: throughput de sprites ===\n");

    graphics::RendererConfig cfg = {};
    cfg.internal_width = 640;
    cfg.internal_height = 360;
    cfg.window_width = 640;
    cfg.window_height = 360;
    cfg.scale_mode = graphics::DisplayScaleMode::AutoInteger;
    cfg.vsync = false; // medimos costo de dibujo, no de presentacion
    cfg.title = "IronFront Bench";

    graphics::PixelRenderer renderer;
    const core::Error err = renderer.initialize(cfg);
    if (!err.is_ok()) {
        std::printf("  RENDER_SKIPPED init_failed: %s\n", err.message);
        return;
    }
    std::printf("  renderer=%s software=%d internal=%dx%d\n",
                renderer.renderer_name(), renderer.is_software_renderer() ? 1 : 0,
                renderer.internal_width(), renderer.internal_height());

    graphics::TestSpriteSet sprites = {};
    if (!graphics::build_test_sprite_set(renderer.resources(), sprites).is_ok()) {
        std::printf("  RENDER_SKIPPED no_test_sprites\n");
        renderer.shutdown();
        return;
    }
    const graphics::SpriteRegion& sprite = sprites.vehicle;

    graphics::Camera2D cam;
    cam.set_viewport(renderer.internal_width(), renderer.internal_height());
    // Zoom alto: mas sprites visibles (el escenario de dias 152-160).
    cam.set_zoom(6);
    cam.set_position(0.0f, 0.0f);

    // Distribuimos sprites en una area del mundo; algunos fuera de viewport
    // para medir el culling.
    constexpr int kWorldSpan = 4096;
    const std::vector<int> counts = {1000, 2000, 5000, 10000};

    std::printf("  sprite_count  ms/frame(prom)  FPS   draw_calls  drawn  culled\n");
    for (int n : counts) {
        // Pre-calculamos posiciones estables.
        std::vector<std::pair<float, float>> pos;
        pos.reserve(static_cast<std::size_t>(n));
        for (int i = 0; i < n; ++i) {
            const float x = static_cast<float>((i * 53) % kWorldSpan) - static_cast<float>(kWorldSpan) / 2.0f;
            const float y = static_cast<float>((i * 31) % kWorldSpan) - static_cast<float>(kWorldSpan) / 2.0f;
            pos.emplace_back(x, y);
        }

        const int iters = std::max(10, n / 500); // mas iteraciones para sprites reducidos
        double total_ms = 0.0;
        std::uint32_t drawn = 0, culled = 0, calls = 0;
        for (int it = 0; it < iters; ++it) {
            const std::uint64_t t0 = now_ns();
            renderer.begin_frame(graphics::Color{10, 10, 20, 255});
            for (const auto& p : pos) {
                renderer.draw_world_sprite(sprite, cam, p.first, p.second, false);
            }
            renderer.end_frame(graphics::Color{0, 0, 0, 255});
            const std::uint64_t t1 = now_ns();
            total_ms += ns_to_ms(t0, t1);
            const auto& st = renderer.last_stats();
            drawn = st.sprites_drawn;
            culled = st.sprites_culled;
            calls = st.draw_calls;
        }
        const double avg_ms = total_ms / static_cast<double>(iters);
        const double fps = avg_ms > 0.0 ? 1000.0 / avg_ms : 0.0;
        std::printf("  %10d  %14.3f  %6.1f  %10u  %5u  %5u\n",
                    n, avg_ms, fps, calls, drawn, culled);
    }

    // Check del objetivo minimo: 1000 sprites a 60 FPS (16.67 ms/frame).
    constexpr int kTarget = 1000;
    std::vector<std::pair<float, float>> pos;
    pos.reserve(static_cast<std::size_t>(kTarget));
    for (int i = 0; i < kTarget; ++i) {
        const float x = static_cast<float>((i * 53) % kWorldSpan) - static_cast<float>(kWorldSpan) / 2.0f;
        const float y = static_cast<float>((i * 31) % kWorldSpan) - static_cast<float>(kWorldSpan) / 2.0f;
        pos.emplace_back(x, y);
    }
    double total_ms = 0.0;
    const int iters = 30;
    for (int it = 0; it < iters; ++it) {
        const std::uint64_t t0 = now_ns();
        renderer.begin_frame(graphics::Color{10, 10, 20, 255});
        for (const auto& p : pos) {
            renderer.draw_world_sprite(sprite, cam, p.first, p.second, false);
        }
        renderer.end_frame(graphics::Color{0, 0, 0, 255});
        const std::uint64_t t1 = now_ns();
        total_ms += ns_to_ms(t0, t1);
    }
    const double avg_ms = total_ms / static_cast<double>(iters);
    const double fps = avg_ms > 0.0 ? 1000.0 / avg_ms : 0.0;
    const bool ok = avg_ms <= 16.67;
    std::printf("\n  TARGET_1000_SPRITES: %.3f ms/frame, %.1f FPS -> %s\n",
                avg_ms, fps, ok ? "OK (<=16.67 ms, 60 FPS)" : "FAIL (por encima del presupuesto)");

    renderer.shutdown();
}
#else
void bench_render() {
    std::printf("\n=== C) Renderizado: omitido (SDL2 no enlazado en este build) ===\n");
}
#endif

} // namespace

int main(int argc, char** argv) {
    platform::initialize();

    int total_days = 180;
    bool do_render = true;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--no-render") {
            do_render = false;
        } else {
            try {
                total_days = std::stoi(a);
            } catch (...) {
                // ignore
            }
        }
    }
    if (total_days < 1) total_days = 180;
    if (total_days > 1000) total_days = 1000;

    std::printf("IronFront Engine Benchmark\n");
    std::printf("==========================\n");

    const std::vector<std::uint8_t> raw = read_file_bytes("data/europa_1908.ifgeo");
    if (raw.empty()) {
        std::printf("ERROR: no se pudo leer data/europa_1908.ifgeo (ejecutar desde la raiz del repo)\n");
        platform::shutdown();
        return 1;
    }

    BenchWorld bw;
    if (!bw.init(raw)) {
        std::printf("ERROR: inicializacion del world fallida\n");
        platform::shutdown();
        return 1;
    }

    bench_simulation(bw, total_days);
    bench_ai(bw);
    if (do_render) {
        bench_render();
    }

    std::printf("\n=== Resumen ===\n");
    std::printf("Revisar: PROMEDIO_MS_POR_DIA (simulacion+IA), rango 151-160 (acumulacion),\n");
    std::printf("        y la seccion de render (1000 sprites a 60 FPS = objetivo minimo).\n");

    platform::shutdown();
    return 0;
}
