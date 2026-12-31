#include "engine/platform/sdl_display.hpp"

#include <SDL.h>

#include <cstdio>
#include <cstring>

#include "engine/platform/bitmap_font.hpp"

namespace engine::platform {

SdlDisplay::~SdlDisplay() noexcept {
    shutdown();
}

core::Error SdlDisplay::initialize(const char* title, int width, int height) noexcept {
    if (initialized_) {
        return core::Error::make(core::ErrorCode::AlreadyInitialized, "SdlDisplay already initialized");
    }
    if (width <= 0 || height <= 0) {
        return core::Error::make(core::ErrorCode::InvalidArgument, "Invalid window dimensions");
    }

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) {
        return core::Error::make(core::ErrorCode::PlatformFailure, "SDL_Init failed");
    }

    window_ = SDL_CreateWindow(
        (title != nullptr) ? title : "Engine",
        SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED,
        width,
        height,
        SDL_WINDOW_SHOWN);
    if (window_ == nullptr) {
        SDL_Quit();
        return core::Error::make(core::ErrorCode::PlatformFailure, "SDL_CreateWindow failed");
    }

    // Prefer accelerated renderer with VSync; fall back to software renderer so
    // Windows 7 SP1 hardware without a modern GPU can still render safely.
    renderer_ = SDL_CreateRenderer(
        window_,
        -1,
        SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    software_renderer_ = false;

    if (renderer_ == nullptr) {
        renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_SOFTWARE);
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

    SDL_RenderSetLogicalSize(renderer_, width, height);
    width_ = width;
    height_ = height;
    initialized_ = true;
    return core::Error::ok();
}

void SdlDisplay::shutdown() noexcept {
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
        initialized_ = false;
    }
    width_ = 0;
    height_ = 0;
    renderer_name_ = "none";
    software_renderer_ = false;
}

void SdlDisplay::poll_events(InputState& input) noexcept {
    input.mouse_clicked_this_frame = false;
    input.reset_pressed = false;

    SDL_Event event = {};
    while (SDL_PollEvent(&event) != 0) {
        switch (event.type) {
            case SDL_QUIT:
                input.quit_requested = true;
                break;

            case SDL_KEYDOWN: {
                const SDL_Keycode key = event.key.keysym.sym;
                const char* name = SDL_GetKeyName(key);
                if (name != nullptr && name[0] != '\0') {
                    std::snprintf(input.last_key_name, sizeof(input.last_key_name), "%s", name);
                }
                if (key == SDLK_LEFT || key == SDLK_a) {
                    input.move_left = true;
                } else if (key == SDLK_RIGHT || key == SDLK_d) {
                    input.move_right = true;
                } else if (key == SDLK_UP || key == SDLK_w) {
                    input.move_up = true;
                } else if (key == SDLK_DOWN || key == SDLK_s) {
                    input.move_down = true;
                } else if (key == SDLK_r || key == SDLK_SPACE) {
                    input.reset_pressed = true;
                } else if (key == SDLK_ESCAPE) {
#if !defined(__EMSCRIPTEN__)
                    input.quit_requested = true;
#else
                    input.reset_pressed = true;
#endif
                }
                break;
            }

            case SDL_KEYUP: {
                const SDL_Keycode key = event.key.keysym.sym;
                if (key == SDLK_LEFT || key == SDLK_a) {
                    input.move_left = false;
                } else if (key == SDLK_RIGHT || key == SDLK_d) {
                    input.move_right = false;
                } else if (key == SDLK_UP || key == SDLK_w) {
                    input.move_up = false;
                } else if (key == SDLK_DOWN || key == SDLK_s) {
                    input.move_down = false;
                }
                break;
            }

            case SDL_MOUSEMOTION:
                input.mouse_x = event.motion.x;
                input.mouse_y = event.motion.y;
                break;

            case SDL_MOUSEBUTTONDOWN:
                if (event.button.button == SDL_BUTTON_LEFT) {
                    input.mouse_down = true;
                    input.mouse_clicked_this_frame = true;
                    input.mouse_x = event.button.x;
                    input.mouse_y = event.button.y;
                    input.last_click_x = event.button.x;
                    input.last_click_y = event.button.y;
                    ++input.click_count;
                }
                break;

            case SDL_MOUSEBUTTONUP:
                if (event.button.button == SDL_BUTTON_LEFT) {
                    input.mouse_down = false;
                }
                break;

            default:
                break;
        }
    }
}

void SdlDisplay::clear(Color color) noexcept {
    if (renderer_ == nullptr) {
        return;
    }
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    SDL_RenderClear(renderer_);
}

void SdlDisplay::fill_rect(int x, int y, int w, int h, Color color) noexcept {
    if (renderer_ == nullptr) {
        return;
    }
    const SDL_Rect rect{x, y, w, h};
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    SDL_RenderFillRect(renderer_, &rect);
}

void SdlDisplay::draw_rect(int x, int y, int w, int h, Color color) noexcept {
    if (renderer_ == nullptr) {
        return;
    }
    const SDL_Rect rect{x, y, w, h};
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    SDL_RenderDrawRect(renderer_, &rect);
}

void SdlDisplay::draw_line(int x1, int y1, int x2, int y2, Color color) noexcept {
    if (renderer_ == nullptr) {
        return;
    }
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    SDL_RenderDrawLine(renderer_, x1, y1, x2, y2);
}

void SdlDisplay::draw_text(int x, int y, const char* text, Color color, int scale) noexcept {
    if (renderer_ == nullptr || text == nullptr || scale <= 0) {
        return;
    }

    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    int cursor_x = x;
    int cursor_y = y;

    for (std::size_t i = 0; text[i] != '\0'; ++i) {
        const char ch = text[i];
        if (ch == '\n') {
            cursor_x = x;
            cursor_y += (kBitmapFontHeight + 2) * scale;
            continue;
        }

        const std::uint8_t* glyph = get_glyph_5x7(ch);
        for (int row = 0; row < kBitmapFontHeight; ++row) {
            const std::uint8_t bits = glyph[row];
            for (int col = 0; col < kBitmapFontWidth; ++col) {
                if ((bits & (1U << (4 - col))) != 0) {
                    const SDL_Rect pixel{
                        cursor_x + col * scale,
                        cursor_y + row * scale,
                        scale,
                        scale
                    };
                    SDL_RenderFillRect(renderer_, &pixel);
                }
            }
        }

        cursor_x += (kBitmapFontWidth + 1) * scale;
    }
}

void SdlDisplay::present() noexcept {
    if (renderer_ == nullptr) {
        return;
    }
    SDL_RenderPresent(renderer_);
}

} // namespace engine::platform
