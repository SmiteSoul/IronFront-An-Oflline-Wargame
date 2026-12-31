#ifndef ENGINE_PLATFORM_SDL_DISPLAY_HPP
#define ENGINE_PLATFORM_SDL_DISPLAY_HPP

#include <cstdint>

#include "engine/core/error.hpp"

struct SDL_Window;
struct SDL_Renderer;

namespace engine::platform {

/// Lightweight RGBA color value without leaking SDL headers.
struct Color {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 255;
};

/// Minimal input state snapshot updated exclusively from SDL events in C++.
struct InputState {
    bool quit_requested = false;
    bool move_left = false;
    bool move_right = false;
    bool move_up = false;
    bool move_down = false;
    bool reset_pressed = false;
    bool mouse_down = false;
    bool mouse_clicked_this_frame = false;
    int mouse_x = 0;
    int mouse_y = 0;
    int last_click_x = 0;
    int last_click_y = 0;
    std::uint32_t click_count = 0;
    char last_key_name[32] = "NONE";
};

/// Thin SDL2 2D window, renderer, and input wrapper usable identically on
/// Emscripten WebAssembly and native Windows x86 (32-bit, Windows 7 SP1).
class SdlDisplay {
public:
    SdlDisplay() noexcept = default;
    ~SdlDisplay() noexcept;

    SdlDisplay(const SdlDisplay&) = delete;
    SdlDisplay& operator=(const SdlDisplay&) = delete;

    core::Error initialize(const char* title, int width, int height) noexcept;
    void shutdown() noexcept;

    bool is_initialized() const noexcept { return initialized_; }
    int width() const noexcept { return width_; }
    int height() const noexcept { return height_; }
    const char* renderer_name() const noexcept { return renderer_name_; }
    bool is_software_renderer() const noexcept { return software_renderer_; }

    void poll_events(InputState& input) noexcept;

    void clear(Color color) noexcept;
    void fill_rect(int x, int y, int w, int h, Color color) noexcept;
    void draw_rect(int x, int y, int w, int h, Color color) noexcept;
    void draw_line(int x1, int y1, int x2, int y2, Color color) noexcept;
    void draw_text(int x, int y, const char* text, Color color, int scale = 2) noexcept;
    void present() noexcept;

private:
    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    int width_ = 0;
    int height_ = 0;
    const char* renderer_name_ = "none";
    bool software_renderer_ = false;
    bool initialized_ = false;
};

} // namespace engine::platform

#endif // ENGINE_PLATFORM_SDL_DISPLAY_HPP
