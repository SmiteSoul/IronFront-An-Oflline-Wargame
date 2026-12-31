#include "engine/graphics/texture_atlas.hpp"

#include <cstring>

#include "engine/graphics/resource_manager.hpp"

namespace engine::graphics {

core::Error TextureAtlas::begin(int atlas_width, int atlas_height, int padding_px) noexcept {
    if (atlas_width <= 0 || atlas_height <= 0 || atlas_width > 2048 || atlas_height > 2048) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Invalid atlas dimensions");
    }

    width_ = atlas_width;
    height_ = atlas_height;
    padding_ = (padding_px >= 0) ? padding_px : 0;
    cursor_x_ = padding_;
    cursor_y_ = padding_;
    shelf_height_ = 0;
    used_pixels_ = 0;
    texture_handle_ = TextureHandle{};
    entries_.clear();

    const std::size_t total_pixels =
        static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_);
    staging_pixels_.assign(total_pixels, 0U);
    return core::Error::ok();
}

core::Error TextureAtlas::add_sprite(
    std::string_view key,
    const std::uint32_t* pixels_rgba32,
    int width,
    int height,
    int pivot_x,
    int pivot_y) noexcept {
    if (staging_pixels_.empty()) {
        return core::Error::make(core::ErrorCode::InvalidState, "TextureAtlas::begin() not called");
    }
    if (key.empty() || pixels_rgba32 == nullptr || width <= 0 || height <= 0) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Invalid sprite pixels or key");
    }

    // Wrap to the next shelf row if this sprite does not fit horizontally.
    if (cursor_x_ + width + padding_ > width_) {
        cursor_x_ = padding_;
        cursor_y_ += shelf_height_ + padding_;
        shelf_height_ = 0;
    }

    if (cursor_x_ + width + padding_ > width_ || cursor_y_ + height + padding_ > height_) {
        return core::Error::make(core::ErrorCode::BudgetExceeded, "TextureAtlas is full");
    }

    for (int row = 0; row < height; ++row) {
        const std::size_t dst_offset =
            static_cast<std::size_t>(cursor_y_ + row) * static_cast<std::size_t>(width_) +
            static_cast<std::size_t>(cursor_x_);
        const std::size_t src_offset =
            static_cast<std::size_t>(row) * static_cast<std::size_t>(width);
        std::memcpy(&staging_pixels_[dst_offset], &pixels_rgba32[src_offset],
                    static_cast<std::size_t>(width) * sizeof(std::uint32_t));
    }

    Entry entry = {};
    entry.key.assign(key.data(), key.size());
    entry.rect = RectI{cursor_x_, cursor_y_, width, height};
    entry.pivot_x = pivot_x;
    entry.pivot_y = pivot_y;
    entries_.push_back(entry);

    cursor_x_ += width + padding_;
    if (height > shelf_height_) {
        shelf_height_ = height;
    }
    used_pixels_ += static_cast<std::size_t>(width) * static_cast<std::size_t>(height);

    return core::Error::ok();
}

core::Error TextureAtlas::finalize(ResourceManager& resources, std::string_view atlas_key) noexcept {
    if (staging_pixels_.empty()) {
        return core::Error::make(core::ErrorCode::InvalidState, "No staging pixels to finalize");
    }

    const core::Error err = resources.create_from_rgba32(
        atlas_key,
        staging_pixels_.data(),
        width_,
        height_,
        texture_handle_);
    if (err) {
        return err;
    }

    // Release temporary CPU staging buffer immediately after GPU upload.
    std::vector<std::uint32_t>().swap(staging_pixels_);
    return core::Error::ok();
}

SpriteRegion TextureAtlas::get_sprite(std::string_view key) const noexcept {
    if (!texture_handle_.is_valid()) {
        return SpriteRegion{};
    }
    for (const Entry& entry : entries_) {
        if (entry.key == key) {
            return SpriteRegion{texture_handle_, entry.rect, entry.pivot_x, entry.pivot_y};
        }
    }
    return SpriteRegion{};
}

float TextureAtlas::utilization_percent() const noexcept {
    const std::size_t total =
        static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_);
    if (total == 0) {
        return 0.0f;
    }
    return (static_cast<float>(used_pixels_) * 100.0f) / static_cast<float>(total);
}

} // namespace engine::graphics
