#ifndef ENGINE_GRAPHICS_TEST_SPRITES_HPP
#define ENGINE_GRAPHICS_TEST_SPRITES_HPP

#include "engine/core/error.hpp"
#include "engine/graphics/texture_atlas.hpp"
#include "engine/graphics/types.hpp"

namespace engine::graphics {

class ResourceManager;

/// Temporary test-only pixel-art asset set packed into a single 128x128 atlas.
/// These sprites exist solely to validate the rendering pipeline and are NOT
/// final game content.
struct TestSpriteSet {
    TextureAtlas atlas;
    Spritesheet terrain_sheet; // 2x1 strip (grass_a, grass_b) demonstrating spritesheet slicing.
    SpriteRegion tile_grass_a;
    SpriteRegion tile_grass_b;
    SpriteRegion tile_dirt;
    SpriteRegion tile_stone;
    SpriteRegion tree_a;
    SpriteRegion tree_b;
    SpriteRegion structure;
    SpriteRegion vehicle;
    SpriteRegion flag;
};

/// Builds the limited-palette early-20th-century top-down test sprites and uploads
/// them into ResourceManager as a single packed NEAREST-filtered TextureAtlas.
core::Error build_test_sprite_set(ResourceManager& resources, TestSpriteSet& out_set) noexcept;

} // namespace engine::graphics

#endif // ENGINE_GRAPHICS_TEST_SPRITES_HPP
