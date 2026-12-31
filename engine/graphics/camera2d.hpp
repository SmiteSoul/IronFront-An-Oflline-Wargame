#ifndef ENGINE_GRAPHICS_CAMERA2D_HPP
#define ENGINE_GRAPHICS_CAMERA2D_HPP

#include "engine/graphics/types.hpp"

namespace engine::graphics {

/// Basic integer-zoom-friendly 2D orthographic camera for top-down pixel art.
/// Coordinates are expressed in logical pixels inside the internal render target.
class Camera2D {
public:
    Camera2D() noexcept = default;

    void set_viewport(int width, int height) noexcept;
    void set_position(float world_x, float world_y) noexcept;
    void move(float delta_x, float delta_y) noexcept;
    void set_zoom(int integer_zoom) noexcept;
    void clamp_to_bounds(float min_x, float min_y, float max_x, float max_y) noexcept;

    float x() const noexcept { return x_; }
    float y() const noexcept { return y_; }
    int viewport_width() const noexcept { return viewport_width_; }
    int viewport_height() const noexcept { return viewport_height_; }
    int zoom() const noexcept { return zoom_; }

    /// Converts a world-space point into integer internal-buffer pixel coordinates.
    void world_to_screen(float world_x, float world_y, int& out_screen_x, int& out_screen_y) const noexcept;

    /// Converts an internal-buffer pixel coordinate into world-space coordinates.
    void screen_to_world(int screen_x, int screen_y, float& out_world_x, float& out_world_y) const noexcept;

    /// Returns the currently visible world-space axis-aligned rectangle.
    RectF visible_world_rect() const noexcept;

    /// Returns true if a world-space rectangle intersects the camera viewport.
    bool is_visible(float world_x, float world_y, float world_w, float world_h) const noexcept;

private:
    float x_ = 0.0f; // Center of the camera in world space.
    float y_ = 0.0f;
    int viewport_width_ = 640;
    int viewport_height_ = 360;
    int zoom_ = 1;
};

} // namespace engine::graphics

#endif // ENGINE_GRAPHICS_CAMERA2D_HPP
