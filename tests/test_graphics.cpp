#include "tests/test_harness.hpp"

#include "engine/graphics/camera2d.hpp"
#include "engine/graphics/types.hpp"

namespace engine::tests {

void test_graphics_camera_spritesheet_and_packing(TestContext& ctx) {
    // RGBA32 packing order: [R, G, B, A] in memory on little-endian systems.
    const std::uint32_t packed = graphics::pack_rgba32(graphics::Color{0x12, 0x34, 0x56, 0x78});
    CHECK_EQ(ctx, packed, static_cast<std::uint32_t>(0x78563412U));

    // Spritesheet slicing math.
    const graphics::Spritesheet sheet{
        graphics::TextureHandle{7},
        10,
        20,
        16,
        16,
        2,
        1
    };
    CHECK(ctx, sheet.is_valid());
    const graphics::SpriteRegion f0 = sheet.frame_at(0, 0);
    const graphics::SpriteRegion f1 = sheet.frame_at(1, 0);
    const graphics::SpriteRegion invalid = sheet.frame_at(2, 0);
    CHECK(ctx, f0.is_valid());
    CHECK_EQ(ctx, f0.src.x, 10);
    CHECK_EQ(ctx, f0.src.y, 20);
    CHECK_EQ(ctx, f1.src.x, 26);
    CHECK_EQ(ctx, f1.src.y, 20);
    CHECK(ctx, !invalid.is_valid());

    // Camera2D world/screen roundtrip and integer zoom culling.
    graphics::Camera2D cam;
    cam.set_viewport(640, 360);
    cam.set_position(320.0f, 180.0f);
    cam.set_zoom(1);

    int sx = 0, sy = 0;
    cam.world_to_screen(320.0f, 180.0f, sx, sy);
    CHECK_EQ(ctx, sx, 320);
    CHECK_EQ(ctx, sy, 180);

    float wx = 0.0f, wy = 0.0f;
    cam.screen_to_world(320, 180, wx, wy);
    CHECK_NEAR(ctx, wx, 320.0f, 0.001f);
    CHECK_NEAR(ctx, wy, 180.0f, 0.001f);

    CHECK(ctx, cam.is_visible(0.0f, 0.0f, 16.0f, 16.0f));
    CHECK(ctx, !cam.is_visible(-32.0f, 0.0f, 16.0f, 16.0f));
    CHECK(ctx, !cam.is_visible(640.0f, 0.0f, 16.0f, 16.0f));

    cam.set_zoom(2);
    const graphics::RectF view2x = cam.visible_world_rect();
    CHECK_NEAR(ctx, view2x.w, 320.0f, 0.001f);
    CHECK_NEAR(ctx, view2x.h, 180.0f, 0.001f);
    // At 2x zoom centered at (320, 180), world (0, 0) is now off-screen and must be culled.
    CHECK(ctx, !cam.is_visible(0.0f, 0.0f, 16.0f, 16.0f));
    CHECK(ctx, cam.is_visible(310.0f, 170.0f, 16.0f, 16.0f));

    // Clamping zoom bounds.
    cam.set_zoom(99);
    CHECK_EQ(ctx, cam.zoom(), 8);
    cam.set_zoom(0);
    CHECK_EQ(ctx, cam.zoom(), 1);
}

} // namespace engine::tests
