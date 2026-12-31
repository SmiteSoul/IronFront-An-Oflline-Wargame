#ifndef ENGINE_GRAPHICS_TEXTURE_ATLAS_HPP
#define ENGINE_GRAPHICS_TEXTURE_ATLAS_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "engine/core/error.hpp"
#include "engine/graphics/types.hpp"

namespace engine::graphics {

class ResourceManager;

/// Simple shelf-packing texture atlas that combines multiple small pixel-art
/// sprites into a single GPU texture to minimize state switches.
///
/// The CPU packing buffer is freed as soon as finalize() uploads the atlas.
class TextureAtlas {
public:
    TextureAtlas() noexcept = default;

    /// Initializes the temporary CPU staging canvas (power-of-two sizes recommended).
    core::Error begin(int atlas_width, int atlas_height, int padding_px = 1) noexcept;

    /// Packs a sprite's RGBA32 pixel buffer into the atlas.
    /// Does not modify the GPU until finalize() is called.
    core::Error add_sprite(
        std::string_view key,
        const std::uint32_t* pixels_rgba32,
        int width,
        int height,
        int pivot_x = 0,
        int pivot_y = 0) noexcept;

    /// Uploads the packed atlas as one NEAREST-filtered texture and releases CPU staging RAM.
    core::Error finalize(ResourceManager& resources, std::string_view atlas_key) noexcept;

    /// Retrieves a packed SpriteRegion by sprite key. Returns invalid region if missing.
    SpriteRegion get_sprite(std::string_view key) const noexcept;

    TextureHandle texture_handle() const noexcept { return texture_handle_; }
    int width() const noexcept { return width_; }
    int height() const noexcept { return height_; }
    std::size_t sprite_count() const noexcept { return entries_.size(); }
    float utilization_percent() const noexcept;

private:
    struct Entry {
        std::string key;
        RectI rect = {};
        int pivot_x = 0;
        int pivot_y = 0;
    };

    int width_ = 0;
    int height_ = 0;
    int padding_ = 1;
    int cursor_x_ = 0;
    int cursor_y_ = 0;
    int shelf_height_ = 0;
    std::size_t used_pixels_ = 0;
    std::vector<std::uint32_t> staging_pixels_;
    std::vector<Entry> entries_;
    TextureHandle texture_handle_ = {};
};

} // namespace engine::graphics

#endif // ENGINE_GRAPHICS_TEXTURE_ATLAS_HPP
