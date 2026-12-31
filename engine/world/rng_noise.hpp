#ifndef ENGINE_WORLD_RNG_NOISE_HPP
#define ENGINE_WORLD_RNG_NOISE_HPP

#include <cstdint>

namespace engine::world {

/// Deterministic, platform-independent 64-bit PRNG (SplitMix64).
/// Avoids implementation differences of std::rand or std::uniform_* across
/// MSVC (Windows 7 x86), MinGW, GCC, and Emscripten WebAssembly.
class DeterministicRng {
public:
    explicit DeterministicRng(std::uint64_t seed) noexcept : state_(seed) {}

    std::uint64_t next_u64() noexcept {
        std::uint64_t z = (state_ += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31U);
    }

    std::uint32_t next_u32() noexcept {
        return static_cast<std::uint32_t>(next_u64() >> 32U);
    }

    /// Returns a deterministic float in [0.0, 1.0).
    float next_float01() noexcept {
        return static_cast<float>(next_u32() >> 8U) * (1.0f / 16777216.0f);
    }

    /// Returns a deterministic float in [min_val, max_val).
    float next_range(float min_val, float max_val) noexcept {
        return min_val + (max_val - min_val) * next_float01();
    }

    /// Returns a deterministic integer in [0, bound).
    std::uint32_t next_bounded(std::uint32_t bound) noexcept {
        return (bound == 0) ? 0U : (next_u32() % bound);
    }

private:
    std::uint64_t state_;
};

/// Fast deterministic 2D gradient noise (Perlin-style quintic smoothstep) + fBM.
/// Pure integer hashing and simple floats: no trig calls, low CPU cost on 1.6 GHz x86.
class Noise2D {
public:
    explicit Noise2D(std::uint32_t seed = 1) noexcept : seed_(seed) {}

    /// Single-octave smooth gradient noise returning roughly [-1.0, 1.0].
    float sample(float x, float y) const noexcept;

    /// Multi-octave fractional Brownian motion returning roughly [-1.0, 1.0].
    float fbm(float x, float y, int octaves, float lacunarity = 2.0f, float gain = 0.5f) const noexcept;

    /// Ridge noise derived from 1 - |fbm| in [0.0, 1.0], useful for irregular coasts.
    float ridged_fbm(float x, float y, int octaves, float lacunarity = 2.0f, float gain = 0.5f) const noexcept;

private:
    std::uint32_t hash2(int ix, int iy) const noexcept;
    float grad_dot(int ix, int iy, float dx, float dy) const noexcept;

    std::uint32_t seed_;
};

} // namespace engine::world

#endif // ENGINE_WORLD_RNG_NOISE_HPP
