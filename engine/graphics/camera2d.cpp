#include "engine/graphics/camera2d.hpp"

#include <cmath>

namespace engine::graphics {

void Camera2D::set_viewport(int width, int height) noexcept {
    viewport_width_ = (width > 0) ? width : 1;
    viewport_height_ = (height > 0) ? height : 1;
}

void Camera2D::set_position(float world_x, float world_y) noexcept {
    if (std::isfinite(world_x) && std::isfinite(world_y)) {
        x_ = world_x;
        y_ = world_y;
    }
}

void Camera2D::move(float delta_x, float delta_y) noexcept {
    if (std::isfinite(delta_x) && std::isfinite(delta_y)) {
        x_ += delta_x;
        y_ += delta_y;
    }
}

void Camera2D::set_zoom(int integer_zoom) noexcept {
    if (integer_zoom < 1) {
        zoom_ = 1;
    } else if (integer_zoom > 14) {
        zoom_ = 14;
    } else {
        zoom_ = integer_zoom;
    }
}

void Camera2D::clamp_to_bounds(float min_x, float min_y, float max_x, float max_y) noexcept {
    if (!std::isfinite(x_)) x_ = (min_x + max_x) * 0.5f;
    if (!std::isfinite(y_)) y_ = (min_y + max_y) * 0.5f;
    if (x_ < min_x) {
        x_ = min_x;
    } else if (x_ > max_x) {
        x_ = max_x;
    }
    if (y_ < min_y) {
        y_ = min_y;
    } else if (y_ > max_y) {
        y_ = max_y;
    }
}

void Camera2D::world_to_screen(
    float world_x,
    float world_y,
    int& out_screen_x,
    int& out_screen_y) const noexcept {
    // Round camera center to whole pixels so sprites never shimmer between sub-pixels.
    const float snapped_cam_x = std::floor(x_ + 0.5f);
    const float snapped_cam_y = std::floor(y_ + 0.5f);
    const float half_w = static_cast<float>(viewport_width_) * 0.5f;
    const float half_h = static_cast<float>(viewport_height_) * 0.5f;
    const float z = static_cast<float>(zoom_);

    const float sx = half_w + (world_x - snapped_cam_x) * z;
    const float sy = half_h + (world_y - snapped_cam_y) * z;
    out_screen_x = static_cast<int>(std::floor(sx + 0.5f));
    out_screen_y = static_cast<int>(std::floor(sy + 0.5f));
}

void Camera2D::screen_to_world(
    int screen_x,
    int screen_y,
    float& out_world_x,
    float& out_world_y) const noexcept {
    const float snapped_cam_x = std::floor(x_ + 0.5f);
    const float snapped_cam_y = std::floor(y_ + 0.5f);
    const float half_w = static_cast<float>(viewport_width_) * 0.5f;
    const float half_h = static_cast<float>(viewport_height_) * 0.5f;
    const float z = static_cast<float>(zoom_);

    out_world_x = snapped_cam_x + (static_cast<float>(screen_x) - half_w) / z;
    out_world_y = snapped_cam_y + (static_cast<float>(screen_y) - half_h) / z;
}

RectF Camera2D::visible_world_rect() const noexcept {
    const float snapped_cam_x = std::floor(x_ + 0.5f);
    const float snapped_cam_y = std::floor(y_ + 0.5f);
    const float view_w = static_cast<float>(viewport_width_) / static_cast<float>(zoom_);
    const float view_h = static_cast<float>(viewport_height_) / static_cast<float>(zoom_);
    return RectF{
        snapped_cam_x - view_w * 0.5f,
        snapped_cam_y - view_h * 0.5f,
        view_w,
        view_h
    };
}

bool Camera2D::is_visible(float world_x, float world_y, float world_w, float world_h) const noexcept {
    if (world_w <= 0.0f || world_h <= 0.0f) {
        return false;
    }
    const RectF view = visible_world_rect();
    const bool outside_x = (world_x + world_w) <= view.x || world_x >= (view.x + view.w);
    const bool outside_y = (world_y + world_h) <= view.y || world_y >= (view.y + view.h);
    return !(outside_x || outside_y);
}

} // namespace engine::graphics
