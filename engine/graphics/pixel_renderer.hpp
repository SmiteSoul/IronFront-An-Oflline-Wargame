#ifndef ENGINE_GRAPHICS_PIXEL_RENDERER_HPP
#define ENGINE_GRAPHICS_PIXEL_RENDERER_HPP

#include <cstddef>
#include <cstdint>

#include "engine/core/error.hpp"
#include "engine/graphics/camera2d.hpp"
#include "engine/graphics/resource_manager.hpp"
#include "engine/graphics/types.hpp"

struct SDL_Window;
struct SDL_Renderer;
struct SDL_Texture;

namespace engine::graphics {

/// Configuration for the minimalist 2D pixel-art renderer.
struct RendererConfig {
    /// Internal logical pixel resolution (default 640x360, 16:9).
    int internal_width = 640;
    int internal_height = 360;
    /// Output window size (defaults to exact 2x integer multiple: 1280x720).
    int window_width = 1280;
    int window_height = 720;
    /// Initial integer display scaling strategy.
    DisplayScaleMode scale_mode = DisplayScaleMode::AutoInteger;
    /// Enable VSync when supported by the backend.
    bool vsync = true;
    /// Window title (ignored on browser canvas).
    const char* title = "Iron Front - Pixel Art Renderer";
};

/// Per-frame rendering diagnostics and conservative VRAM estimates.
struct RenderStats {
    std::uint32_t draw_calls = 0;
    std::uint32_t sprites_drawn = 0;
    std::uint32_t sprites_culled = 0;
    std::uint32_t primitives_drawn = 0;
    std::uint32_t texture_switches = 0;
    int internal_width = 0;
    int internal_height = 0;
    int window_width = 0;
    int window_height = 0;
    int active_display_scale = 1;
    RectI dest_rect = {};
    std::size_t render_target_vram_bytes = 0;
    std::size_t texture_vram_bytes = 0;
    std::size_t total_estimated_vram_bytes = 0;
};

/// Minimalist C++17 / SDL2 2D pixel-art renderer.
///
/// Renders everything into a fixed low-resolution internal target (default 640x360)
/// and blits it to the output window using strictly NEAREST sampling and integer
/// scaling whenever possible. Identical code path runs on Emscripten WASM and
/// native Windows x86 (32-bit, Windows 7 SP1).
class PixelRenderer {
public:
    PixelRenderer() noexcept = default;
    ~PixelRenderer() noexcept;

    PixelRenderer(const PixelRenderer&) = delete;
    PixelRenderer& operator=(const PixelRenderer&) = delete;

    core::Error initialize(const RendererConfig& config) noexcept;
    void shutdown() noexcept;

    bool is_initialized() const noexcept { return initialized_; }
    const char* renderer_name() const noexcept { return renderer_name_; }
    bool is_software_renderer() const noexcept { return software_renderer_; }

    /// Access to the texture resource manager bound to this renderer.
    ResourceManager& resources() noexcept { return resources_; }
    const ResourceManager& resources() const noexcept { return resources_; }

    /// Updates internal logical resolution and recreates the offscreen target.
    core::Error set_internal_resolution(int width, int height) noexcept;

    /// Changes the integer display scaling mode without recreating textures.
    void set_scale_mode(DisplayScaleMode mode) noexcept;
    DisplayScaleMode scale_mode() const noexcept { return scale_mode_; }
    int compute_display_scale() const noexcept;
    RectI compute_destination_rect() const noexcept;

    /// Notifies the renderer of an output window resize event.
    void on_window_resized(int new_width, int new_height) noexcept;

    /// Maps an output window coordinate to internal logical pixel space.
    /// Returns true if the point lies inside the active scaled pixel viewport.
    bool window_to_internal(int window_x, int window_y, int& out_x, int& out_y) const noexcept;

    /// Begins a frame targeting the internal pixel buffer and clears it.
    void begin_frame(Color clear_color) noexcept;

    /// Blits the internal pixel buffer to the window with NEAREST integer scaling.
    void end_frame(Color letterbox_color) noexcept;

    // ---- Screen-space drawing (internal pixel coordinates) ----
    void draw_pixel(int x, int y, Color color) noexcept;
    void draw_line(int x1, int y1, int x2, int y2, Color color) noexcept;
    void draw_rect(int x, int y, int w, int h, Color color) noexcept;
    void fill_rect(int x, int y, int w, int h, Color color) noexcept;
    void draw_sprite(const SpriteRegion& sprite, int x, int y, int scale = 1, bool flip_x = false) noexcept;
    void draw_text(int x, int y, const char* text, Color color, int scale = 1) noexcept;

    // ---- World-space drawing with automatic off-screen culling ----
    void draw_world_line(const Camera2D& camera, float x1, float y1, float x2, float y2, Color color) noexcept;
    void draw_world_rect(const Camera2D& camera, float x, float y, float w, float h, Color color) noexcept;
    void fill_world_rect(const Camera2D& camera, float x, float y, float w, float h, Color color) noexcept;
    void draw_world_sprite(
        const SpriteRegion& sprite,
        const Camera2D& camera,
        float world_x,
        float world_y,
        bool flip_x = false) noexcept;
    void draw_spritesheet_frame(
        const Spritesheet& sheet,
        int col,
        int row,
        const Camera2D& camera,
        float world_x,
        float world_y,
        bool flip_x = false) noexcept;

    int internal_width() const noexcept { return internal_width_; }
    int internal_height() const noexcept { return internal_height_; }
    int window_width() const noexcept { return window_width_; }
    int window_height() const noexcept { return window_height_; }
    const RenderStats& last_stats() const noexcept { return stats_; }

    /// Polls SDL2 window resize events and helper queries without exposing SDL headers.
    SDL_Window* native_window() const noexcept { return window_; }
    SDL_Renderer* native_renderer() const noexcept { return renderer_; }

private:
    core::Error create_render_target(int width, int height) noexcept;
    void destroy_render_target() noexcept;
    void set_draw_color_cached(Color color) noexcept;
    void note_texture_bind(TextureHandle handle) noexcept;

    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    SDL_Texture* internal_target_ = nullptr;
    ResourceManager resources_;

    int internal_width_ = 640;
    int internal_height_ = 360;
    int window_width_ = 1280;
    int window_height_ = 720;
    DisplayScaleMode scale_mode_ = DisplayScaleMode::AutoInteger;

    Color cached_color_ = {0, 0, 0, 0};
    bool color_valid_ = false;
    TextureHandle last_texture_ = {};

    std::size_t render_target_vram_bytes_ = 0;
    const char* renderer_name_ = "none";
    bool software_renderer_ = false;
    bool initialized_ = false;
    RenderStats stats_ = {};
};

const char* to_string(DisplayScaleMode mode) noexcept;

} // namespace engine::graphics

#endif // ENGINE_GRAPHICS_PIXEL_RENDERER_HPP
