#include <catch2/catch_test_macros.hpp>

#include "RegionCodecFixture.h"
#include "region/TerrainHeight.h"

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>
#include <vector>


namespace {
using eld::assets::region::RegionEncoder;
using eld::assets::region::Region;
constexpr std::uint16_t RegionKey = 20560;
}

TEST_CASE("Terrain coordinates are checked before flattening in native plane X Y order")
{
    Region terrain{.id = RegionKey};
    const auto& readOnly = terrain;
    terrain.tile(0, {1, 2}).height = -24;
    terrain.tile(3, {63, 63}).height = -40;

    CHECK(readOnly.tile(0, {1, 2}).height == -24);
    CHECK(&readOnly.tile(0, {1, 2}) == &terrain.tiles[64 + 2]);
    CHECK(&readOnly.tile(3, {63, 63}) == &terrain.tiles[Region::TileCount - 1]);
    CHECK_THROWS_AS(terrain.tile(Region::LevelCount, {0, 0}), std::out_of_range);
    CHECK_THROWS_AS(terrain.tile(0, {Region::Size, 0}), std::out_of_range);
    CHECK_THROWS_AS(terrain.tile(0, {0, Region::Size}), std::out_of_range);
    CHECK_THROWS_AS(terrain.tile(0, {-1, 0}), std::out_of_range);
    CHECK_THROWS_AS(readOnly.tile(Region::LevelCount, {0, 0}), std::out_of_range);
    CHECK_THROWS_AS(readOnly.tile(0, {Region::Size, 0}), std::out_of_range);
    CHECK_THROWS_AS(readOnly.tile(0, {0, Region::Size}), std::out_of_range);
    CHECK_THROWS_AS(readOnly.tile(0, {0, -1}), std::out_of_range);
}

TEST_CASE("Native terrain encoding keeps procedural terminators, aliases and unrelated tags byte-identical")
{
    const std::vector<std::uint8_t> prefix{82, 90, 31, 6, 50, 0, 1, 1};
    auto bytes = prefix;
    bytes.resize(prefix.size() + Region::TileCount - 2, 0);
    const RegionEncoder encoder;
    const auto original = region_fixture::decodeTerrain(bytes, RegionKey);
    CHECK(encoder.encode(bytes, original).terrain == bytes);

    auto edited = original;
    edited.tiles[0].underlay = 15;
    edited.tiles[0].overlay = 0;
    edited.tiles[0].shape = 0;
    edited.tiles[0].rotation = 0;
    const auto encoded = encoder.encode(bytes, edited).terrain;
    const std::vector<std::uint8_t> expectedPrefix{50, 96, 0, 1, 1};
    CHECK(encoded.size() == bytes.size() - prefix.size() + expectedPrefix.size());
    CHECK(std::ranges::equal(expectedPrefix, std::span(encoded).first(expectedPrefix.size())));
    CHECK(region_fixture::decodeTerrain(encoded, RegionKey).tiles == edited.tiles);
}

TEST_CASE("Terrain height encoding preserves relative and absolute upper layers and rejects the one-tick alias")
{
    const std::vector<std::uint8_t> bytes(Region::TileCount, 0);
    const RegionEncoder encoder;
    const auto original = region_fixture::decodeTerrain(bytes, RegionKey);

    auto raised = original;
    raised.tiles[0].height -= 16;
    const auto absolute = encoder.encode(bytes, raised).terrain;
    CHECK(region_fixture::decodeTerrain(absolute, RegionKey).tiles == raised.tiles);

    for (int plane = 1; plane < Region::LevelCount; ++plane) raised.tiles[Region::tileIndex(plane, {0, 0})].height -= 16;
    const auto relative = encoder.encode(bytes, raised).terrain;
    CHECK(relative.size() == bytes.size() + 1);
    CHECK(region_fixture::decodeTerrain(relative, RegionKey).tiles == raised.tiles);

    auto invalid = original;
    invalid.tiles[0].height = -8;
    CHECK_THROWS_AS(encoder.encode(bytes, invalid), std::invalid_argument);
    invalid = original;
    invalid.tiles[Region::tileIndex(1, {0, 0})].height = invalid.tiles[0].height - 8;
    CHECK_THROWS_AS(encoder.encode(bytes, invalid), std::invalid_argument);
    CHECK(eld::assets::region::explicitHeightStep(-2040, 0) == 255);
    CHECK_FALSE(eld::assets::region::explicitHeightStep(-2048, 0).has_value());
}

TEST_CASE("New terrain regions encode authored floors, settings and relative heights exactly")
{
    Region terrain{.id = 0x3acf};
    terrain.tile(0, {0, 0}) = {.height = -2040, .underlay = 174, .overlay = 255,
                             .shape = 11, .rotation = 3, .flags = 32};
    terrain.tile(1, {0, 0}).height = -2280;
    terrain.tile(2, {0, 0}).height = -2280;
    terrain.tile(3, {0, 0}).height = -4320;
    terrain.tile(0, {1, 63}).height = -16;
    terrain.tile(1, {1, 63}).height = -32;
    terrain.tile(2, {1, 63}).height = -272;
    terrain.tile(3, {1, 63}).height = -272;
    terrain.tile(3, {63, 63}) = {.shape = 5, .rotation = 2, .flags = 31};

    const RegionEncoder encoder;
    const auto bytes = encoder.encode(terrain).terrain;
    const std::array<std::uint8_t, 6> firstTile{255, 49, 255, 81, 1, 255};
    const std::array<std::uint8_t, 5> lastTile{24, 0, 80, 1, 0};
    REQUIRE(bytes.size() >= firstTile.size() + lastTile.size());
    CHECK(std::ranges::equal(firstTile, std::span(bytes).first(firstTile.size())));
    CHECK(std::ranges::equal(lastTile, std::span(bytes).last(lastTile.size())));
    CHECK(region_fixture::decodeTerrain(bytes, 0x3acf).tiles == terrain.tiles);

    const std::vector<std::uint8_t> original(Region::TileCount, 0);
    auto edited = region_fixture::decodeTerrain(original, 0x3acf);
    edited.tile(3, {63, 63}).shape = 5;
    edited.tile(3, {63, 63}).rotation = 2;
    CHECK(region_fixture::decodeTerrain(encoder.encode(original, edited).terrain, 0x3acf).tiles == edited.tiles);
}

TEST_CASE("New terrain encoding selects procedural heights for the destination region")
{
    const std::vector<std::uint8_t> implicit(Region::TileCount, 0);
    const RegionEncoder encoder;
    for (const std::uint16_t region : {0x0000, 0x12a4, 0xffff}) {
        CAPTURE(region);
        const auto terrain = region_fixture::decodeTerrain(implicit, region);
        const auto bytes = encoder.encode(terrain).terrain;
        CHECK(bytes == implicit);
        CHECK(region_fixture::decodeTerrain(bytes, region).tiles == terrain.tiles);
    }

    auto source = region_fixture::decodeTerrain(implicit, 0x12a4);
    REQUIRE(region_fixture::decodeTerrain(implicit, 0xa412).tiles != source.tiles);
    source.id = 0xa412;
    const auto relocated = encoder.encode(source).terrain;
    CHECK(relocated.size() > implicit.size());
    CHECK(region_fixture::decodeTerrain(relocated, 0xa412).tiles == source.tiles);
}

TEST_CASE("New terrain encoding rejects unrepresentable heights and tile fields")
{
    const RegionEncoder encoder;
    Region terrain{.id = RegionKey};
    for (const int height : {8, -8, -17, -2048, std::numeric_limits<int>::min()}) {
        CAPTURE(height);
        terrain.tile(0, {0, 0}).height = height;
        CHECK_THROWS_AS(encoder.encode(terrain), std::invalid_argument);
    }

    terrain.tile(0, {0, 0}).height = -16;
    for (const int upperHeight : {0, -24, -2064}) {
        CAPTURE(upperHeight);
        terrain.tile(1, {0, 0}).height = upperHeight;
        CHECK_THROWS_AS(encoder.encode(terrain), std::invalid_argument);
    }

    terrain.tile(0, {0, 0}) = {};
    terrain.tile(1, {0, 0}) = {};
    for (const Region::Tile tile : {Region::Tile{.underlay = 175}, Region::Tile{.flags = 33},
                               Region::Tile{.shape = 12}, Region::Tile{.rotation = 4}}) {
        terrain.tile(3, {63, 63}) = tile;
        CHECK_THROWS_AS(encoder.encode(terrain), std::invalid_argument);
    }
}

TEST_CASE("Terrain decoding and rewriting reject malformed payloads")
{
    const RegionEncoder encoder;
    const Region terrain{.id = RegionKey};
    const std::vector<std::vector<std::uint8_t>> malformed{
        {}, {1}, {2}, std::vector<std::uint8_t>(Region::TileCount - 1, 0),
        std::vector<std::uint8_t>(Region::TileCount + 1, 0)
    };
    for (const auto& bytes : malformed) {
        CAPTURE(bytes.size());
        CHECK_THROWS_AS(region_fixture::decodeTerrain(bytes, RegionKey), std::runtime_error);
        CHECK_THROWS_AS(encoder.encode(bytes, terrain), std::runtime_error);
    }
}
