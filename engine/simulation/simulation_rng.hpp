#ifndef ENGINE_SIMULATION_SIMULATION_RNG_HPP
#define ENGINE_SIMULATION_SIMULATION_RNG_HPP

#include <cstdint>

namespace engine::simulation {

/// Serializable snapshot of the deterministic simulation PRNG state.
struct SimulationRngState {
    std::uint64_t seed = 0;
    std::uint64_t state = 0;
    std::uint64_t draws = 0;
};

/// Platform-independent deterministic PRNG (SplitMix64) dedicated to the
/// simulation core. Completely decoupled from world generation RNG and from
/// real system clocks, guaranteeing identical sequences on Win32 x86, Linux,
/// and Emscripten WebAssembly for the same seed and event history.
class SimulationRng {
public:
    explicit SimulationRng(std::uint64_t seed = 1ULL) noexcept
        : seed_(seed), state_(seed), draws_(0) {}

    void reset(std::uint64_t seed) noexcept {
        seed_ = seed;
        state_ = seed;
        draws_ = 0;
    }

    SimulationRngState get_state() const noexcept {
        return SimulationRngState{seed_, state_, draws_};
    }

    void set_state(const SimulationRngState& snapshot) noexcept {
        seed_ = snapshot.seed;
        state_ = snapshot.state;
        draws_ = snapshot.draws;
    }

    std::uint64_t seed() const noexcept { return seed_; }
    std::uint64_t draws() const noexcept { return draws_; }

    std::uint64_t next_u64() noexcept {
        ++draws_;
        std::uint64_t z = (state_ += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31U);
    }

    std::uint32_t next_u32() noexcept {
        return static_cast<std::uint32_t>(next_u64() >> 32U);
    }

    /// Returns a deterministic integer in [0, bound).
    std::uint32_t next_bounded(std::uint32_t bound) noexcept {
        return (bound == 0U) ? 0U : (next_u32() % bound);
    }

    /// Returns a deterministic float in [0.0, 1.0).
    float next_float01() noexcept {
        return static_cast<float>(next_u32() >> 8U) * (1.0f / 16777216.0f);
    }

    /// Returns a deterministic float in [min_val, max_val).
    float next_range(float min_val, float max_val) noexcept {
        return min_val + (max_val - min_val) * next_float01();
    }

private:
    std::uint64_t seed_;
    std::uint64_t state_;
    std::uint64_t draws_;
};

} // namespace engine::simulation

#endif // ENGINE_SIMULATION_SIMULATION_RNG_HPP
