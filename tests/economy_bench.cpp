#include <cstdio>

#include "engine/economy/economy_system.hpp"
#include "engine/platform/platform.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/time/clock.hpp"
#include "engine/world/world_generator.hpp"

int main() {
    engine::platform::initialize();
    engine::time::Clock clk;

    engine::world::GenerationParams wp = {};
    wp.seed = 1001ULL;
    engine::world::WorldMap world;
    engine::world::generate_world(wp, world);

    engine::simulation::SimulationManager sim;
    engine::simulation::SimulationConfig sc = {};
    sc.rng_seed = 19001918ULL;
    sc.start_paused = true;
    sc.enable_calendar_markers = false;
    sim.initialize(sc);

    engine::economy::EconomySystem econ;
    econ.initialize(world, sim);

    // Avanzar 365 ciclos económicos diarios mediante eventos discretos.
    clk.reset();
    const std::uint64_t events =
        sim.advance_by_seconds(engine::simulation::kSecondsPerDay * 365, engine::simulation::TickReason::OfflineCatchUp);
    const double elapsed_ms = clk.elapsed_seconds() * 1000.0;

    std::printf("Rendimiento económico (monohilo, -O2)\n");
    std::printf("  sizeof(ResourceLedger)      = %zu bytes\n", sizeof(engine::economy::ResourceLedger));
    std::printf("  sizeof(ProvinceEconomy)     = %zu bytes\n", sizeof(engine::economy::ProvinceEconomy));
    std::printf("  sizeof(NationalEconomy)     = %zu bytes\n", sizeof(engine::economy::NationalEconomy));
    std::printf("  sizeof(EconomicTransaction) = %zu bytes\n", sizeof(engine::economy::EconomicTransaction));
    std::printf("  365 ciclos diarios (%llu eventos): %.3f ms (%.2f us/ciclo)\n",
                static_cast<unsigned long long>(events),
                elapsed_ms,
                (elapsed_ms * 1000.0) / 365.0);
    std::printf("  Escaseces detectadas: %llu | Duplicados bloqueados: %llu | Checksum: %016llX\n",
                static_cast<unsigned long long>(econ.diagnostics().shortage_events),
                static_cast<unsigned long long>(econ.diagnostics().duplicates_blocked),
                static_cast<unsigned long long>(econ.diagnostics().economy_checksum));

    engine::platform::shutdown();
    return 0;
}
