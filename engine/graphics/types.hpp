#ifndef ENGINE_GRAPHICS_TYPES_HPP
#define ENGINE_GRAPHICS_TYPES_HPP

#include <cstddef>
#include <cstdint>

namespace engine::graphics {

/// Lightweight RGBA color value for pixel-art rendering.
struct Color {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 255;

    constexpr bool operator==(const Color& other) const noexcept {
        return r == other.r && g == other.g && b == other.b && a == other.a;
    }
};

/// Packs an RGBA color into a 32-bit little-endian-friendly ABGR/RGBA memory pixel
/// ordered explicitly as [R, G, B, A] bytes for SDL_PIXELFORMAT_RGBA32 upload.
constexpr std::uint32_t pack_rgba32(Color color) noexcept {
    return (static_cast<std::uint32_t>(color.r)) |
           (static_cast<std::uint32_t>(color.g) << 8U) |
           (static_cast<std::uint32_t>(color.b) << 16U) |
           (static_cast<std::uint32_t>(color.a) << 24U);
}

/// Integer rectangle in pixel or texel space.
struct RectI {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

/// Floating-point rectangle in world space.
struct RectF {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
};

/// Strong handle referencing a texture registered in ResourceManager.
struct TextureHandle {
    std::uint32_t id = 0;

    constexpr bool is_valid() const noexcept { return id != 0; }
    constexpr bool operator==(const TextureHandle& other) const noexcept { return id == other.id; }
    constexpr bool operator!=(const TextureHandle& other) const noexcept { return id != other.id; }
};

/// Sub-rectangle of a texture or packed atlas representing one drawable sprite.
struct SpriteRegion {
    TextureHandle texture = {};
    RectI src = {};
    int pivot_x = 0;
    int pivot_y = 0;

    constexpr bool is_valid() const noexcept {
        return texture.is_valid() && src.w > 0 && src.h > 0;
    }
};

/// Uniform grid spritesheet descriptor slicing a texture or atlas region into cells.
struct Spritesheet {
    TextureHandle texture = {};
    int origin_x = 0;
    int origin_y = 0;
    int cell_width = 0;
    int cell_height = 0;
    int columns = 0;
    int rows = 0;

    constexpr bool is_valid() const noexcept {
        return texture.is_valid() && cell_width > 0 && cell_height > 0 && columns > 0 && rows > 0;
    }

    constexpr SpriteRegion frame_at(int col, int row, int pivot_x = 0, int pivot_y = 0) const noexcept {
        if (!is_valid() || col < 0 || col >= columns || row < 0 || row >= rows) {
            return SpriteRegion{};
        }
        return SpriteRegion{
            texture,
            RectI{
                origin_x + col * cell_width,
                origin_y + row * cell_height,
                cell_width,
                cell_height
            },
            pivot_x,
            pivot_y
        };
    }

    constexpr SpriteRegion frame_index(int index, int pivot_x = 0, int pivot_y = 0) const noexcept {
        if (!is_valid() || index < 0 || index >= columns * rows) {
            return SpriteRegion{};
        }
        return frame_at(index % columns, index / columns, pivot_x, pivot_y);
    }
};

/// Strategy for scaling the internal pixel buffer onto the output window.
enum class DisplayScaleMode : std::uint8_t {
    AutoInteger = 0, // Largest integer multiple that fits inside the output window.
    Fixed1x,         // Exact 1:1 logical pixels centered in the output window.
    Fixed2x,         // Exact 2x integer scaling centered/cropped as needed.
    Fixed3x          // Exact 3x integer scaling centered/cropped as needed.
};

/// Default VRAM budget targets for minimal pixel-art assets (estimated).
constexpr std::size_t kSoftVramBudgetBytes = 32ULL * 1024ULL * 1024ULL;
constexpr std::size_t kHardVramBudgetBytes = 64ULL * 1024ULL * 1024ULL;

} // namespace engine::graphics

#endif // ENGINE_GRAPHICS_TYPES_HPP
