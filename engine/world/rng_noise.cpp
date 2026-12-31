#include "engine/world/rng_noise.hpp"

#include <cmath>

namespace engine::world {

namespace {

inline float fade_quintic(float t) noexcept {
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

inline float lerp_f(float a, float b, float t) noexcept {
    return a + (b - a) * t;
}

} // namespace

std::uint32_t Noise2D::hash2(int ix, int iy) const noexcept {
    std::uint32_t h = static_cast<std::uint32_t>(ix) * 0x27D4EB2DU ^
                      static_cast<std::uint32_t>(iy) * 0x165667B1U ^
                      seed_ * 0x9E3779B9U;
    h = (h ^ (h >> 15U)) * 0x85EBCA6BU;
    h = (h ^ (h >> 13U)) * 0xC2B2AE35U;
    return h ^ (h >> 16U);
}

float Noise2D::grad_dot(int ix, int iy, float dx, float dy) const noexcept {
    // 8 unit-like axis/diagonal gradients selected without trig or lookup tables.
    switch (hash2(ix, iy) & 7U) {
        case 0: return  dx;
        case 1: return -dx;
        case 2: return  dy;
        case 3: return -dy;
        case 4: return (dx + dy) * 0.70710678f;
        case 5: return (-dx + dy) * 0.70710678f;
        case 6: return (dx - dy) * 0.70710678f;
        default: return (-dx - dy) * 0.70710678f;
    }
}

float Noise2D::sample(float x, float y) const noexcept {
    const float fx = std::floor(x);
    const float fy = std::floor(y);
    const int ix = static_cast<int>(fx);
    const int iy = static_cast<int>(fy);
    const float dx = x - fx;
    const float dy = y - fy;

    const float u = fade_quintic(dx);
    const float v = fade_quintic(dy);

    const float n00 = grad_dot(ix,     iy,     dx,        dy);
    const float n10 = grad_dot(ix + 1, iy,     dx - 1.0f, dy);
    const float n01 = grad_dot(ix,     iy + 1, dx,        dy - 1.0f);
    const float n11 = grad_dot(ix + 1, iy + 1, dx - 1.0f, dy - 1.0f);

    const float nx0 = lerp_f(n00, n10, u);
    const float nx1 = lerp_f(n01, n11, u);
    // Slight gain so 2D gradient noise fills [-1, 1] comfortably.
    return lerp_f(nx0, nx1, v) * 1.35f;
}

float Noise2D::fbm(float x, float y, int octaves, float lacunarity, float gain) const noexcept {
    float sum = 0.0f;
    float amplitude = 0.5f;
    float frequency = 1.0f;
    float norm = 0.0f;

    for (int i = 0; i < octaves; ++i) {
        sum += sample(x * frequency, y * frequency) * amplitude;
        norm += amplitude;
        frequency *= lacunarity;
        amplitude *= gain;
    }

    return (norm > 0.0f) ? (sum / norm) : 0.0f;
}

float Noise2D::ridged_fbm(float x, float y, int octaves, float lacunarity, float gain) const noexcept {
    float sum = 0.0f;
    float amplitude = 0.5f;
    float frequency = 1.0f;
    float norm = 0.0f;

    for (int i = 0; i < octaves; ++i) {
        const float v = 1.0f - std::fabs(sample(x * frequency, y * frequency));
        sum += (v * v) * amplitude;
        norm += amplitude;
        frequency *= lacunarity;
        amplitude *= gain;
    }

    return (norm > 0.0f) ? (sum / norm) : 0.0f;
}

} // namespace engine::world
