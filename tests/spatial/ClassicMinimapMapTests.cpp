#include <array>
#include <cstdlib>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "cache/Cache.h"
#include "floor/FloorLoader.h"
#include "location/LocationLoader.h"
#include "map/ClassicMinimapMap.h"
#include "sprite/SpriteLoader.h"
#include "texture/TextureLoader.h"
#include "world/World.h"

namespace {

using eld::graphics::ClassicMinimapMap;
using eld::graphics::ClassicMinimapPixelsPerTile;
using eld::graphics::ClassicMinimapSceneryOverride;
using eld::world::Location;
using eld::world::QuarterTurn;
using eld::world::RegionCoord;
using eld::world::Tile;
using eld::world::TilePosition;
using eld::world::World;

constexpr int RegionSize = World::RegionSize;
constexpr int TilePixels = ClassicMinimapPixelsPerTile;

struct NativeAssets {
    eld::cache::Cache cache;
    eld::floor::FloorLoader floors{cache};
    eld::texture::TextureLoader textures{cache};
    eld::location::LocationLoader locations{cache};
    eld::sprite::SpriteLoader sprites{cache, eld::sprite::SpriteArchive::Media};

    ClassicMinimapMap build(const World& world, int plane = 0,
                            std::span<const ClassicMinimapSceneryOverride> overrides = {}) const {
        return eld::graphics::buildClassicMinimapMap(world, plane, floors, textures, locations, sprites, overrides);
    }
};

Tile& tileAt(std::vector<Tile>& tiles, int sourcePlane, int localX, int localY) {
    return tiles.at(sourcePlane * RegionSize * RegionSize + localX * RegionSize + localY);
}

std::vector<Tile> floorTiles(eld::world::FloorId floor, int planes = 1) {
    std::vector<Tile> tiles(planes * RegionSize * RegionSize);
    for (int x = 0; x < RegionSize; ++x) {
        for (int y = 0; y < RegionSize; ++y) {
            tileAt(tiles, 0, x, y).surface.underlay = floor;
        }
    }
    return tiles;
}

void addRegion(World& world, RegionCoord region, std::vector<Tile> tiles,
               std::vector<Location> locations = {}) {
    const auto planes = tiles.size() / (RegionSize * RegionSize);
    world.insertRegion({
        World::regionId(region).value(),
        {{region.x * RegionSize, region.y * RegionSize}, RegionSize, RegionSize, planes,
            std::vector<float>(planes * (RegionSize + 1) * (RegionSize + 1)), std::move(tiles)},
        std::move(locations),
    });
}

const eld::image::RgbaPixel& pixel(const ClassicMinimapMap& map, TilePosition tile, int dx = 0, int dy = 0) {
    const int x = (tile.x - map.origin.x) * TilePixels + dx;
    const int y = map.image.height - (tile.y + 1 - map.origin.y) * TilePixels + dy;
    return map.image.pixels.at(y * map.image.width + x);
}

std::uint32_t rgba(const eld::image::RgbaPixel& colour) {
    return (std::uint32_t{colour.red} << 24) | (std::uint32_t{colour.green} << 16)
        | (std::uint32_t{colour.blue} << 8) | colour.alpha;
}

} // namespace

TEST_CASE("Classic minimap bakes north-up surfaces at region seams and on bridges") {
    const auto* cache = std::getenv("ELDORIA_MINIMAP_TEST_CACHE");
    if (!cache) {
        SKIP("Set ELDORIA_MINIMAP_TEST_CACHE to the native review cache");
    }
    const NativeAssets assets{eld::cache::Cache(cache)};
    World world;
    auto tiles = floorTiles(0, 2);
    tileAt(tiles, 0, 8, 11).surface = {.underlay = 0, .overlay = 12, .shape = 2};
    tileAt(tiles, 0, 9, 11).surface = {
        .underlay = 0, .overlay = 12, .shape = 2, .rotation = QuarterTurn::One,
    };
    auto& bridge = tileAt(tiles, 1, 10, 11);
    bridge.surface = {.underlay = std::nullopt, .overlay = 12, .shape = 1};
    bridge.flags.bridge = true;
    bridge.sourcePlane = 1;
    bridge.scenePlane = 0;
    auto& upper = tileAt(tiles, 1, 11, 11);
    upper.surface.underlay = 12;
    upper.sourcePlane = 1;
    upper.scenePlane = 1;

    addRegion(world, {51, 50}, floorTiles(1));
    addRegion(world, {50, 51}, floorTiles(2));
    addRegion(world, {50, 50}, std::move(tiles));
    const auto map = assets.build(world);

    REQUIRE(map.origin == eld::world::TerrainOrigin{3200, 3200});
    REQUIRE(map.image.width == 512);
    REQUIRE(map.image.height == 512);
    CHECK(rgba(map.image.pixels.front()) == 0x666666ff);
    CHECK(rgba(pixel(map, {3263, 3232, 0})) == 0xaaaaaaff);
    CHECK(rgba(pixel(map, {3264, 3232, 0})) == 0x444444ff);
    CHECK(rgba(pixel(map, {3232, 3264, 0})) == 0x666666ff);
    CHECK(pixel(map, {3264, 3264, 0}).alpha == 0);
    CHECK(rgba(pixel(map, {3208, 3211, 0}, 0, 3)) == 0x993333ff);
    CHECK(rgba(pixel(map, {3208, 3211, 0}, 3, 0)) == 0xaaaaaaff);
    CHECK(rgba(pixel(map, {3209, 3211, 0}, 0, 0)) == 0x993333ff);
    CHECK(rgba(pixel(map, {3209, 3211, 0}, 3, 3)) == 0xaaaaaaff);
    CHECK(rgba(pixel(map, {3210, 3211, 0}, 3, 3)) == 0x993333ff);
    CHECK(rgba(pixel(map, {3211, 3211, 0})) == 0xaaaaaaff);

    const auto upperMap = assets.build(world, 1);
    CHECK(pixel(upperMap, {3210, 3211, 1}).alpha == 0);
    CHECK(rgba(pixel(upperMap, {3211, 3211, 1})) == 0x993333ff);

    REQUIRE(world.unloadRegion(World::regionId({51, 50}).value()));
    const auto afterUnload = assets.build(world);
    CHECK(afterUnload.image.width == 256);
    CHECK(rgba(pixel(afterUnload, {3263, 3232, 0})) == 0xaaaaaaff);
}

TEST_CASE("Classic minimap paints native scenery across regions and honors confirmed overrides") {
    const auto* cache = std::getenv("ELDORIA_MINIMAP_TEST_CACHE");
    if (!cache) {
        SKIP("Set ELDORIA_MINIMAP_TEST_CACHE to the native review cache");
    }
    const NativeAssets assets{eld::cache::Cache(cache)};
    World world;
    constexpr TilePosition SceneTile{3263, 3210, 0};
    constexpr TilePosition WallTile{3262, 3215, 0};
    constexpr TilePosition IconTile{3265, 3217, 0};
    addRegion(world, {50, 50}, floorTiles(0), {
        {.id = 10, .tile = SceneTile, .shape = 10, .footprintWidth = 2},
        {.id = 0, .tile = WallTile, .shape = 2, .rotation = QuarterTurn::Two},
    });
    addRegion(world, {51, 50}, floorTiles(1), {{.id = 738, .tile = IconTile, .shape = 22}});
    const auto map = assets.build(world);

    CHECK(rgba(pixel(map, WallTile, 3, 0)) == 0xeeeeeeff);
    CHECK(rgba(pixel(map, WallTile, 0, 3)) == 0xeeeeeeff);
    CHECK(rgba(pixel(map, WallTile, 0, 0)) == 0xaaaaaaff);
    REQUIRE(map.icons.size() == 1);
    CHECK(map.icons[0].tile == IconTile);
    CHECK(map.icons[0].spriteId == 38);

    const auto& sprite = assets.sprites.data("mapscene.dat", 7);
    REQUIRE(sprite.width == 8);
    REQUIRE(sprite.height == 8);
    int stampedOnEast = 0;
    for (int y = 0; y < sprite.height; ++y) {
        for (int x = TilePixels; x < sprite.width; ++x) {
            const auto& colour = sprite.pixels[y * sprite.width + x];
            if (colour.alpha != 0) {
                CHECK(rgba(pixel(map, {3264, 3210, 0}, x - TilePixels, y - 2)) == rgba(colour));
                ++stampedOnEast;
            }
        }
    }
    REQUIRE(stampedOnEast > 0);

    const std::array replacements{
        ClassicMinimapSceneryOverride{World::regionId({50, 50}).value(), 0, 2733},
        ClassicMinimapSceneryOverride{World::regionId({51, 50}).value(), 0, std::nullopt},
    };
    const auto changed = assets.build(world, 0, replacements);
    REQUIRE(changed.icons.size() == 1);
    CHECK(changed.icons[0].tile == SceneTile);
    CHECK(changed.icons[0].spriteId == 0);
    for (int y = 0; y < sprite.height; ++y) {
        CHECK(rgba(pixel(changed, {3264, 3210, 0}, 0, y - 2)) == 0x444444ff);
    }
}
