#include "engine/graphics/resource_manager.hpp"

#include <SDL.h>
#include <SDL_version.h>

#include "engine/logging/logger.hpp"

namespace engine::graphics {

namespace {

std::size_t estimate_rgba32_bytes(int width, int height) noexcept {
    if (width <= 0 || height <= 0) {
        return 0;
    }
    return static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4ULL;
}

void apply_nearest_sampling(SDL_Texture* texture) noexcept {
#if SDL_VERSION_ATLEAST(2, 0, 12)
    SDL_SetTextureScaleMode(texture, SDL_ScaleModeNearest);
#else
    (void)texture;
#endif
}

} // namespace

ResourceManager::~ResourceManager() noexcept {
    shutdown();
}

core::Error ResourceManager::initialize(
    SDL_Renderer* renderer,
    std::size_t soft_budget_bytes,
    std::size_t hard_budget_bytes) noexcept {
    if (renderer == nullptr) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Renderer is null");
    }
    renderer_ = renderer;
    soft_budget_bytes_ = (soft_budget_bytes > 0) ? soft_budget_bytes : kSoftVramBudgetBytes;
    hard_budget_bytes_ = (hard_budget_bytes >= soft_budget_bytes_) ? hard_budget_bytes : soft_budget_bytes_;
    initialized_ = true;

    // Ensure every created SDL_Texture uses NEAREST filtering (zero bilinear blur).
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    return core::Error::ok();
}

void ResourceManager::shutdown() noexcept {
    release_all();
    records_.clear();
    renderer_ = nullptr;
    initialized_ = false;
}

SDL_Texture* ResourceManager::create_nearest_texture(
    const void* pixels_rgba32,
    int width,
    int height,
    int pitch_bytes) noexcept {
    if (renderer_ == nullptr || pixels_rgba32 == nullptr || width <= 0 || height <= 0) {
        return nullptr;
    }

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    SDL_Texture* texture = SDL_CreateTexture(
        renderer_,
        SDL_PIXELFORMAT_RGBA32,
        SDL_TEXTUREACCESS_STATIC,
        width,
        height);
    if (texture == nullptr) {
        return nullptr;
    }

    apply_nearest_sampling(texture);
    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);

    if (SDL_UpdateTexture(texture, nullptr, pixels_rgba32, pitch_bytes) != 0) {
        SDL_DestroyTexture(texture);
        return nullptr;
    }

    return texture;
}

TextureHandle ResourceManager::insert_record(
    std::string_view key,
    SDL_Texture* native_texture,
    int width,
    int height) noexcept {
    const std::size_t bytes = estimate_rgba32_bytes(width, height);
    TextureRecord record = {};
    record.handle = TextureHandle{next_id_++};
    record.key.assign(key.data(), key.size());
    record.width = width;
    record.height = height;
    record.estimated_vram_bytes = bytes;
    record.ref_count = 1;
    record.native_texture = native_texture;

    records_.push_back(record);
    estimated_vram_bytes_ += bytes;
    ++active_texture_count_;

    if (estimated_vram_bytes_ > soft_budget_bytes_) {
        ENGINE_LOG_WARN("gfx",
                        "Estimated texture VRAM (%zu bytes) exceeds soft target (%zu bytes)",
                        estimated_vram_bytes_,
                        soft_budget_bytes_);
    }

    return record.handle;
}

core::Error ResourceManager::create_from_rgba32(
    std::string_view key,
    const std::uint32_t* pixels_rgba32,
    int width,
    int height,
    TextureHandle& out_handle) noexcept {
    out_handle = TextureHandle{};

    if (!initialized_) {
        return core::Error::make(core::ErrorCode::NotInitialized, "ResourceManager not initialized");
    }
    if (key.empty() || pixels_rgba32 == nullptr || width <= 0 || height <= 0) {
        ++load_failures_;
        return core::Error::make(core::ErrorCode::InvalidArgument, "Invalid texture parameters");
    }

    const TextureHandle existing = find_by_key(key);
    if (existing.is_valid()) {
        retain(existing);
        ++cache_hits_;
        out_handle = existing;
        return core::Error::ok();
    }

    const std::size_t bytes = estimate_rgba32_bytes(width, height);
    if (estimated_vram_bytes_ + bytes > hard_budget_bytes_) {
        ++load_failures_;
        ENGINE_LOG_ERROR("gfx", "Texture '%.*s' rejected: hard VRAM budget exceeded",
                         static_cast<int>(key.size()), key.data());
        return core::Error::make(core::ErrorCode::BudgetExceeded, "Hard VRAM budget exceeded");
    }

    SDL_Texture* native_texture = create_nearest_texture(
        pixels_rgba32,
        width,
        height,
        width * 4);
    if (native_texture == nullptr) {
        ++load_failures_;
        ENGINE_LOG_ERROR("gfx", "Failed to create SDL texture '%.*s': %s",
                         static_cast<int>(key.size()), key.data(), SDL_GetError());
        return core::Error::make(core::ErrorCode::PlatformFailure, "SDL_CreateTexture failed");
    }

    out_handle = insert_record(key, native_texture, width, height);
    return core::Error::ok();
}

core::Error ResourceManager::load_bmp(
    std::string_view key,
    const char* file_path,
    TextureHandle& out_handle) noexcept {
    out_handle = TextureHandle{};

    if (!initialized_) {
        return core::Error::make(core::ErrorCode::NotInitialized, "ResourceManager not initialized");
    }
    if (key.empty() || file_path == nullptr || file_path[0] == '\0') {
        ++load_failures_;
        return core::Error::make(core::ErrorCode::InvalidArgument, "Invalid BMP path or key");
    }

    const TextureHandle existing = find_by_key(key);
    if (existing.is_valid()) {
        retain(existing);
        ++cache_hits_;
        out_handle = existing;
        return core::Error::ok();
    }

    SDL_Surface* raw_surface = SDL_LoadBMP(file_path);
    if (raw_surface == nullptr) {
        ++load_failures_;
        ENGINE_LOG_ERROR("gfx", "SDL_LoadBMP failed for '%s': %s", file_path, SDL_GetError());
        return core::Error::make(core::ErrorCode::FileNotFound, "BMP load failed");
    }

    SDL_Surface* converted = SDL_ConvertSurfaceFormat(raw_surface, SDL_PIXELFORMAT_RGBA32, 0);
    SDL_FreeSurface(raw_surface);
    if (converted == nullptr) {
        ++load_failures_;
        return core::Error::make(core::ErrorCode::PlatformFailure, "BMP format conversion failed");
    }

    const std::size_t bytes = estimate_rgba32_bytes(converted->w, converted->h);
    if (estimated_vram_bytes_ + bytes > hard_budget_bytes_) {
        SDL_FreeSurface(converted);
        ++load_failures_;
        return core::Error::make(core::ErrorCode::BudgetExceeded, "Hard VRAM budget exceeded");
    }

    SDL_Texture* native_texture = create_nearest_texture(
        converted->pixels,
        converted->w,
        converted->h,
        converted->pitch);
    const int width = converted->w;
    const int height = converted->h;
    SDL_FreeSurface(converted);

    if (native_texture == nullptr) {
        ++load_failures_;
        return core::Error::make(core::ErrorCode::PlatformFailure, "SDL_CreateTexture failed for BMP");
    }

    out_handle = insert_record(key, native_texture, width, height);
    return core::Error::ok();
}

TextureHandle ResourceManager::find_by_key(std::string_view key) const noexcept {
    for (const TextureRecord& record : records_) {
        if (record.native_texture != nullptr && record.key == key) {
            return record.handle;
        }
    }
    return TextureHandle{};
}

bool ResourceManager::retain(TextureHandle handle) noexcept {
    if (!handle.is_valid()) {
        return false;
    }
    for (TextureRecord& record : records_) {
        if (record.handle == handle && record.native_texture != nullptr) {
            ++record.ref_count;
            return true;
        }
    }
    return false;
}

void ResourceManager::release(TextureHandle handle) noexcept {
    if (!handle.is_valid()) {
        return;
    }
    for (TextureRecord& record : records_) {
        if (record.handle == handle && record.native_texture != nullptr) {
            if (record.ref_count > 1) {
                --record.ref_count;
                return;
            }
            SDL_DestroyTexture(record.native_texture);
            record.native_texture = nullptr;
            record.ref_count = 0;
            if (record.estimated_vram_bytes <= estimated_vram_bytes_) {
                estimated_vram_bytes_ -= record.estimated_vram_bytes;
            } else {
                estimated_vram_bytes_ = 0;
            }
            if (active_texture_count_ > 0) {
                --active_texture_count_;
            }
            return;
        }
    }
}

void ResourceManager::release_all() noexcept {
    for (TextureRecord& record : records_) {
        if (record.native_texture != nullptr) {
            SDL_DestroyTexture(record.native_texture);
            record.native_texture = nullptr;
            record.ref_count = 0;
        }
    }
    estimated_vram_bytes_ = 0;
    active_texture_count_ = 0;
}

const TextureRecord* ResourceManager::get_record(TextureHandle handle) const noexcept {
    if (!handle.is_valid()) {
        return nullptr;
    }
    for (const TextureRecord& record : records_) {
        if (record.handle == handle && record.native_texture != nullptr) {
            return &record;
        }
    }
    return nullptr;
}

SDL_Texture* ResourceManager::get_native_texture(TextureHandle handle) const noexcept {
    const TextureRecord* record = get_record(handle);
    return (record != nullptr) ? record->native_texture : nullptr;
}

} // namespace engine::graphics
