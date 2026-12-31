#include "engine/graphics/test_sprites.hpp"

#include <cstdint>
#include <vector>

namespace engine::graphics {
namespace {

// Strictly limited 16-color early-20th-century military chart palette.
Color palette_lookup(char ch) noexcept {
    switch (ch) {
        case '.': return Color{0, 0, 0, 0};         // Transparent
        case 'k': return Color{24, 28, 26, 255};    // Dark ink outline
        case 'g': return Color{82, 95, 65, 255};    // Muted grass base
        case 'G': return Color{96, 110, 76, 255};   // Grass highlight
        case 'd': return Color{66, 77, 52, 255};    // Grass shadow / tuft
        case 't': return Color{54, 70, 44, 255};    // Tree canopy dark
        case 'T': return Color{72, 92, 56, 255};    // Tree canopy mid
        case 'l': return Color{92, 114, 69, 255};   // Tree canopy light
        case 'e': return Color{122, 107, 81, 255};  // Packed earth road
        case 'E': return Color{138, 122, 94, 255};  // Earth highlight
        case 's': return Color{102, 89, 68, 255};   // Earth shadow / rut
        case 'c': return Color{138, 139, 128, 255}; // Field concrete mid
        case 'C': return Color{164, 165, 153, 255}; // Field concrete light
        case 'b': return Color{104, 106, 97, 255};  // Field concrete shadow
        case 'h': return Color{86, 102, 68, 255};   // Vehicle olive hull
        case 'H': return Color{108, 124, 86, 255};  // Vehicle olive highlight
        case 'u': return Color{60, 72, 48, 255};    // Vehicle dark olive
        case 'm': return Color{44, 48, 43, 255};    // Track / gun iron
        case 'r': return Color{158, 58, 48, 255};   // Muted crimson flag
        case 'R': return Color{124, 44, 36, 255};   // Flag shadow
        case 'w': return Color{216, 206, 182, 255}; // Aged parchment cream
        case 'p': return Color{62, 55, 46, 255};    // Wood / iron pole
        default:  return Color{255, 0, 255, 255};   // Loud magenta catches typo in dev
    }
}

std::vector<std::uint32_t> rasterize(const char* const* rows, int width, int height) {
    std::vector<std::uint32_t> pixels(
        static_cast<std::size_t>(width) * static_cast<std::size_t>(height),
        0U);
    for (int y = 0; y < height; ++y) {
        const char* row = rows[y];
        for (int x = 0; x < width; ++x) {
            pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                   static_cast<std::size_t>(x)] = pack_rgba32(palette_lookup(row[x]));
        }
    }
    return pixels;
}

} // namespace

core::Error build_test_sprite_set(ResourceManager& resources, TestSpriteSet& out_set) noexcept {
    // 128x128 RGBA32 = 65,536 bytes (64 KiB) single texture atlas.
    core::Error err = out_set.atlas.begin(128, 128, 1);
    if (err) {
        return err;
    }

    // 2x1 terrain spritesheet strip (32x16): grass_a (left) | grass_b (right)
    static constexpr const char* kGrassStrip[16] = {
        "gggggggggggggggggggggggggggggggg",
        "gGgggggggggggggggggggggdgggggggg",
        "ggggggggdgggggggggggggggggggGggg",
        "gggggggggggggggggggggggggggggggg",
        "ggggggggggggGggggggGgggggggggggg",
        "gggdggggggggggggggggggggggggdggg",
        "gggggggggggggggggggggggggggggggg",
        "gggggggggggdgggggggggggggggggggg",
        "gggggggggggggggggggggdgggggggggg",
        "ggggGggggggggggggggggggggggGgggg",
        "gggggggggggggggggggggggggggggggg",
        "ggggggggggggggGgggggggGggggggggg",
        "ggggggggdggggggggggggggggggggdgg",
        "gggggggggggggggggggggggggggggggg",
        "ggGggggggggggggggggdgggggggggggg",
        "gggggggggggggggggggggggggggggggg"
    };

    static constexpr const char* kDirtTile[16] = {
        "eeeeeeeeeeeeeeee",
        "eeEeeeeeeeeeseee",
        "eeeseeeeeeeeeeee",
        "eeeeeeeeEeeeeeee",
        "eeeeeeeeeeeeesee",
        "eEeeeeeeeeeeeeee",
        "eeeeeseeeeeeeeee",
        "eeeeeeeeeeEeeeee",
        "eeeeeeeeeeeeeeee",
        "eeeseeeeeeeEeeee",
        "eeeeeeeeeeeeeeee",
        "eeeeeEeeeeeseeee",
        "eeeeeeeeeeeeeeee",
        "eeseeeeeeeeeeEee",
        "eeeeeeeeEeeeeeee",
        "eeeeeeeeeeeeeeee"
    };

    static constexpr const char* kStoneTile[16] = {
        "bbbbbbbbbbbbbbbb",
        "bCCCCCCCCCCCCCCb",
        "bCccccccccccccCb",
        "bCcccccccccccccb",
        "bCcccccccccccccb",
        "bCcccccccccccccb",
        "bCcccccccccccccb",
        "bCcccccccccccccb",
        "bCcccccccccccccb",
        "bCcccccccccccccb",
        "bCcccccccccccccb",
        "bCcccccccccccccb",
        "bCcccccccccccccb",
        "bCcccccccccccccb",
        "bccccccccccccccb",
        "bbbbbbbbbbbbbbbb"
    };

    // Stylized top-down tree A (16x16) with 1px ink outline and crisp foliage clusters.
    static constexpr const char* kTreeA[16] = {
        ".....kkkkkk.....",
        "...kkllTTttkk...",
        "..klTTTllTTttk..",
        ".klTTTTTTllTTtk.",
        ".kTTTTllTTTtTTk.",
        "kTlTTlTTTTTTTttk",
        "kTTTTTTkTTTTtttk",
        "kTTTllTTkkTTTttk",
        "kTTTTTTlTTTTtttk",
        "ktTTTTTTTTtttttk",
        ".ktTTTTTTttTTtk.",
        ".kttTTTTttTTttk.",
        "..ktttTTtttttk..",
        "...kkttttttkk...",
        ".....kkkkkk.....",
        "................"
    };

    // Stylized top-down tree B (16x16) slightly smaller silhouette.
    static constexpr const char* kTreeB[16] = {
        "................",
        "......kkkk......",
        "....kkllTTkk....",
        "...klTTTTTttk...",
        "..kTTTllTTTttk..",
        "..kTTTTTTttttk..",
        ".kTlTTTTTTTtttk.",
        ".kTTTTkTTTTtttk.",
        ".ktTTTTTTTttttk.",
        "..kttTTTTttttk..",
        "..kttttTtttttk..",
        "...kttttttttk...",
        "....kkttttkk....",
        "......kkkk......",
        "................",
        "................"
    };

    // Generic early-20th-century top-down field bunker / depot (32x24).
    static constexpr const char* kStructure[24] = {
        "..kkkkkkkkkkkkkkkkkkkkkkkkkkkk..",
        ".kCCCCCCCCCCCCCCCCCCCCCCCCCCCCk.",
        "kCccccccccccccccccccccccccccccCk",
        "kCcbbbbbbbbbbbbbbbbbbbbbbbbbbcCk",
        "kCcbCCCCCCCCCCCCCCCCCCCCCCCCbcCk",
        "kCcbCccccccccccccccccccccccCbcCk",
        "kCcbCcccccckCCCCCCCCkccccccCbcCk",
        "kCcbCcccccckCccccccCkccccccCbcCk",
        "kCcbCcccccckCccccccCkccccccCbcCk",
        "kCcbCcccccckCccccccCkccccccCbcCk",
        "kCcbCcccccckCCCCCCCCkccccccCbcCk",
        "kCcbCcccccckkkkkkkkkkccccccCbcCk",
        "kCcbCccccccccccccccccccccccCbcCk",
        "kCcbCccccccccccccccccccccccCbcCk",
        "kCcbCCCCCCCCCCCCCCCCCCCCCCCCbcCk",
        "kCcbbbbbbbbbbkkkkkkbbbbbbbbbbcCk",
        "kCcccccccccbksssssskcccccccccbCk",
        "kCcccccccccbksssssskcccccccccbCk",
        "kbbbbbbbbbbbksssssskbbbbbbbbbbbk",
        ".kkkkkkkkkkk.kssssk.kkkkkkkkkkk.",
        ".............kssssk.............",
        ".............kEEEEk.............",
        "..............kkkk..............",
        "................................"
    };

    // Generic top-down armored tracked vehicle silhouette pointing east (24x16).
    static constexpr const char* kVehicle[16] = {
        ".kkkkkkkkkkkkkkkkkk.....",
        "kmmmmmmmmmmmmmmmmmmk....",
        "kmkmkmkmkmkmkmkmkmkmk...",
        "kkkkkkkkkkkkkkkkkkkkk...",
        ".kuHHHHHHHHHHHHHHhhuk...",
        ".kuhhhhkkkkkkkhhhhhuk...",
        ".kuhhhkHHHHHHHkhhhhuk...",
        ".kuhhhkHhhhhhHkkkkkkkmk.",
        ".kuhhhkHhhhhhHkkkkkkkmk.",
        ".kuhhhkHHHHHHHkhhhhuk...",
        ".kuhhhhkkkkkkkhhhhhuk...",
        ".kuuuuuuuuuuuuuuuuuuk...",
        "kkkkkkkkkkkkkkkkkkkkk...",
        "kmkmkmkmkmkmkmkmkmkmk...",
        "kmmmmmmmmmmmmmmmmmmk....",
        ".kkkkkkkkkkkkkkkkkk....."
    };

    // Small field pennant flag marker (16x20), base pinned at bottom-left pole (4, 18).
    static constexpr const char* kFlag[20] = {
        "...kk...........",
        "..kpk.kkkkkkkk..",
        "..kpkkrrrrrrrrk.",
        "..kpkrrrrrrrrrk.",
        "..kpkrwwwwwwwwk.",
        "..kpkrwwwwwwwwk.",
        "..kpkRRRRRRRRRk.",
        "..kpkRRRRRRkkk..",
        "..kpkkkkkkk.....",
        "..kpk...........",
        "..kpk...........",
        "..kpk...........",
        "..kpk...........",
        "..kpk...........",
        "..kpk...........",
        "..kpk...........",
        ".kkpkk..........",
        "ksssssk.........",
        "keeeeek.........",
        ".kkkkk.........."
    };

    // Pack all sprites into the single 128x128 atlas.
    const auto grass_strip_px = rasterize(kGrassStrip, 32, 16);
    const auto dirt_px = rasterize(kDirtTile, 16, 16);
    const auto stone_px = rasterize(kStoneTile, 16, 16);
    const auto tree_a_px = rasterize(kTreeA, 16, 16);
    const auto tree_b_px = rasterize(kTreeB, 16, 16);
    const auto structure_px = rasterize(kStructure, 32, 24);
    const auto vehicle_px = rasterize(kVehicle, 24, 16);
    const auto flag_px = rasterize(kFlag, 16, 20);

    if ((err = out_set.atlas.add_sprite("terrain_strip", grass_strip_px.data(), 32, 16))) return err;
    if ((err = out_set.atlas.add_sprite("tile_dirt", dirt_px.data(), 16, 16))) return err;
    if ((err = out_set.atlas.add_sprite("tile_stone", stone_px.data(), 16, 16))) return err;
    if ((err = out_set.atlas.add_sprite("tree_a", tree_a_px.data(), 16, 16, 8, 8))) return err;
    if ((err = out_set.atlas.add_sprite("tree_b", tree_b_px.data(), 16, 16, 8, 8))) return err;
    if ((err = out_set.atlas.add_sprite("structure", structure_px.data(), 32, 24, 16, 12))) return err;
    if ((err = out_set.atlas.add_sprite("vehicle", vehicle_px.data(), 24, 16, 12, 8))) return err;
    if ((err = out_set.atlas.add_sprite("flag", flag_px.data(), 16, 20, 4, 18))) return err;

    err = out_set.atlas.finalize(resources, "test_pixel_atlas");
    if (err) {
        return err;
    }

    // Slice the 2x1 terrain spritesheet region from the packed atlas.
    const SpriteRegion strip_region = out_set.atlas.get_sprite("terrain_strip");
    out_set.terrain_sheet = Spritesheet{
        out_set.atlas.texture_handle(),
        strip_region.src.x,
        strip_region.src.y,
        16,
        16,
        2,
        1
    };
    out_set.tile_grass_a = out_set.terrain_sheet.frame_at(0, 0);
    out_set.tile_grass_b = out_set.terrain_sheet.frame_at(1, 0);
    out_set.tile_dirt = out_set.atlas.get_sprite("tile_dirt");
    out_set.tile_stone = out_set.atlas.get_sprite("tile_stone");
    out_set.tree_a = out_set.atlas.get_sprite("tree_a");
    out_set.tree_b = out_set.atlas.get_sprite("tree_b");
    out_set.structure = out_set.atlas.get_sprite("structure");
    out_set.vehicle = out_set.atlas.get_sprite("vehicle");
    out_set.flag = out_set.atlas.get_sprite("flag");

    return core::Error::ok();
}

} // namespace engine::graphics
