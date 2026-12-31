#include <cstdio>

#include "engine/platform/platform.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/time/clock.hpp"

int main() {
    engine::platform::initialize();
    engine::time::Clock bench_clock;
    bench_clock.reset();

    using namespace engine::simulation;
    SimulationManager sim;
    SimulationConfig cfg = {};
    cfg.rng_seed = 1900ULL;
    cfg.start_paused = true;
    cfg.time_scale = 3600.0;
    cfg.initial_event_capacity = 1024;
    cfg.enable_calendar_markers = false;
    sim.initialize(cfg);

    // 1. Paused fast-path cost (1,000,000 update calls while paused).
    const double t0 = bench_clock.elapsed_seconds();
    std::uint64_t processed = 0;
    for (int i = 0; i < 1000000; ++i) {
        processed += sim.update(1.0 / 60.0);
    }
    const double paused_ms = (bench_clock.elapsed_seconds() - t0) * 1000.0;

    // 2. Schedule 1,000 out-of-order events, cancel 200, then jump 365 days in one call.
    const double t1 = bench_clock.elapsed_seconds();
    for (int i = 0; i < 1000; ++i) {
        const WorldTime when = static_cast<WorldTime>(
            ((static_cast<std::uint64_t>(i) * 2654435761ULL) % static_cast<std::uint64_t>(kSecondsPerDay * 365)) + 1);
        const EventId id = sim.schedule_event(when, EventType::DiagnosticProbe, kSystemSubsystemId, i % 5, static_cast<std::uint64_t>(i));
        if ((i % 5) == 0) {
            sim.cancel_event(id);
        }
    }
    const double sched_ms = (bench_clock.elapsed_seconds() - t1) * 1000.0;

    const double t2 = bench_clock.elapsed_seconds();
    const std::uint64_t dispatched = sim.advance_by_seconds(kSecondsPerDay * 365, TickReason::OfflineCatchUp);
    const double jump_ms = (bench_clock.elapsed_seconds() - t2) * 1000.0;

    std::printf("Simulation Benchmark (single-threaded, -O2)\n");
    std::printf("  sizeof(SimulationEvent) = %zu bytes\n", sizeof(SimulationEvent));
    std::printf("  sizeof(SimulationState) = %zu bytes (empty pending)\n", sizeof(SimulationState));
    std::printf("  1,000,000 paused update() calls: %.3f ms (events processed: %llu)\n",
                paused_ms, static_cast<unsigned long long>(processed));
    std::printf("  Schedule 1,000 + cancel 200 events: %.3f ms\n", sched_ms);
    std::printf("  365-day discrete jump (%llu events dispatched): %.3f ms | checksum=%016llX\n",
                static_cast<unsigned long long>(dispatched),
                jump_ms,
                static_cast<unsigned long long>(sim.state_checksum()));

    engine::platform::shutdown();
    return 0;
}
