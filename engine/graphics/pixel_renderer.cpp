#include "engine/graphics/pixel_renderer.hpp"

#include <SDL.h>
#include <SDL_version.h>

#include <algorithm>
#include <cmath>

#include "engine/logging/logger.hpp"
#include "engine/platform/bitmap_font.hpp"

namespace engine::graphics {

namespace {

void force_nearest_texture(SDL_Texture* texture) noexcept {
#if SDL_VERSION_ATLEAST(2, 0, 12)
    SDL_SetTextureScaleMode(texture, SDL_ScaleModeNearest);
#else
    (void)texture;
#endif
}

} // namespace

const char* to_string(DisplayScaleMode mode) noexcept {
    switch (mode) {
        case DisplayScaleMode::AutoInteger: return "AUTO INT";
        case DisplayScaleMode::Fixed1x: return "1X";
        case DisplayScaleMode::Fixed2x: return "2X";
        case DisplayScaleMode::Fixed3x: return "3X";
        default: return "AUTO INT";
    }
}

PixelRenderer::~PixelRenderer() noexcept {
    shutdown();
}

core::Error PixelRenderer::initialize(const RendererConfig& config) noexcept {
    if (initialized_) {
        return core::Error::make(core::ErrorCode::AlreadyInitialized, "PixelRenderer already initialized");
    }
    if (config.internal_width <= 0 || config.internal_height <= 0 ||
        config.window_width <= 0 || config.window_height <= 0) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Invalid renderer dimensions");
    }

    // Must be set before renderer/texture creation so every driver picks NEAREST.
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) {
        return core::Error::make(core::ErrorCode::PlatformFailure, "SDL_Init failed");
    }

    window_ = SDL_CreateWindow(
        (config.title != nullptr) ? config.title : "Iron Front",
        SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED,
        config.window_width,
        config.window_height,
        SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE);
    if (window_ == nullptr) {
        SDL_Quit();
        return core::Error::make(core::ErrorCode::PlatformFailure, "SDL_CreateWindow failed");
    }

    Uint32 renderer_flags = SDL_RENDERER_ACCELERATED | SDL_RENDERER_TARGETTEXTURE;
    if (config.vsync) {
        renderer_flags |= SDL_RENDERER_PRESENTVSYNC;
    }

    renderer_ = SDL_CreateRenderer(window_, -1, renderer_flags);
    software_renderer_ = false;

    if (renderer_ == nullptr) {
        // Fallback suitable for Windows 7 SP1 systems lacking modern GPU drivers.
        renderer_ = SDL_CreateRenderer(
            window_,
            -1,
            SDL_RENDERER_SOFTWARE | SDL_RENDERER_TARGETTEXTURE);
        software_renderer_ = (renderer_ != nullptr);
    }

    if (renderer_ == nullptr) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
        SDL_Quit();
        return core::Error::make(core::ErrorCode::PlatformFailure, "SDL_CreateRenderer failed");
    }

    SDL_RendererInfo info = {};
    if (SDL_GetRendererInfo(renderer_, &info) == 0 && info.name != nullptr) {
        renderer_name_ = info.name;
    } else {
        renderer_name_ = software_renderer_ ? "software" : "unknown";
    }

    window_width_ = config.window_width;
    window_height_ = config.window_height;
    scale_mode_ = config.scale_mode;

    const core::Error res_err = resources_.initialize(renderer_);
    if (res_err) {
        shutdown();
        return res_err;
    }

    const core::Error target_err = create_render_target(config.internal_width, config.internal_height);
    if (target_err) {
        shutdown();
        return target_err;
    }

    initialized_ = true;
    return core::Error::ok();
}

void PixelRenderer::shutdown() noexcept {
    destroy_render_target();
    resources_.shutdown();

    if (renderer_ != nullptr) {
        SDL_DestroyRenderer(renderer_);
        renderer_ = nullptr;
    }
    if (window_ != nullptr) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }
    if (initialized_) {
        SDL_Quit();
    }

    initialized_ = false;
    color_valid_ = false;
    last_texture_ = TextureHandle{};
    renderer_name_ = "none";
    software_renderer_ = false;
}

core::Error PixelRenderer::create_render_target(int width, int height) noexcept {
    if (renderer_ == nullptr || width <= 0 || height <= 0) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Invalid internal resolution");
    }

    destroy_render_target();

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    internal_target_ = SDL_CreateTexture(
        renderer_,
        SDL_PIXELFORMAT_RGBA32,
        SDL_TEXTUREACCESS_TARGET,
        width,
        height);
    if (internal_target_ == nullptr) {
        ENGINE_LOG_ERROR("gfx", "Failed to create internal render target %dx%d: %s",
                         width, height, SDL_GetError());
        return core::Error::make(core::ErrorCode::PlatformFailure, "Render target creation failed");
    }

    force_nearest_texture(internal_target_);
    SDL_SetTextureBlendMode(internal_target_, SDL_BLENDMODE_NONE);

    internal_width_ = width;
    internal_height_ = height;
    render_target_vram_bytes_ =
        static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4ULL;
    return core::Error::ok();
}

void PixelRenderer::destroy_render_target() noexcept {
    if (internal_target_ != nullptr) {
        SDL_DestroyTexture(internal_target_);
        internal_target_ = nullptr;
    }
    render_target_vram_bytes_ = 0;
}

core::Error PixelRenderer::set_internal_resolution(int width, int height) noexcept {
    if (!initialized_) {
        return core::Error::make(core::ErrorCode::NotInitialized, "PixelRenderer not initialized");
    }
    if (width == internal_width_ && height == internal_height_ && internal_target_ != nullptr) {
        return core::Error::ok();
    }
    return create_render_target(width, height);
}

void PixelRenderer::set_scale_mode(DisplayScaleMode mode) noexcept {
    scale_mode_ = mode;
}

void PixelRenderer::on_window_resized(int new_width, int new_height) noexcept {
    if (new_width > 0 && new_height > 0) {
        window_width_ = new_width;
        window_height_ = new_height;
    }
}

int PixelRenderer::compute_display_scale() const noexcept {
    if (scale_mode_ == DisplayScaleMode::Fixed1x) {
        return 1;
    }
    if (scale_mode_ == DisplayScaleMode::Fixed2x) {
        return 2;
    }
    if (scale_mode_ == DisplayScaleMode::Fixed3x) {
        return 3;
    }

    // AutoInteger: pick the largest whole-number factor that fits inside the window.
    if (internal_width_ <= 0 || internal_height_ <= 0) {
        return 1;
    }
    const int scale_x = window_width_ / internal_width_;
    const int scale_y = window_height_ / internal_height_;
    const int best = std::min(scale_x, scale_y);
    return (best >= 1) ? best : 1;
}

RectI PixelRenderer::compute_destination_rect() const noexcept {
    const int scale = compute_display_scale();
    const int dst_w = internal_width_ * scale;
    const int dst_h = internal_height_ * scale;
    const int dst_x = (window_width_ - dst_w) / 2;
    const int dst_y = (window_height_ - dst_h) / 2;
    return RectI{dst_x, dst_y, dst_w, dst_h};
}

bool PixelRenderer::window_to_internal(
    int window_x,
    int window_y,
    int& out_x,
    int& out_y) const noexcept {
    const int scale = compute_display_scale();
    const RectI dst = compute_destination_rect();
    if (scale <= 0 || dst.w <= 0 || dst.h <= 0) {
        out_x = 0;
        out_y = 0;
        return false;
    }

    const int rel_x = window_x - dst.x;
    const int rel_y = window_y - dst.y;
    const bool inside = (rel_x >= 0 && rel_x < dst.w && rel_y >= 0 && rel_y < dst.h);

    out_x = rel_x / scale;
    out_y = rel_y / scale;
    if (out_x < 0) {
        out_x = 0;
    } else if (out_x >= internal_width_) {
        out_x = internal_width_ - 1;
    }
    if (out_y < 0) {
        out_y = 0;
    } else if (out_y >= internal_height_) {
        out_y = internal_height_ - 1;
    }
    return inside;
}

void PixelRenderer::set_draw_color_cached(Color color) noexcept {
    if (color_valid_ && cached_color_ == color) {
        return;
    }
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    cached_color_ = color;
    color_valid_ = true;
}

void PixelRenderer::note_texture_bind(TextureHandle handle) noexcept {
    if (last_texture_ != handle) {
        ++stats_.texture_switches;
        last_texture_ = handle;
    }
}

void PixelRenderer::begin_frame(Color clear_color) noexcept {
    if (!initialized_ || internal_target_ == nullptr) {
        return;
    }

    stats_ = RenderStats{};
    stats_.internal_width = internal_width_;
    stats_.internal_height = internal_height_;
    stats_.window_width = window_width_;
    stats_.window_height = window_height_;
    stats_.render_target_vram_bytes = render_target_vram_bytes_;
    stats_.texture_vram_bytes = resources_.estimated_vram_bytes();
    stats_.total_estimated_vram_bytes = render_target_vram_bytes_ + resources_.estimated_vram_bytes();
    last_texture_ = TextureHandle{};
    color_valid_ = false;

    SDL_SetRenderTarget(renderer_, internal_target_);
    set_draw_color_cached(clear_color);
    SDL_RenderClear(renderer_);
}

void PixelRenderer::end_frame(Color letterbox_color) noexcept {
    if (!initialized_ || internal_target_ == nullptr) {
        return;
    }

    SDL_SetRenderTarget(renderer_, nullptr);
    set_draw_color_cached(letterbox_color);
    SDL_RenderClear(renderer_);

    const RectI dst = compute_destination_rect();
    const SDL_Rect sdl_dst{dst.x, dst.y, dst.w, dst.h};
    SDL_RenderCopy(renderer_, internal_target_, nullptr, &sdl_dst);

    stats_.active_display_scale = compute_display_scale();
    stats_.dest_rect = dst;
    ++stats_.draw_calls;

    SDL_RenderPresent(renderer_);
}

void PixelRenderer::draw_pixel(int x, int y, Color color) noexcept {
    if (x < 0 || y < 0 || x >= internal_width_ || y >= internal_height_) {
        return;
    }
    set_draw_color_cached(color);
    SDL_RenderDrawPoint(renderer_, x, y);
    ++stats_.primitives_drawn;
    ++stats_.draw_calls;
}

void PixelRenderer::draw_line(int x1, int y1, int x2, int y2, Color color) noexcept {
    set_draw_color_cached(color);
    SDL_RenderDrawLine(renderer_, x1, y1, x2, y2);
    ++stats_.primitives_drawn;
    ++stats_.draw_calls;
}

void PixelRenderer::draw_rect(int x, int y, int w, int h, Color color) noexcept {
    if (w <= 0 || h <= 0) {
        return;
    }
    if (x + w <= 0 || y + h <= 0 || x >= internal_width_ || y >= internal_height_) {
        return;
    }
    const SDL_Rect rect{x, y, w, h};
    set_draw_color_cached(color);
    SDL_RenderDrawRect(renderer_, &rect);
    ++stats_.primitives_drawn;
    ++stats_.draw_calls;
}

void PixelRenderer::fill_rect(int x, int y, int w, int h, Color color) noexcept {
    if (w <= 0 || h <= 0) {
        return;
    }
    if (x + w <= 0 || y + h <= 0 || x >= internal_width_ || y >= internal_height_) {
        return;
    }
    const SDL_Rect rect{x, y, w, h};
    set_draw_color_cached(color);
    SDL_RenderFillRect(renderer_, &rect);
    ++stats_.primitives_drawn;
    ++stats_.draw_calls;
}

void PixelRenderer::draw_sprite(
    const SpriteRegion& sprite,
    int x,
    int y,
    int scale,
    bool flip_x) noexcept {
    if (!sprite.is_valid() || scale <= 0) {
        return;
    }

    const int dst_w = sprite.src.w * scale;
    const int dst_h = sprite.src.h * scale;
    const int dst_x = x - sprite.pivot_x * scale;
    const int dst_y = y - sprite.pivot_y * scale;

    if (dst_x + dst_w <= 0 || dst_y + dst_h <= 0 ||
        dst_x >= internal_width_ || dst_y >= internal_height_) {
        ++stats_.sprites_culled;
        return;
    }

    SDL_Texture* native = resources_.get_native_texture(sprite.texture);
    if (native == nullptr) {
        return;
    }

    note_texture_bind(sprite.texture);
    const SDL_Rect src{sprite.src.x, sprite.src.y, sprite.src.w, sprite.src.h};
    const SDL_Rect dst{dst_x, dst_y, dst_w, dst_h};

    if (flip_x) {
        SDL_RenderCopyEx(renderer_, native, &src, &dst, 0.0, nullptr, SDL_FLIP_HORIZONTAL);
    } else {
        SDL_RenderCopy(renderer_, native, &src, &dst);
    }

    ++stats_.sprites_drawn;
    ++stats_.draw_calls;
}

void PixelRenderer::draw_text(int x, int y, const char* text, Color color, int scale) noexcept {
    if (text == nullptr || scale <= 0) {
        return;
    }

    set_draw_color_cached(color);
    int cursor_x = x;
    int cursor_y = y;

    for (std::size_t i = 0; text[i] != '\0'; ++i) {
        const char ch = text[i];
        if (ch == '\n') {
            cursor_x = x;
            cursor_y += (platform::kBitmapFontHeight + 2) * scale;
            continue;
        }

        const std::uint8_t* glyph = platform::get_glyph_5x7(ch);
        for (int row = 0; row < platform::kBitmapFontHeight; ++row) {
            const std::uint8_t bits = glyph[row];
            for (int col = 0; col < platform::kBitmapFontWidth; ++col) {
                if ((bits & (1U << (4 - col))) != 0) {
                    const SDL_Rect px{
                        cursor_x + col * scale,
                        cursor_y + row * scale,
                        scale,
                        scale
                    };
                    SDL_RenderFillRect(renderer_, &px);
                }
            }
        }
        cursor_x += (platform::kBitmapFontWidth + 1) * scale;
    }
    ++stats_.primitives_drawn;
    ++stats_.draw_calls;
}

void PixelRenderer::draw_world_line(
    const Camera2D& camera,
    float x1,
    float y1,
    float x2,
    float y2,
    Color color) noexcept {
    int sx1 = 0, sy1 = 0, sx2 = 0, sy2 = 0;
    camera.world_to_screen(x1, y1, sx1, sy1);
    camera.world_to_screen(x2, y2, sx2, sy2);
    draw_line(sx1, sy1, sx2, sy2, color);
}

void PixelRenderer::draw_world_rect(
    const Camera2D& camera,
    float x,
    float y,
    float w,
    float h,
    Color color) noexcept {
    if (!camera.is_visible(x, y, w, h)) {
        return;
    }
    int sx = 0, sy = 0;
    camera.world_to_screen(x, y, sx, sy);
    const int sw = static_cast<int>(std::floor(w * static_cast<float>(camera.zoom()) + 0.5f));
    const int sh = static_cast<int>(std::floor(h * static_cast<float>(camera.zoom()) + 0.5f));
    draw_rect(sx, sy, sw, sh, color);
}

void PixelRenderer::fill_world_rect(
    const Camera2D& camera,
    float x,
    float y,
    float w,
    float h,
    Color color) noexcept {
    if (!camera.is_visible(x, y, w, h)) {
        return;
    }
    int sx = 0, sy = 0;
    camera.world_to_screen(x, y, sx, sy);
    const int sw = static_cast<int>(std::floor(w * static_cast<float>(camera.zoom()) + 0.5f));
    const int sh = static_cast<int>(std::floor(h * static_cast<float>(camera.zoom()) + 0.5f));
    fill_rect(sx, sy, sw, sh, color);
}

void PixelRenderer::draw_world_sprite(
    const SpriteRegion& sprite,
    const Camera2D& camera,
    float world_x,
    float world_y,
    bool flip_x) noexcept {
    if (!sprite.is_valid()) {
        return;
    }

    const float origin_x = world_x - static_cast<float>(sprite.pivot_x);
    const float origin_y = world_y - static_cast<float>(sprite.pivot_y);
    const float world_w = static_cast<float>(sprite.src.w);
    const float world_h = static_cast<float>(sprite.src.h);

    if (!camera.is_visible(origin_x, origin_y, world_w, world_h)) {
        ++stats_.sprites_culled;
        return;
    }

    int sx = 0;
    int sy = 0;
    camera.world_to_screen(world_x, world_y, sx, sy);
    draw_sprite(sprite, sx, sy, camera.zoom(), flip_x);
}

void PixelRenderer::draw_spritesheet_frame(
    const Spritesheet& sheet,
    int col,
    int row,
    const Camera2D& camera,
    float world_x,
    float world_y,
    bool flip_x) noexcept {
    const SpriteRegion region = sheet.frame_at(col, row);
    if (!region.is_valid()) {
        return;
    }
    draw_world_sprite(region, camera, world_x, world_y, flip_x);
}

} // namespace engine::graphics
