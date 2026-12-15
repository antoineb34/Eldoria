#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>
#include <vector>

#include "map/TerrainDecoder.h"
#include "map/TerrainEncoder.h"

namespace {
using namespace eld::map;
constexpr std::uint16_t Region = 20560;
}

TEST_CASE("Terrain coordinates are checked before flattening in native plane X Y order")
{
    TerrainData terrain;
    const auto& readOnly = terrain;
    terrain.tile(0, 1, 2).height = -24;
    terrain.tile(3, 63, 63).height = -40;

    CHECK(readOnly.tile(0, 1, 2).height == -24);
    CHECK(&readOnly.tile(0, 1, 2) == &terrain[64 + 2]);
    CHECK(&readOnly.tile(3, 63, 63) == &terrain[RegionTileCount - 1]);
    CHECK_THROWS_AS(terrain.tile(PlaneCount, 0, 0), std::out_of_range);
    CHECK_THROWS_AS(terrain.tile(0, RegionSize, 0), std::out_of_range);
    CHECK_THROWS_AS(terrain.tile(0, 0, RegionSize), std::out_of_range);
    CHECK_THROWS_AS(readOnly.tile(PlaneCount, 0, 0), std::out_of_range);
    CHECK_THROWS_AS(readOnly.tile(0, RegionSize, 0), std::out_of_range);
    CHECK_THROWS_AS(readOnly.tile(0, 0, RegionSize), std::out_of_range);
}

TEST_CASE("Native terrain encoding keeps procedural terminators, aliases and unrelated tags byte-identical")
{
    const std::vector<std::uint8_t> prefix{82, 90, 31, 6, 50, 0, 1, 1};
    auto bytes = prefix;
    bytes.resize(prefix.size() + RegionTileCount - 2, 0);
    const TerrainDecoder decoder;
    const TerrainEncoder encoder;
    const auto original = decoder.decode(bytes, Region);
    CHECK(encoder.encode(bytes, original, Region) == bytes);

    auto edited = original;
    edited[0].underlayId = 15;
    edited[0].overlayId = 0;
    edited[0].overlayShape = 0;
    edited[0].overlayRotation = 0;
    const auto encoded = encoder.encode(bytes, edited, Region);
    const std::vector<std::uint8_t> expectedPrefix{50, 96, 0, 1, 1};
    CHECK(encoded.size() == bytes.size() - prefix.size() + expectedPrefix.size());
    CHECK(std::ranges::equal(expectedPrefix, std::span(encoded).first(expectedPrefix.size())));
    CHECK(decoder.decode(encoded, Region).tiles == edited.tiles);
}

TEST_CASE("Terrain height encoding preserves relative and absolute upper layers and rejects the one-tick alias")
{
    const std::vector<std::uint8_t> bytes(RegionTileCount, 0);
    const TerrainDecoder decoder;
    const TerrainEncoder encoder;
    const auto original = decoder.decode(bytes, Region);

    auto raised = original;
    raised[0].height -= 16;
    const auto absolute = encoder.encode(bytes, raised, Region);
    CHECK(decoder.decode(absolute, Region).tiles == raised.tiles);

    for (int plane = 1; plane < PlaneCount; ++plane) raised[tileIndex(plane, 0, 0)].height -= 16;
    const auto relative = encoder.encode(bytes, raised, Region);
    CHECK(relative.size() == bytes.size() + 1);
    CHECK(decoder.decode(relative, Region).tiles == raised.tiles);

    auto invalid = original;
    invalid[0].height = -8;
    CHECK_THROWS_AS(encoder.encode(bytes, invalid, Region), std::invalid_argument);
    invalid = original;
    invalid[tileIndex(1, 0, 0)].height = invalid[0].height - 8;
    CHECK_THROWS_AS(encoder.encode(bytes, invalid, Region), std::invalid_argument);
    CHECK(TerrainEncoder::explicitStep(-2040, 0) == 255);
    CHECK_FALSE(TerrainEncoder::explicitStep(-2048, 0).has_value());
}

TEST_CASE("New terrain regions encode authored floors, settings and relative heights exactly")
{
    TerrainData terrain;
    terrain.tile(0, 0, 0) = {.height = -2040, .overlayId = 255, .underlayId = 174,
                             .settings = 32, .overlayShape = 11, .overlayRotation = 3};
    terrain.tile(1, 0, 0).height = -2280;
    terrain.tile(2, 0, 0).height = -2280;
    terrain.tile(3, 0, 0).height = -4320;
    terrain.tile(0, 1, 63).height = -16;
    terrain.tile(1, 1, 63).height = -32;
    terrain.tile(2, 1, 63).height = -272;
    terrain.tile(3, 1, 63).height = -272;
    terrain.tile(3, 63, 63) = {.settings = 31, .overlayShape = 5, .overlayRotation = 2};

    const TerrainEncoder encoder;
    const TerrainDecoder decoder;
    const auto bytes = encoder.encode(terrain, 0x3acf);
    const std::array<std::uint8_t, 6> firstTile{255, 49, 255, 81, 1, 255};
    const std::array<std::uint8_t, 5> lastTile{24, 0, 80, 1, 0};
    REQUIRE(bytes.size() >= firstTile.size() + lastTile.size());
    CHECK(std::ranges::equal(firstTile, std::span(bytes).first(firstTile.size())));
    CHECK(std::ranges::equal(lastTile, std::span(bytes).last(lastTile.size())));
    CHECK(decoder.decode(bytes, 0x3acf).tiles == terrain.tiles);

    const std::vector<std::uint8_t> original(RegionTileCount, 0);
    auto edited = decoder.decode(original, 0x3acf);
    edited.tile(3, 63, 63).overlayShape = 5;
    edited.tile(3, 63, 63).overlayRotation = 2;
    CHECK(decoder.decode(encoder.encode(original, edited, 0x3acf), 0x3acf).tiles == edited.tiles);
}

TEST_CASE("New terrain encoding selects procedural heights for the destination region")
{
    const std::vector<std::uint8_t> implicit(RegionTileCount, 0);
    const TerrainEncoder encoder;
    const TerrainDecoder decoder;
    for (const std::uint16_t region : {0x0000, 0x12a4, 0xffff}) {
        CAPTURE(region);
        const auto terrain = decoder.decode(implicit, region);
        const auto bytes = encoder.encode(terrain, region);
        CHECK(bytes == implicit);
        CHECK(decoder.decode(bytes, region).tiles == terrain.tiles);
    }

    const auto source = decoder.decode(implicit, 0x12a4);
    REQUIRE(decoder.decode(implicit, 0xa412).tiles != source.tiles);
    const auto relocated = encoder.encode(source, 0xa412);
    CHECK(relocated.size() > implicit.size());
    CHECK(decoder.decode(relocated, 0xa412).tiles == source.tiles);
}

TEST_CASE("New terrain encoding rejects unrepresentable heights and tile fields")
{
    const TerrainEncoder encoder;
    TerrainData terrain;
    for (const int height : {8, -8, -17, -2048, std::numeric_limits<int>::min()}) {
        CAPTURE(height);
        terrain.tile(0, 0, 0).height = height;
        CHECK_THROWS_AS(encoder.encode(terrain, Region), std::invalid_argument);
    }

    terrain.tile(0, 0, 0).height = -16;
    for (const int upperHeight : {0, -24, -2064}) {
        CAPTURE(upperHeight);
        terrain.tile(1, 0, 0).height = upperHeight;
        CHECK_THROWS_AS(encoder.encode(terrain, Region), std::invalid_argument);
    }

    terrain.tile(0, 0, 0) = {};
    terrain.tile(1, 0, 0) = {};
    for (const MapTile tile : {MapTile{.underlayId = 175}, MapTile{.settings = 33},
                               MapTile{.overlayShape = 12}, MapTile{.overlayRotation = 4}}) {
        terrain.tile(3, 63, 63) = tile;
        CHECK_THROWS_AS(encoder.encode(terrain, Region), std::invalid_argument);
    }
}

TEST_CASE("Terrain decoding and rewriting reject malformed payloads")
{
    const TerrainDecoder decoder;
    const TerrainEncoder encoder;
    const TerrainData terrain;
    const std::vector<std::vector<std::uint8_t>> malformed{
        {}, {1}, {2}, std::vector<std::uint8_t>(RegionTileCount - 1, 0),
        std::vector<std::uint8_t>(RegionTileCount + 1, 0)
    };
    for (const auto& bytes : malformed) {
        CAPTURE(bytes.size());
        CHECK_THROWS_AS(decoder.decode(bytes, Region), std::runtime_error);
        CHECK_THROWS_AS(encoder.encode(bytes, terrain, Region), std::runtime_error);
    }
}
