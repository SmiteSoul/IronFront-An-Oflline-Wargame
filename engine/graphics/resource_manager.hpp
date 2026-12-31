#ifndef ENGINE_GRAPHICS_RESOURCE_MANAGER_HPP
#define ENGINE_GRAPHICS_RESOURCE_MANAGER_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "engine/core/error.hpp"
#include "engine/graphics/types.hpp"

struct SDL_Renderer;
struct SDL_Texture;

namespace engine::graphics {

/// Metadata record for a GPU texture managed by ResourceManager.
struct TextureRecord {
    TextureHandle handle = {};
    std::string key;
    int width = 0;
    int height = 0;
    std::size_t estimated_vram_bytes = 0;
    std::uint32_t ref_count = 0;
    SDL_Texture* native_texture = nullptr;
};

/// Minimal texture registry and cache enforcing deduplication, NEAREST filtering,
/// reference-counted release, and estimated VRAM budget tracking.
///
/// NOTE: Neither SDL2 nor WebGL exposes exact driver VRAM consumption portably.
/// All memory figures reported here are conservative uncompressed RGBA32 estimates
/// (width * height * 4 bytes per texture).
class ResourceManager {
public:
    ResourceManager() noexcept = default;
    ~ResourceManager() noexcept;

    ResourceManager(const ResourceManager&) = delete;
    ResourceManager& operator=(const ResourceManager&) = delete;

    core::Error initialize(
        SDL_Renderer* renderer,
        std::size_t soft_budget_bytes = kSoftVramBudgetBytes,
        std::size_t hard_budget_bytes = kHardVramBudgetBytes) noexcept;

    void shutdown() noexcept;

    /// Uploads an RGBA32 pixel buffer (4 bytes per pixel, tightly packed rows).
    /// Reuses and increments ref_count if `key` is already registered.
    core::Error create_from_rgba32(
        std::string_view key,
        const std::uint32_t* pixels_rgba32,
        int width,
        int height,
        TextureHandle& out_handle) noexcept;

    /// Loads a BMP image using SDL2's built-in loader (no SDL_image dependency).
    /// Converts pixels to RGBA32 and deduplicates by `key`.
    core::Error load_bmp(
        std::string_view key,
        const char* file_path,
        TextureHandle& out_handle) noexcept;

    /// Looks up an already-registered texture by key without modifying ref_count.
    TextureHandle find_by_key(std::string_view key) const noexcept;

    /// Increments the reference count for a valid texture handle.
    bool retain(TextureHandle handle) noexcept;

    /// Decrements reference count and destroys the underlying SDL_Texture at 0.
    void release(TextureHandle handle) noexcept;

    /// Destroys all registered textures immediately.
    void release_all() noexcept;

    /// Returns metadata for `handle`, or nullptr if invalid/released.
    const TextureRecord* get_record(TextureHandle handle) const noexcept;

    /// Returns the native SDL_Texture pointer for rendering, or nullptr.
    SDL_Texture* get_native_texture(TextureHandle handle) const noexcept;

    std::size_t estimated_vram_bytes() const noexcept { return estimated_vram_bytes_; }
    std::size_t soft_budget_bytes() const noexcept { return soft_budget_bytes_; }
    std::size_t hard_budget_bytes() const noexcept { return hard_budget_bytes_; }
    bool is_within_soft_budget() const noexcept { return estimated_vram_bytes_ <= soft_budget_bytes_; }
    bool is_within_hard_budget() const noexcept { return estimated_vram_bytes_ <= hard_budget_bytes_; }
    std::size_t active_texture_count() const noexcept { return active_texture_count_; }
    std::uint64_t cache_hits() const noexcept { return cache_hits_; }
    std::uint64_t load_failures() const noexcept { return load_failures_; }

private:
    SDL_Texture* create_nearest_texture(
        const void* pixels_rgba32,
        int width,
        int height,
        int pitch_bytes) noexcept;

    TextureHandle insert_record(
        std::string_view key,
        SDL_Texture* native_texture,
        int width,
        int height) noexcept;

    SDL_Renderer* renderer_ = nullptr;
    std::vector<TextureRecord> records_;
    std::uint32_t next_id_ = 1;
    std::size_t estimated_vram_bytes_ = 0;
    std::size_t soft_budget_bytes_ = kSoftVramBudgetBytes;
    std::size_t hard_budget_bytes_ = kHardVramBudgetBytes;
    std::size_t active_texture_count_ = 0;
    std::uint64_t cache_hits_ = 0;
    std::uint64_t load_failures_ = 0;
    bool initialized_ = false;
};

} // namespace engine::graphics

#endif // ENGINE_GRAPHICS_RESOURCE_MANAGER_HPP
