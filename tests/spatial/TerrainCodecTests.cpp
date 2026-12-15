#include <catch2/catch_test_macros.hpp>

#include <algorithm>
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
